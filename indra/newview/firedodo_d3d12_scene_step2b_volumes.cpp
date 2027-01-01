// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_step2b_volumes.cpp
 * @brief Step 2B world octree/volume traversal, fast replay cache, and fallback geometry harvest (M4e).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_gbuffer_recorder_internal.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include "firedodo_d3d12_shadow_opt_internal.h"
#include "firedodo_render_bridge.h"
#include "firedodo_weather_director.h"
#include "firedodo_weather_roofs.h"

extern std::uint64_t firedodoGetD3D12SceneTextureDestroyEpoch() noexcept;
extern bool firedodoHasDirectNativeDxrInitFailed() noexcept;

namespace firedodo_d3d12_scene
{
    extern bool firedodoGetFramePlanarMirrorPortalNdc(float outRect[4]) noexcept;

    namespace
    {
        struct Step2bColdBudget
        {
            bool enabled;
            bool moving;
            U32 objects = 0u;
            U32 mirrorObjects = 0u;
            double buildMs = 0.0;

            bool allows(float distanceSq, bool mirrorOnly) const noexcept
            {
                if (!enabled || objects == 0u) return true;
                if (moving && mirrorOnly && (mirrorObjects >= 8u || buildMs >= 0.35)) return false;
                const bool distant = distanceSq > 256.0f;
                const double limitMs = moving ? (distant ? 0.65 : 1.25) : (distant ? 2.0 : 3.5);
                return buildMs < limitMs;
            }
        };

        // Round 11: O(K) reverse indices for sStep2bFastReplayCache (eliminates repeated full O(N)
        // linear scans of thousands of behind-camera mirror entries on every SG/VBO invalidation).
        static thread_local std::unordered_map<const LLSpatialGroup*, std::vector<U64>> sStep2bFastSgToKeys;
        static thread_local std::unordered_map<uint64_t, std::vector<U64>> sStep2bFastVboToKeys;

        void indexStep2bFastReplayEntry(U64 objKey64, const Step2bFastReplayCacheEntry& fe) noexcept
        {
            if (objKey64 == 0u) return;
            try
            {
                if (fe.sg != nullptr)
                {
                    auto& vec = sStep2bFastSgToKeys[fe.sg];
                    if (std::find(vec.begin(), vec.end(), objKey64) == vec.end())
                    {
                        vec.push_back(objKey64);
                    }
                }
                for (const auto& vm : fe.vbMarks)
                {
                    if (vm.vboSerial != 0u)
                    {
                        auto& vec = sStep2bFastVboToKeys[vm.vboSerial];
                        if (std::find(vec.begin(), vec.end(), objKey64) == vec.end())
                        {
                            vec.push_back(objKey64);
                        }
                    }
                }
            }
            catch (...)
            {
            }
        }
    } // namespace

    void firedodoStep2bFastReplayClearReverseIndex() noexcept
    {
        sStep2bFastSgToKeys.clear();
        sStep2bFastVboToKeys.clear();
    }

    void firedodoStep2bFastReplayRebuildReverseIndex(
        const std::unordered_map<U64, Step2bFastReplayCacheEntry>& fastCache) noexcept
    {
        sStep2bFastSgToKeys.clear();
        sStep2bFastVboToKeys.clear();
        for (const auto& [objKey64, fe] : fastCache)
        {
            indexStep2bFastReplayEntry(objKey64, fe);
        }
    }

    U32 firedodoStep2bFastReplayEraseBySgs(
        std::unordered_map<U64, Step2bFastReplayCacheEntry>& fastCache,
        const std::unordered_set<const LLSpatialGroup*>& invSgs) noexcept
    {
        if (invSgs.empty() || fastCache.empty())
        {
            if (fastCache.empty())
            {
                sStep2bFastSgToKeys.clear();
                sStep2bFastVboToKeys.clear();
            }
            return 0u;
        }
        U32 erased = 0u;
        for (const LLSpatialGroup* sg : invSgs)
        {
            auto itIdx = sStep2bFastSgToKeys.find(sg);
            if (itIdx == sStep2bFastSgToKeys.end()) continue;
            for (const U64 key : itIdx->second)
            {
                auto itF = fastCache.find(key);
                if (itF != fastCache.end() && itF->second.sg == sg)
                {
                    fastCache.erase(itF);
                    ++erased;
                }
            }
            sStep2bFastSgToKeys.erase(itIdx);
        }
        return erased;
    }

    U32 firedodoStep2bFastReplayEraseByVbos(
        std::unordered_map<U64, Step2bFastReplayCacheEntry>& fastCache,
        const std::vector<PendingInvalidatedVboSerial>& invVbos) noexcept
    {
        if (invVbos.empty() || fastCache.empty())
        {
            if (fastCache.empty())
            {
                sStep2bFastSgToKeys.clear();
                sStep2bFastVboToKeys.clear();
            }
            return 0u;
        }
        U32 erased = 0u;
        for (const PendingInvalidatedVboSerial& inv : invVbos)
        {
            auto itIdx = sStep2bFastVboToKeys.find(inv.vboSerial);
            if (itIdx == sStep2bFastVboToKeys.end()) continue;
            std::vector<U64>& keysVec = itIdx->second;
            std::size_t keepWrite = 0u;
            for (const U64 key : keysVec)
            {
                auto itF = fastCache.find(key);
                if (itF == fastCache.end())
                {
                    continue;
                }
                bool hitInvVbo = false;
                for (const auto& vm : itF->second.vbMarks)
                {
                    if (vm.vboSerial == inv.vboSerial &&
                        (inv.newEpochOrZero == 0u || vm.vboEpoch != inv.newEpochOrZero))
                    {
                        hitInvVbo = true;
                        break;
                    }
                }
                if (hitInvVbo)
                {
                    fastCache.erase(itF);
                    ++erased;
                }
                else
                {
                    keysVec[keepWrite++] = key;
                }
            }
            keysVec.resize(keepWrite);
            if (keysVec.empty() || inv.newEpochOrZero == 0u)
            {
                sStep2bFastVboToKeys.erase(itIdx);
            }
        }
        return erased;
    }

    LLViewerObject* SceneGBufferRecorder::resolveStep2bCachedObj(CachedStep2bCandidate& ce) noexcept
    {
        if (ce.hintListIdx >= 0 && ce.hintListIdx < totalObjs)
        {
            LLViewerObject* cand = gObjectList.getObject(ce.hintListIdx);
            if (cand != nullptr && cand->getID() == ce.objectId)
            {
                ce.hintPtr = cand;
                return cand;
            }
        }
        LLViewerObject* found = gObjectList.findObject(ce.objectId);
        ce.hintPtr = found;
        if (found != nullptr)
        {
            if (const S32* idxPtr = sStep2bObjListIdxMap.findPtr(found))
            {
                ce.hintListIdx = *idxPtr;
            }
        }
        else
        {
            ce.hintListIdx = -1;
        }
        return found;
    }

    void SceneGBufferRecorder::runStep2bVolumes()
    {
        auto& texResolver = *texResolverPtr;
        (void)texResolver;
        tStep2bAvatarEnd = std::chrono::steady_clock::now();
        t2bOctCandEnd = {}; t2bOctParEnd = {}; t2bOctCommitEnd = {};

        // Sort all visible in-world objects by distance to camera so closest objects/linksets are never starved
        // in either Step 2A-Fallback (LLDrawable VBO harvest) or Step 2C (LLVolumeFace harvest).
        totalObjs = gObjectList.getNumObjects();
        sortedObjects.clear();
        sortedObjects.reserve(static_cast<std::size_t>(std::min<S32>(totalObjs, 4096)));

        // On LLViewerObject (which inherits from LLXform, not LLXformMatrix), mWorldRotation (getWorldRotation())
        // remains identity unless explicitly set, while mRotation (getRotation()) holds the object's rotation.
        auto resolveEffectiveObjectRotation = [](LLViewerObject* o, const LLQuaternion& worldRotCandidate) -> LLQuaternion {
            if (!o) return worldRotCandidate;
            const float xyzMag = std::fabs(worldRotCandidate.mQ[0]) +
                                 std::fabs(worldRotCandidate.mQ[1]) +
                                 std::fabs(worldRotCandidate.mQ[2]);
            if (xyzMag > 1e-6f)
            {
                return worldRotCandidate;
            }
            return o->getRotation();
        };

        const std::size_t step2aDirectDraws = mergedDraws.size() - drawsBeforeStep2A;
        const std::size_t drawsBeforeStep2b = mergedDraws.size();
        static thread_local std::unordered_map<U32, U32> sStep2bColdFadeInStartFrame;
        constexpr U32 kStep2bColdFadeInFrames = 12u;
        const bool smoothLodFadeInEnabled =
            !gSnapshot && !gCubeSnapshot && !gHeadlessClient &&
            (!gSavedSettings.controlExists("RenderSmoothLodTransitions") ||
             static_cast<bool>(gSavedSettings.getBOOL("RenderSmoothLodTransitions")));
        if (!smoothLodFadeInEnabled && !sStep2bColdFadeInStartFrame.empty())
        {
            sStep2bColdFadeInStartFrame.clear();
        }
        const U64 step2bFrameU64 = static_cast<U64>(LLFrameTimer::getFrameCount());
        static thread_local FiredodoStep2bVisibilityHistory step2bVisibilityHistory;
        static thread_local FiredodoStep2bVisibilityHistory snapshotStep2bVisibilityHistory;
        const bool explicitMainStep2bGroups = !snapshotGroups && finalGroups.source == FiredodoFinalWorldGroupsSource::Explicit;
        const bool explicitStep2bGroups = explicitMainStep2bGroups || currentSnapshotCull;
        const bool useStep2bWorldHistory = explicitStep2bGroups && (!step2bVisibilityProbe || !step2bVisibilityProbe->forceLegacy);
        const U64 step2bWorldGeneration =
            explicitStep2bGroups && LLWorld::instanceExists() ? LLWorld::getSpatialSceneGeneration() : 0u;
        const U32 snapshotVisibleGroups = currentSnapshotCull ? currentSnapshotCull->getVisibleGroupsSize() : 0u;
        const U32 snapshotDrawableGroups = currentSnapshotCull ? currentSnapshotCull->getDrawableGroupsSize() : 0u;
        const bool currentStep2bGroups = currentSnapshotCull ? snapshotVisibleGroups != 0u || snapshotDrawableGroups != 0u :
            explicitMainStep2bGroups && (!finalGroups.visible.empty() || !finalGroups.drawable.empty());
        auto& visibilityHistory = currentSnapshotCull ? snapshotStep2bVisibilityHistory : step2bVisibilityHistory;
        const auto step2bWorldVisibility = explicitStep2bGroups
            ? visibilityHistory.observe(step2bWorldGeneration, currentStep2bGroups)
            : FiredodoStep2bVisibilityHistory::Update{};
        // A warmed main world already established visibility for a first empty tile. Snapshot
        // observations never publish to that history or change the main candidate-cache epoch.
        const bool inheritedMainHistory = currentSnapshotCull && step2bVisibilityHistory.hasPublishedGroups(step2bWorldGeneration);
        const bool hasPublishedGroups = step2bWorldVisibility.hasPublishedGroups || inheritedMainHistory;
        const bool updateMainCandidateEpoch = useStep2bWorldHistory && explicitMainStep2bGroups;
        static thread_local U64 sLastStep2bScanWorldGeneration = 0u;
        const bool resetStep2bWorldCandidates =
            updateMainCandidateEpoch && step2bWorldGeneration != sLastStep2bScanWorldGeneration;
        const auto legacyStep2bNodePresence = [&] {
            const bool hasNodes = gPipeline.mNumVisibleNodes > 0;
            if (step2bVisibilitySample)
            {
                ++step2bVisibilitySample->legacyCounterReads;
                step2bVisibilitySample->legacyCounterPositive = hasNodes;
            }
            return hasNodes;
        };
        const bool hasAnyPipelineVisibleGroups = (visiblePipelineDrawableCount > 0u) ||
            (useStep2bWorldHistory
                ? currentStep2bGroups || hasPublishedGroups || hadRawWorldAlphaGroups
                : legacyStep2bNodePresence() ||
                  (nativeWorldAlphaReady ? hadRawWorldAlphaGroups :
                   !readSnapshotOrAmbientAlpha(WorldAlphaKind::Unrigged, SnapshotDrawInput::VisibilityAlpha).empty()));
        if (step2bVisibilitySample)
        {
            step2bVisibilitySample->worldGeneration = step2bWorldGeneration;
            step2bVisibilitySample->explicitInput = explicitStep2bGroups;
            step2bVisibilitySample->usedWorldHistory = useStep2bWorldHistory;
            step2bVisibilitySample->currentGroups = currentStep2bGroups;
            step2bVisibilitySample->worldHasPublishedGroups = hasPublishedGroups;
            step2bVisibilitySample->worldGenerationChanged = step2bWorldVisibility.generationChanged;
            step2bVisibilitySample->regionChanged = regionChangedOrUnloaded;
            step2bVisibilitySample->stampedDrawables = visiblePipelineDrawableCount > 0u;
            step2bVisibilitySample->rawAlphaGroups = hadRawWorldAlphaGroups;
            step2bVisibilitySample->sceneHasSpatialGroups = hasAnyPipelineVisibleGroups;
            step2bVisibilitySample->snapshotCapture = currentSnapshotCull ? snapshotGroups->capture : 0u;
            step2bVisibilitySample->snapshotVisibleGroups = snapshotVisibleGroups;
            step2bVisibilitySample->snapshotDrawableGroups = snapshotDrawableGroups;
            step2bVisibilitySample->inheritedMainHistory = inheritedMainHistory;
            step2bVisibilitySample->snapshotHasPublishedGroups = currentSnapshotCull && step2bWorldVisibility.hasPublishedGroups;
            step2bVisibilitySample->resetWorldCandidates = resetStep2bWorldCandidates;
        }
        static thread_local const LLViewerObject* sLastStep2bTailObj = nullptr;
        static thread_local LLVector3 sLastStep2bScanOrigin{0.0f, 0.0f, 0.0f};
        static thread_local bool sStep2bSceneDirtySinceScan = true;
        static thread_local float sLastStep2bZoomFactorSq = 1.0f;
        static thread_local std::size_t sLastStep2bRegionCount = 0u;
        const float step2bAdmitDistSqLimit = 12544.0f * camZoomFactorSq;
        const float step2bFallbackDistSqLimit = 6400.0f * camZoomFactorSq;
        const float step2bMaxZFarDistSq = std::max(zFar * zFar, step2bAdmitDistSqLimit);
        const std::size_t curStep2bRegionCount =
            LLWorld::instanceExists() ? LLWorld::getInstance()->getRegionList().size() : 0u;
        const U32 curStep2bDeadObjs = static_cast<U32>(std::max<S32>(0, gObjectList.mNumDeadObjects));
        const U32 curStep2bNewObjs = static_cast<U32>(std::max<S32>(0, gObjectList.mNumNewObjects));
        const float step2bCamMoveSq = (orig - sLastStep2bScanOrigin).magVecSquared();
        const LLViewerObject* prevStep2bTailCheck =
            (sLastStep2bObjCount > 0 && sLastStep2bObjCount <= totalObjs)
                ? gObjectList.getObject(sLastStep2bObjCount - 1)
                : nullptr;
        const bool step2bTailIntact =
            (sLastStep2bObjCount == 0) ||
            (sLastStep2bObjCount > 0 && sLastStep2bObjCount <= totalObjs && prevStep2bTailCheck == sLastStep2bTailObj);
        const bool step2bPureTailGrowthOnly =
            totalObjs > sLastStep2bObjCount &&
            sLastStep2bObjCount > 0 &&
            step2bTailIntact &&
            curStep2bDeadObjs == sLastStep2bDeadCount &&
            curStep2bRegionCount == sLastStep2bRegionCount;
        const bool step2bObjectCountsDirty =
            !step2bPureTailGrowthOnly &&
            (totalObjs != sLastStep2bObjCount ||
             curStep2bDeadObjs != sLastStep2bDeadCount ||
             !step2bTailIntact ||
             curStep2bRegionCount != sLastStep2bRegionCount);
        if (step2bObjectCountsDirty)
        {
            sStep2bSceneDirtySinceScan = true;
        }


        static thread_local FiredodoFlatStampSet<const LLViewerObject*, 32768u> sStep2bAdmittedObjs;
        auto resolveObjAttachmentAvatar = [](LLViewerObject* o) noexcept -> LLVOAvatar* {
            if (!o || !o->isAttachment()) return nullptr;
            LLVOAvatar* av = o->getAvatar();
            if (!av)
            {
                if (LLViewerObject* rootEdit = o->getRootEdit(); rootEdit && !rootEdit->isDead())
                {
                    av = rootEdit->getAvatar();
                }
            }
            return (av && !av->isDead()) ? av : nullptr;
        };

        auto admitStep2bCandidateIfEligible = [&](LLViewerObject* obj, S32 knownListIdx = -1) {
            if (!obj || obj->isDead() || obj->isHUDAttachment() ||
                ((obj->mReflectionProbe.notNull() || obj->isReflectionProbe()) &&
                 !isSinglePrimAuthoredMirrorSurface(obj)))
            {
                return;
            }
            if (sStep2bAdmittedObjs.contains(obj))
            {
                return;
            }
            const LLPCode pcode = obj->getPCode();
            if (pcode != LL_PCODE_VOLUME &&
                pcode != LL_PCODE_LEGACY_TREE &&
                pcode != LL_PCODE_LEGACY_GRASS)
            {
                return;
            }
            if (obj->isAttachment())
            {
                if (resolveObjAttachmentAvatar(obj) != nullptr ||
                    (obj->mDrawable.notNull() && obj->mDrawable->getSpatialBridge() != nullptr))
                {
                    return;
                }
            }
            else if (pcode == LL_PCODE_VOLUME && obj->mDrawable.notNull() && !obj->mDrawable->isDead())
            {
                LLDrawable* d = obj->mDrawable.get();
                LLSpatialGroup* sg = d->getSpatialGroup();
                const bool sgVisible = (sg != nullptr && sg->isVisible());
                const bool sgDirtyOrVisibleUnbuilt =
                    sg == nullptr ||
                    sg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) ||
                    (sg->mDrawMap.empty() && sgVisible);
                LLVOVolume* vov = fastAsVolume(obj);
                const bool isDynamicOrUnbatched =
                    sgDirtyOrVisibleUnbuilt ||
                    d->isActive() ||
                    d->isState(LLDrawable::ANIMATED_CHILD) ||
                    (vov != nullptr && (vov->isRiggedMesh() || vov->isAnimatedObject() || vov->mTextureAnimp != nullptr));
                const LLVector3 dp = obj->getPositionAgent() - orig;
                // R80 (C15): Expand clean off-frustum shadow caster admission from 64m to 128m.
                const float cleanOffFrustumCapSq = std::min(step2bFallbackDistSqLimit, 128.0f * 128.0f);
                const float maxAdmitSq = isDynamicOrUnbatched
                    ? step2bMaxZFarDistSq
                    : (sgVisible ? step2bFallbackDistSqLimit : cleanOffFrustumCapSq);
                if (dp.magVecSquared() > maxAdmitSq)
                {
                    return;
                }
            }
            else if (pcode == LL_PCODE_LEGACY_TREE || pcode == LL_PCODE_LEGACY_GRASS)
            {
                const LLVector3 dp = obj->getPositionAgent() - orig;
                if (dp.magVecSquared() > step2bMaxZFarDistSq)
                {
                    return;
                }
            }
            S32 resolvedIdx = knownListIdx;
            if (resolvedIdx < 0)
            {
                if (const S32* idxPtr = sStep2bObjListIdxMap.findPtr(obj))
                {
                    resolvedIdx = *idxPtr;
                }
            }
            sStep2bAdmittedObjs.insert(obj);
            sCachedStep2bCandidates.push_back(CachedStep2bCandidate{
                obj->getID(),
                static_cast<U32>(obj->getLocalID()),
                pcode,
                resolvedIdx,
                obj});
        };

        const bool zoomExpandedSignificantly = (camZoomFactorSq > sLastStep2bZoomFactorSq * 1.15f);
        const bool needFullStep2bRescan =
            sLastStep2bScanFrame == 0u ||
            resetStep2bWorldCandidates ||
            regionChangedOrUnloaded ||
            curStep2bRegionCount != sLastStep2bRegionCount ||
            zoomExpandedSignificantly ||
            !std::isfinite(step2bCamMoveSq) ||
            step2bCamMoveSq > (isCameraMovingForBudget ? 2304.0f : 1024.0f) ||
            (sStep2bSceneDirtySinceScan &&
             (step2bFrameU64 - sLastStep2bScanFrame) >= (isCameraMovingForBudget ? 600u : 180u)) ||
            (step2bFrameU64 - sLastStep2bScanFrame) >= 1800u;

        // #358 P1: Dirty-gated dead/attached compaction (O(1) list-index verified, 0 hash lookups when steady).
        bool step2bCandidatesCompacted = false;
        static thread_local std::vector<S32> sStep2bCompactionIdxRemap;
        sStep2bCompactionIdxRemap.clear();
        if (!needFullStep2bRescan && !sCachedStep2bCandidates.empty() && (step2bObjectCountsDirty || ((frameNum & 31u) == 0u)))
        {
            const std::size_t prevSize = sCachedStep2bCandidates.size();
            sStep2bCompactionIdxRemap.assign(prevSize, -1);
            std::size_t writeIdx = 0u;
            for (std::size_t readIdx = 0u; readIdx < prevSize; ++readIdx)
            {
                CachedStep2bCandidate& ce = sCachedStep2bCandidates[readIdx];
                LLViewerObject* o = resolveStep2bCachedObj(ce);
                if (!o || o->isDead() || o->isHUDAttachment() ||
                    (o->isAttachment() &&
                     (resolveObjAttachmentAvatar(o) != nullptr ||
                      (o->mDrawable.notNull() && o->mDrawable->getSpatialBridge() != nullptr))))
                {
                    continue;
                }
                sStep2bCompactionIdxRemap[readIdx] = static_cast<S32>(writeIdx);
                if (writeIdx != readIdx)
                {
                    sCachedStep2bCandidates[writeIdx] = std::move(ce);
                }
                ++writeIdx;
            }
            if (writeIdx != prevSize)
            {
                sCachedStep2bCandidates.resize(writeIdx);
                step2bCandidatesCompacted = true;
            }
            else
            {
                sStep2bCompactionIdxRemap.clear();
            }
        }

        bool step2bTailAdmittedAnyNewCand = false;
        if (needFullStep2bRescan)
        {
            sStep2bAdmittedObjs.clear();
            // Camera-only rescans change spatial admission, not list indices. New
            // tail indices are normally recorded by the incremental path below.
            const bool rebuildIndex = sLastStep2bScanFrame == 0u || sStep2bSceneDirtySinceScan ||
                regionChangedOrUnloaded || resetStep2bWorldCandidates;
            if (rebuildIndex)
            {
                sStep2bObjListIdxMap.clear();
            }
            const S32 firstUnindexed = rebuildIndex ? 0 : sLastStep2bObjCount;
            for (S32 gi = firstUnindexed; gi < totalObjs; ++gi)
            {
                if (LLViewerObject* gObj = gObjectList.getObject(gi))
                {
                    sStep2bObjListIdxMap.set(gObj, gi);
                }
            }
            static thread_local std::vector<std::pair<LLViewerObject*, S32>> sCarryOverDynamicStep2b;
            sCarryOverDynamicStep2b.clear();
            if (!regionChangedOrUnloaded && !resetStep2bWorldCandidates)
            {
                for (CachedStep2bCandidate& ce : sCachedStep2bCandidates)
                {
                    LLViewerObject* o = resolveStep2bCachedObj(ce);
                    if (!o || o->isDead()) continue;
                    LLDrawable* d = o->mDrawable.get();
                    if (!d || d->isDead() || d->getSpatialGroup() == nullptr || d->isState(LLDrawable::ANIMATED_CHILD))
                    {
                        sCarryOverDynamicStep2b.emplace_back(o, ce.hintListIdx);
                    }
                }
            }
            sCachedStep2bCandidates.clear();
            sCachedStep2bCandidates.reserve(1024u);
            for (const auto& [obj, listIndex] : sCarryOverDynamicStep2b)
            {
                admitStep2bCandidateIfEligible(obj, listIndex);
            }
            sCarryOverDynamicStep2b.clear();

            const bool useOctreePartitionScan =
                hasAnyPipelineVisibleGroups &&
                LLWorld::instanceExists() &&
                !LLWorld::getInstance()->getRegionList().empty();
            if (step2bVisibilitySample)
            {
                step2bVisibilitySample->scan = useOctreePartitionScan
                    ? FiredodoStep2bScan::SpatialPartitions : FiredodoStep2bScan::ObjectList;
            }
            if (useOctreePartitionScan)
            {
                static constexpr U32 kStep2bScanPartitions[] = {
                    LLViewerRegion::PARTITION_VOLUME,
                    LLViewerRegion::PARTITION_BRIDGE,
                    LLViewerRegion::PARTITION_TREE,
                    LLViewerRegion::PARTITION_GRASS};
                static thread_local std::vector<LLSpatialGroup*> sStep2bOctreeStack;
                for (LLViewerRegion* reg : LLWorld::getInstance()->getRegionList())
                {
                    if (!reg) continue;
                    for (U32 partType : kStep2bScanPartitions)
                    {
                        LLSpatialPartition* part = reg->getSpatialPartition(partType);
                        if (!part || !part->mOctree) continue;
                        LLSpatialGroup* rootSg = static_cast<LLSpatialGroup*>(part->mOctree->getListener(0));
                        if (!rootSg || rootSg->isDead()) continue;
                        sStep2bOctreeStack.clear();
                        sStep2bOctreeStack.push_back(rootSg);
                        const bool cullFarVolumeSubtrees = (partType == LLViewerRegion::PARTITION_VOLUME);
                        while (!sStep2bOctreeStack.empty())
                        {
                            LLSpatialGroup* sg = sStep2bOctreeStack.back();
                            sStep2bOctreeStack.pop_back();
                            if (!sg || sg->isDead()) continue;
                            if (cullFarVolumeSubtrees)
                            {
                                const LLVector4a* sgExt = sg->getExtents();
                                if (sgExt)
                                {
                                    const F32* bMin = sgExt[0].getF32ptr();
                                    const F32* bMax = sgExt[1].getF32ptr();
                                    if (bMin && bMax &&
                                        std::isfinite(bMin[0]) && std::isfinite(bMin[1]) && std::isfinite(bMin[2]) &&
                                        std::isfinite(bMax[0]) && std::isfinite(bMax[1]) && std::isfinite(bMax[2]) &&
                                        bMin[0] <= bMax[0] && bMin[1] <= bMax[1] && bMin[2] <= bMax[2])
                                    {
                                        const float cx = std::clamp(orig.mV[0], bMin[0], bMax[0]);
                                        const float cy = std::clamp(orig.mV[1], bMin[1], bMax[1]);
                                        const float cz = std::clamp(orig.mV[2], bMin[2], bMax[2]);
                                        const float dx = orig.mV[0] - cx;
                                        const float dy = orig.mV[1] - cy;
                                        const float dz = orig.mV[2] - cz;
                                        const bool sgSubtreeDirtyOrUnbuilt =
                                            sg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY) ||
                                            (sg->mDrawMap.empty() && sg->isVisible());
                                        const float subtreeCullSq = sgSubtreeDirtyOrUnbuilt
                                            ? step2bMaxZFarDistSq
                                            : step2bFallbackDistSqLimit;
                                        if ((dx * dx + dy * dy + dz * dz) > subtreeCullSq)
                                        {
                                            continue;
                                        }
                                    }
                                }
                            }
                            for (auto eIt = sg->getDataBegin(), eEnd = sg->getDataEnd(); eIt != eEnd; ++eIt)
                            {
                                const LLViewerOctreeEntry* octEntry = eIt->get();
                                LLDrawable* d = octEntry ? static_cast<LLDrawable*>(octEntry->getDrawable()) : nullptr;
                                if (!d || d->isDead()) continue;
                                LLViewerObject* vobj = d->getVObj();
                                if (!vobj) continue;
                                admitStep2bCandidateIfEligible(vobj);
                                if (d->isSpatialBridge())
                                {
                                    LLSpatialBridge* sb = static_cast<LLSpatialBridge*>(d);
                                    if (sb->mOctree)
                                    {
                                        if (LLSpatialGroup* brRoot = static_cast<LLSpatialGroup*>(sb->mOctree->getListener(0)))
                                        {
                                            sStep2bOctreeStack.push_back(brRoot);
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
                                            sStep2bOctreeStack.push_back(childSg);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            else
            {
                for (S32 i = 0; i < totalObjs; ++i)
                {
                    admitStep2bCandidateIfEligible(gObjectList.getObject(i), i);
                }
            }
            sLastStep2bScanFrame = step2bFrameU64;
            sLastStep2bObjCount = totalObjs;
            sLastStep2bTailObj = (totalObjs > 0) ? gObjectList.getObject(totalObjs - 1) : nullptr;
            sLastStep2bDeadCount = curStep2bDeadObjs;
            sLastStep2bNewCount = curStep2bNewObjs;
            sLastStep2bScanOrigin = orig;
            sStep2bSceneDirtySinceScan = false;
            sLastStep2bZoomFactorSq = camZoomFactorSq;
            sLastStep2bRegionCount = curStep2bRegionCount;
            if (updateMainCandidateEpoch)
            {
                sLastStep2bScanWorldGeneration = step2bWorldGeneration;
            }
        }
        else if (totalObjs > sLastStep2bObjCount && sLastStep2bObjCount >= 0 && step2bTailIntact)
        {
            const std::size_t prevCandBeforeTail = sCachedStep2bCandidates.size();
            sStep2bAdmittedObjs.clear();
            for (CachedStep2bCandidate& ce : sCachedStep2bCandidates)
            {
                if (LLViewerObject* existingObj = resolveStep2bCachedObj(ce))
                {
                    sStep2bAdmittedObjs.insert(existingObj);
                }
            }
            for (S32 i = sLastStep2bObjCount; i < totalObjs; ++i)
            {
                LLViewerObject* tailObj = gObjectList.getObject(i);
                if (tailObj)
                {
                    sStep2bObjListIdxMap.set(tailObj, i);
                    admitStep2bCandidateIfEligible(tailObj, i);
                }
            }
            step2bTailAdmittedAnyNewCand = (sCachedStep2bCandidates.size() != prevCandBeforeTail);
            sLastStep2bObjCount = totalObjs;
            sLastStep2bTailObj = (totalObjs > 0) ? gObjectList.getObject(totalObjs - 1) : nullptr;
            sLastStep2bDeadCount = curStep2bDeadObjs;
            sLastStep2bNewCount = curStep2bNewObjs;
        }
        else if (!step2bTailIntact || totalObjs < sLastStep2bObjCount)
        {
            sLastStep2bObjCount = totalObjs;
            sLastStep2bTailObj = (totalObjs > 0) ? gObjectList.getObject(totalObjs - 1) : nullptr;
            sLastStep2bDeadCount = curStep2bDeadObjs;
            sLastStep2bNewCount = curStep2bNewObjs;
        }
        sRetainedSceneDiag.step2bCandidatesCount.store(
            static_cast<std::uint32_t>(sCachedStep2bCandidates.size()),
            std::memory_order_relaxed);

        struct Step2bPlainCandidate
        {
            LLViewerObject* obj = nullptr;
            float pos[3]{0.0f, 0.0f, 0.0f};
            float cullPos[3]{0.0f, 0.0f, 0.0f};
            float rot[4]{0.0f, 0.0f, 0.0f, 1.0f};
            float extMin[3]{0.0f, 0.0f, 0.0f};
            float extMax[3]{0.0f, 0.0f, 0.0f};
            float baseRad = 16.0f;
            S32 candidateIdx = -1;
            bool hasSpatialExtents = false;
            bool isAttachment = false;
            bool isSelfAttachment = false;
        };
        struct Step2bEvalResult
        {
            float distSq = 0.0f;
            std::uint8_t passed = 0u;
        };
        struct PlainFrustumPlane4
        {
            float nx = 0.0f;
            float ny = 0.0f;
            float nz = 0.0f;
            float nw = 0.0f;
            bool valid = false;
        };
        auto makeNormalizedClipPlane = [](float px, float py, float pz, float pw) noexcept -> PlainFrustumPlane4 {
            const float lenSq = px * px + py * py + pz * pz;
            if (!std::isfinite(lenSq) || lenSq < 1e-8f)
            {
                return PlainFrustumPlane4{};
            }
            const float invLen = 1.0f / std::sqrt(lenSq);
            return PlainFrustumPlane4{px * invLen, py * invLen, pz * invLen, pw * invLen, true};
        };
        const bool hasStep2bFrustumPlanes = (cam != nullptr);
        const std::array<PlainFrustumPlane4, 5> step2bFrustumPlanes = {
            makeNormalizedClipPlane(viewProjMat[12], viewProjMat[13], viewProjMat[14], viewProjMat[15]),
            makeNormalizedClipPlane(viewProjMat[12] + viewProjMat[0], viewProjMat[13] + viewProjMat[1], viewProjMat[14] + viewProjMat[2], viewProjMat[15] + viewProjMat[3]),
            makeNormalizedClipPlane(viewProjMat[12] - viewProjMat[0], viewProjMat[13] - viewProjMat[1], viewProjMat[14] - viewProjMat[2], viewProjMat[15] - viewProjMat[3]),
            makeNormalizedClipPlane(viewProjMat[12] + viewProjMat[4], viewProjMat[13] + viewProjMat[5], viewProjMat[14] + viewProjMat[6], viewProjMat[15] + viewProjMat[7]),
            makeNormalizedClipPlane(viewProjMat[12] - viewProjMat[4], viewProjMat[13] - viewProjMat[5], viewProjMat[14] - viewProjMat[6], viewProjMat[15] - viewProjMat[7])};
        const PlainFrustumPlane4 step2bMirrorFrontPlane = planarMirrorActive
            ? makeNormalizedClipPlane(planarMirrorPlaneWorld[0], planarMirrorPlaneWorld[1], planarMirrorPlaneWorld[2], planarMirrorPlaneWorld[3])
            : PlainFrustumPlane4{};
        float step2bMirrorPortalNdc[4] = {-1.0f, 1.0f, -1.0f, 1.0f};
        if (planarMirrorActive)
        {
            (void)firedodoGetFramePlanarMirrorPortalNdc(step2bMirrorPortalNdc);
        }
        const float mirMinX = step2bMirrorPortalNdc[0];
        const float mirMaxX = step2bMirrorPortalNdc[1];
        const float mirMinY = step2bMirrorPortalNdc[2];
        const float mirMaxY = step2bMirrorPortalNdc[3];
        const std::array<PlainFrustumPlane4, 5> step2bMirrorFrustumPlanes = planarMirrorActive
            ? std::array<PlainFrustumPlane4, 5>{
                  makeNormalizedClipPlane(planarMirrorViewProj[12], planarMirrorViewProj[13], planarMirrorViewProj[14], planarMirrorViewProj[15]),
                  makeNormalizedClipPlane(planarMirrorViewProj[0] - mirMinX * planarMirrorViewProj[12], planarMirrorViewProj[1] - mirMinX * planarMirrorViewProj[13], planarMirrorViewProj[2] - mirMinX * planarMirrorViewProj[14], planarMirrorViewProj[3] - mirMinX * planarMirrorViewProj[15]),
                  makeNormalizedClipPlane(mirMaxX * planarMirrorViewProj[12] - planarMirrorViewProj[0], mirMaxX * planarMirrorViewProj[13] - planarMirrorViewProj[1], mirMaxX * planarMirrorViewProj[14] - planarMirrorViewProj[2], mirMaxX * planarMirrorViewProj[15] - planarMirrorViewProj[3]),
                  makeNormalizedClipPlane(planarMirrorViewProj[4] - mirMinY * planarMirrorViewProj[12], planarMirrorViewProj[5] - mirMinY * planarMirrorViewProj[13], planarMirrorViewProj[6] - mirMinY * planarMirrorViewProj[14], planarMirrorViewProj[7] - mirMinY * planarMirrorViewProj[15]),
                  makeNormalizedClipPlane(mirMaxY * planarMirrorViewProj[12] - planarMirrorViewProj[4], mirMaxY * planarMirrorViewProj[13] - planarMirrorViewProj[5], mirMaxY * planarMirrorViewProj[14] - planarMirrorViewProj[6], mirMaxY * planarMirrorViewProj[15] - planarMirrorViewProj[7])}
            : std::array<PlainFrustumPlane4, 5>{};
        // Balance DXR behind-camera mirror stability with fast octree harvest:
        // 32m omni-room (walls/rooms behind camera) and 64m mirror frustum reach.
        const bool step2bHasMirrorProbe = planarMirrorActive || !sMatchedPlanarMirrors.empty();
        const float step2bMirrorMaxDistSq = 64.0f * 64.0f;
        const float step2bDxrOmniMaxDistSq = step2bHasMirrorProbe ? (36.0f * 36.0f) : (28.0f * 28.0f);
        const bool step2bSunShadowActive = sunShadowSweepActive;
        const bool step2bDxrOmniRoomActive =
            !::firedodoIsNativeRtxBudgetSuppressed() &&
            !::firedodoHasDirectNativeDxrInitFailed() &&
            gSavedSettings.controlExists("RenderDirectXRaytracing") &&
            gSavedSettings.getBOOL("RenderDirectXRaytracing") &&
            FiredodoRenderBridge::getInstance().isDXRSupported();
        const std::array<float, 3> step2bSunToLight = sunShadowToLight;
        const float step2bMaxDistSq = zFar * zFar * 1.5f;
        auto step2bIsRoofOverhead = [&](const Step2bPlainCandidate& c) noexcept -> bool {
            if (!roofsWanted || c.isAttachment)
            {
                return false;
            }
            if (c.hasSpatialExtents)
            {
                return firedodo_weather::isRoofOverhead(c.extMin, c.extMax, camOriginArr.data());
            }
            const float low[3] = {c.cullPos[0] - c.baseRad, c.cullPos[1] - c.baseRad, c.cullPos[2] - c.baseRad};
            const float high[3] = {c.cullPos[0] + c.baseRad, c.cullPos[1] + c.baseRad, c.cullPos[2] + c.baseRad};
            return firedodo_weather::isRoofOverhead(low, high, camOriginArr.data());
        };
        auto evaluateStep2bPlainCandidate = [&](const Step2bPlainCandidate& c, Step2bEvalResult& outRes) noexcept {
            const float dx = c.cullPos[0] - camOriginArr[0];
            const float dy = c.cullPos[1] - camOriginArr[1];
            const float dz = c.cullPos[2] - camOriginArr[2];
            const float centerDistSq = dx * dx + dy * dy + dz * dz;
            float distSq = centerDistSq;
            if (c.hasSpatialExtents)
            {
                const float cx = std::clamp(camOriginArr[0], c.extMin[0], c.extMax[0]);
                const float cy = std::clamp(camOriginArr[1], c.extMin[1], c.extMax[1]);
                const float cz = std::clamp(camOriginArr[2], c.extMin[2], c.extMax[2]);
                const float adx = camOriginArr[0] - cx;
                const float ady = camOriginArr[1] - cy;
                const float adz = camOriginArr[2] - cz;
                const float aabbDistSq = adx * adx + ady * ady + adz * adz;
                distSq = std::min(centerDistSq, aabbDistSq);
            }
            if (!c.isSelfAttachment && distSq > step2bMaxDistSq)
            {
                outRes.distSq = distSq;
                outRes.passed = 0u;
                return;
            }
            if (!c.isSelfAttachment &&
                hasStep2bFrustumPlanes &&
                distSq > 9.0f &&
                !(!c.isAttachment && step2bDxrOmniRoomActive && distSq <= step2bDxrOmniMaxDistSq))
            {
                const bool allowShadowSweep = step2bSunShadowActive && (distSq <= 4096.0f);
                const bool allowMirrorReflCheck = planarMirrorActive && !c.isAttachment && (distSq <= step2bMirrorMaxDistSq);
                bool inMainFrustum = true;
                bool passedViaMirrorOnly = false;
                if (c.hasSpatialExtents)
                {
                    const float boxAgentX = 0.5f * (c.extMin[0] + c.extMax[0]);
                    const float boxAgentY = 0.5f * (c.extMin[1] + c.extMax[1]);
                    const float boxAgentZ = 0.5f * (c.extMin[2] + c.extMax[2]);
                    const float boxCx = boxAgentX - camOriginArr[0];
                    const float boxCy = boxAgentY - camOriginArr[1];
                    const float boxCz = boxAgentZ - camOriginArr[2];
                    const float hx = 0.5f * (c.extMax[0] - c.extMin[0]);
                    const float hy = 0.5f * (c.extMax[1] - c.extMin[1]);
                    const float hz = 0.5f * (c.extMax[2] - c.extMin[2]);
                    const float shadowReach = allowShadowSweep
                        ? std::clamp(std::max({hx, hy, hz}) * 10.0f, 4.0f, 44.0f)
                        : 0.0f;
                    for (const auto& pl : step2bFrustumPlanes)
                    {
                        if (!pl.valid) continue;
                        const float aabbSupport =
                            pl.nx * boxCx + pl.ny * boxCy + pl.nz * boxCz +
                            std::fabs(pl.nx) * hx + std::fabs(pl.ny) * hy + std::fabs(pl.nz) * hz + pl.nw;
                        const float shadowReachVal = allowShadowSweep
                            ? std::max(0.0f, -shadowReach * (pl.nx * step2bSunToLight[0] + pl.ny * step2bSunToLight[1] + pl.nz * step2bSunToLight[2]))
                            : 0.0f;
                        if (aabbSupport + shadowReachVal < -0.85f)
                        {
                            inMainFrustum = false;
                            break;
                        }
                    }
                    if (!inMainFrustum)
                    {
                        bool inMirrorRefl = false;
                        if (allowMirrorReflCheck)
                        {
                            const float maxMirrorHalf = std::max({hx, hy, hz});
                            inMirrorRefl = (distSq <= 144.0f)
                                ? true
                                : ((maxMirrorHalf * maxMirrorHalf) >= (distSq * (0.015f * 0.015f)));
                            if (inMirrorRefl && step2bMirrorFrontPlane.valid)
                            {
                                const float frontSupport =
                                    step2bMirrorFrontPlane.nx * boxAgentX +
                                    step2bMirrorFrontPlane.ny * boxAgentY +
                                    step2bMirrorFrontPlane.nz * boxAgentZ +
                                    std::fabs(step2bMirrorFrontPlane.nx) * hx +
                                    std::fabs(step2bMirrorFrontPlane.ny) * hy +
                                    std::fabs(step2bMirrorFrontPlane.nz) * hz +
                                    step2bMirrorFrontPlane.nw;
                                if (frontSupport < -0.85f)
                                {
                                    inMirrorRefl = false;
                                }
                            }
                            if (inMirrorRefl)
                            {
                                for (const auto& mpl : step2bMirrorFrustumPlanes)
                                {
                                    if (!mpl.valid) continue;
                                    const float mirSupport =
                                        mpl.nx * boxCx + mpl.ny * boxCy + mpl.nz * boxCz +
                                        std::fabs(mpl.nx) * hx + std::fabs(mpl.ny) * hy + std::fabs(mpl.nz) * hz + mpl.nw;
                                    if (mirSupport < -1.5f)
                                    {
                                        inMirrorRefl = false;
                                        break;
                                    }
                                }
                            }
                        }
                        if (!inMirrorRefl && !step2bIsRoofOverhead(c))
                        {
                            outRes.distSq = distSq;
                            outRes.passed = 0u;
                            return;
                        }
                        passedViaMirrorOnly = true;
                    }
                }
                else
                {
                    const float rad = c.baseRad;
                    const float shadowReach = allowShadowSweep
                        ? std::clamp(rad * 8.0f, 4.0f, 40.0f)
                        : 0.0f;
                    for (const auto& pl : step2bFrustumPlanes)
                    {
                        if (!pl.valid) continue;
                        const float shadowSweep = allowShadowSweep
                            ? std::max(0.0f, -shadowReach * (pl.nx * step2bSunToLight[0] + pl.ny * step2bSunToLight[1] + pl.nz * step2bSunToLight[2]))
                            : 0.0f;
                        if ((pl.nx * dx + pl.ny * dy + pl.nz * dz + pl.nw) + shadowSweep < -(rad + 0.85f))
                        {
                            inMainFrustum = false;
                            break;
                        }
                    }
                    if (!inMainFrustum)
                    {
                        bool inMirrorRefl = false;
                        if (allowMirrorReflCheck)
                        {
                            inMirrorRefl = (distSq <= 144.0f)
                                ? true
                                : ((rad * rad) >= (distSq * (0.015f * 0.015f)));
                            if (inMirrorRefl && step2bMirrorFrontPlane.valid)
                            {
                                const float frontDist =
                                    step2bMirrorFrontPlane.nx * c.cullPos[0] +
                                    step2bMirrorFrontPlane.ny * c.cullPos[1] +
                                    step2bMirrorFrontPlane.nz * c.cullPos[2] +
                                    step2bMirrorFrontPlane.nw;
                                if (frontDist < -(rad + 0.85f))
                                {
                                    inMirrorRefl = false;
                                }
                            }
                            if (inMirrorRefl)
                            {
                                for (const auto& mpl : step2bMirrorFrustumPlanes)
                                {
                                    if (!mpl.valid) continue;
                                    if ((mpl.nx * dx + mpl.ny * dy + mpl.nz * dz + mpl.nw) < -(rad + 1.5f))
                                    {
                                        inMirrorRefl = false;
                                        break;
                                    }
                                }
                            }
                        }
                        if (!inMirrorRefl && !step2bIsRoofOverhead(c))
                        {
                            outRes.distSq = distSq;
                            outRes.passed = 0u;
                            return;
                        }
                        passedViaMirrorOnly = true;
                    }
                }
                if (passedViaMirrorOnly)
                {
                    outRes.distSq = distSq;
                    outRes.passed = 2u;
                    return;
                }
            }
            outRes.distSq = distSq;
            outRes.passed = 1u;
        };

        static thread_local std::vector<Step2bPlainCandidate> sStep2bPlainCandidates;
        static thread_local std::vector<Step2bEvalResult> sStep2bEvalResults;
        static thread_local FiredodoFlatStampSet<const LLViewerObject*, 32768u> sStep2bVisitedObjs;
        sStep2bPlainCandidates.clear();
        sStep2bVisitedObjs.clear();
        const std::size_t maxStep2bReserve = std::min<std::size_t>(
            sCachedStep2bCandidates.size() + sStep2aDirtyVisibleVolumes.size() + sPendingStep2bAvatarAttachments.size(),
            8192u);
        sStep2bPlainCandidates.reserve(maxStep2bReserve);
        const bool needObjectWorldRot = (!hasAnyPipelineVisibleGroups && step2aDirectDraws == 0u);
        if (step2bVisibilitySample)
        {
            step2bVisibilitySample->objectWorldRotation = needObjectWorldRot;
        }

        // Steg 2A: Retained Dirty-Tracked Step-2bOct Draw Cache (killswitch: FIREDODO_D3D12_RETAINED_STEP2BOCT=0).
        const bool retainedStep2bOctEnabled = firedodo_step2a_cache::isRetainedStep2bOctEnabled();
        struct RetainedStep2bOctObjMeta
        {
            U64 faceBindingStamp = 0u;
            U64 worldTexEvictionEpoch = 0u;
            U64 gltfMatMutationEpoch = 0u;
            U64 verifiedTexCommitEpoch = 0u;
            U64 verifiedGlobalVboEpoch = 0u;
            std::array<float, 3> posAgent{0.0f, 0.0f, 0.0f};
            bool hasAnyGltfMat = false;
        };
        struct RetainedStep2bOctBatchEntry
        {
            std::size_t candidateIdx = 0u;
            S32 hintListIdx = -1;
            const LLViewerObject* objPtr = nullptr;
            const LLDrawable* drawable = nullptr;
            const LLSpatialGroup* sg = nullptr;
            const LLMatrix4* modelMatPtr = nullptr;
            std::array<float, 12> modelMat12{};
            std::array<float, 3> posAgent{0.0f, 0.0f, 0.0f};
            std::uint64_t objKey64 = 0u;
            U32 localId = 0u;
            U32 drawableState = 0u;
            S32 numFaces = 0;
            U64 faceBindingStamp = 0u;
            U64 gltfMatContentStamp = 0u;
            bool hasAnyGltfMat = false;
            U32 drawStart = 0u;
            U32 drawCount = 0u;
            U32 texStart = 0u;
            U32 texCount = 0u;
            U32 vbStart = 0u;
            U32 vbCount = 0u;
            U32 sliceStart = 0u;
            U32 sliceCount = 0u;
            bool hasPickTemplate = false;
            D3D12PickableObjectRecord pickTemplate{};
            std::array<float, 3> pickCenterAgent{0.0f, 0.0f, 0.0f};
        };
        struct RetainedStep2bOctBatchCache
        {
            firedodo_step2a_cache::RetainedStep2bOctBatchEpochSnapshot epochSnap{};
            U64 worldTexCommitEpoch = 0u;
            std::vector<RetainedStep2bOctBatchEntry> entries;
            std::vector<Step2bCachedReplayDraw> draws;
            std::vector<Step2bCachedReplayTexRef> texRefs;
            std::vector<Step2bCachedReplayVbMark> vbMarks;
            std::vector<Step2bCachedReplaySlice> slices;
            std::vector<Step2bCachedReplayTexRef> uniqueTexRefs;
            std::vector<std::size_t> dynamicCandidateIndices;
            std::unordered_set<const LLViewerObject*> entryObjSet;
            std::unordered_set<const LLSpatialGroup*> batchSgs;
            std::vector<const LLSpatialGroup*> capturedStampedGroups;

            void clear() noexcept
            {
                epochSnap = {};
                worldTexCommitEpoch = 0u;
                entries.clear();
                draws.clear();
                texRefs.clear();
                vbMarks.clear();
                slices.clear();
                uniqueTexRefs.clear();
                dynamicCandidateIndices.clear();
                entryObjSet.clear();
                batchSgs.clear();
                capturedStampedGroups.clear();
            }
        };
        static thread_local std::unordered_map<std::uint64_t, RetainedStep2bOctObjMeta> sRetainedStep2bOctObjMeta;
        static thread_local RetainedStep2bOctBatchCache sRetainedStep2bOctBatch;
        static thread_local std::vector<std::uint8_t> sStep2bCandFate;

        const auto& step2bCutoverSt = nativeCutoverState();
        const U64 curStep2bTexCommitEpochTop =
            static_cast<U64>(step2bCutoverSt.worldTexCommitSerialAtomic.load(std::memory_order_acquire));
        const U64 curStep2bTexEvictionEpochTop = step2bCutoverSt.worldGpuBudgetEvictionsTotal;
        const U64 curStep2bGltfMatEpochTop = liveGltfMatMutationEpoch();
        const U64 curStep2bVolumeOctreeEpochTop =
            sStaticWorldVolumeOctreeEpoch.load(std::memory_order_acquire);
        const U64 curStep2bRetainedInvTotalTop =
            sStaticWorldRetainedInvalidationsTotal.load(std::memory_order_relaxed);
        const U64 curStep2bLateVboInvEpochTop = firedodo_step2a_cache::lateVboInvalidationEpoch();
        const uint64_t curStep2bGlobalVboEpochTop = firedodoGetGlobalVboEpoch();
        const U64 curStep2bStaticArenaRetiredSigRaw =
            firedodo_step2a_cache::makeStaticArenaRetiredSig(
                sStaticArenaDeadVerts,
                sStaticArenaDeadIndices,
                sStaticArenaRetiredVertSpans.size(),
                sStaticArenaRetiredIdxSpans.size()) ^
            (sStaticArenaRetireSerial * 0x9E3779B97F4A7C15ULL);
        const U64 curStep2bStaticArenaRetiredSigTop =
            (curStep2bStaticArenaRetiredSigRaw == 0u) ? 1u : curStep2bStaticArenaRetiredSigRaw;
        static thread_local U64 sLastObservedStep2bLateVboInvEpoch = 0u;
        static thread_local uint64_t sLastObservedStep2bGlobalVboEpoch = 0u;
        static thread_local U64 sLastObservedStep2bStaticArenaRetiredSig = 0u;
        const bool step2bLateVboInvSinceLastFrame =
            (sLastObservedStep2bLateVboInvEpoch != 0u &&
             curStep2bLateVboInvEpochTop != sLastObservedStep2bLateVboInvEpoch);
        const bool step2bGlobalVboEpochChanged =
            (sLastObservedStep2bGlobalVboEpoch == 0u) ||
            (curStep2bGlobalVboEpochTop != sLastObservedStep2bGlobalVboEpoch);
        const bool step2bVboOrArenaChurnSinceLastFrame =
            step2bLateVboInvSinceLastFrame ||
            step2bGlobalVboEpochChanged ||
            (sLastObservedStep2bStaticArenaRetiredSig != 0u &&
             curStep2bStaticArenaRetiredSigTop != sLastObservedStep2bStaticArenaRetiredSig);

        static thread_local firedodo_step2a_cache::RetainedStep2bOctCaptureBackoffState sRetainedStep2bOctBackoff{};
        static thread_local U32 sLastRealStep2bOctMissMask = 0u;
        static thread_local std::uint64_t sLastObservedStep2bTexDestroyEpoch = 0u;
        const std::uint64_t curStep2bTexDestroyEpoch = firedodoGetD3D12SceneTextureDestroyEpoch();
        if (sLastObservedStep2bTexDestroyEpoch != 0u &&
            curStep2bTexDestroyEpoch != sLastObservedStep2bTexDestroyEpoch)
        {
            // Round 11: A scene-referenced LLViewerTexture was destroyed (e.g. neighbor region
            // removal or texture purge). Clear Step-2b raw LLViewerTexture* replay caches before
            // any tr.tex dereference.
            sStep2bFastReplayCache.clear();
            firedodoStep2bFastReplayClearReverseIndex();
            sRetainedStep2bOctBatch.clear();
            sRetainedStep2bOctObjMeta.clear();
        }
        sLastObservedStep2bTexDestroyEpoch = curStep2bTexDestroyEpoch;
        if (!retainedStep2bOctEnabled || regionChangedOrUnloaded || resetStep2bWorldCandidates ||
            (sStep2bFastReplayCache.empty() && !sRetainedStep2bOctBatch.entries.empty()))
        {
            sRetainedStep2bOctBatch.clear();
            if (regionChangedOrUnloaded || resetStep2bWorldCandidates)
            {
                sRetainedStep2bOctBackoff = {};
                sLastRealStep2bOctMissMask = 0u;
            }
            if (!retainedStep2bOctEnabled || sStep2bFastReplayCache.empty())
            {
                sRetainedStep2bOctObjMeta.clear();
            }
        }
        else if (step2bCandidatesCompacted && sRetainedStep2bOctBatch.epochSnap.valid)
        {
            bool allBatchEntriesSurvived = !sStep2bCompactionIdxRemap.empty();
            if (allBatchEntriesSurvived)
            {
                for (const RetainedStep2bOctBatchEntry& re : sRetainedStep2bOctBatch.entries)
                {
                    if (re.candidateIdx >= sStep2bCompactionIdxRemap.size() ||
                        sStep2bCompactionIdxRemap[re.candidateIdx] < 0)
                    {
                        allBatchEntriesSurvived = false;
                        break;
                    }
                }
            }
            if (allBatchEntriesSurvived)
            {
                for (RetainedStep2bOctBatchEntry& re : sRetainedStep2bOctBatch.entries)
                {
                    re.candidateIdx = static_cast<std::size_t>(sStep2bCompactionIdxRemap[re.candidateIdx]);
                }
                std::size_t dynWrite = 0u;
                for (const std::size_t oldDynIdx : sRetainedStep2bOctBatch.dynamicCandidateIndices)
                {
                    if (oldDynIdx < sStep2bCompactionIdxRemap.size() &&
                        sStep2bCompactionIdxRemap[oldDynIdx] >= 0)
                    {
                        sRetainedStep2bOctBatch.dynamicCandidateIndices[dynWrite++] =
                            static_cast<std::size_t>(sStep2bCompactionIdxRemap[oldDynIdx]);
                    }
                }
                sRetainedStep2bOctBatch.dynamicCandidateIndices.resize(dynWrite);
                sRetainedStep2bOctBatch.epochSnap.cachedCandidateCount = sCachedStep2bCandidates.size();
            }
            else
            {
                sRetainedStep2bOctBatch.clear();
            }
        }

        firedodo_step2a_cache::RetainedStep2bOctCameraPose liveStep2bCameraPose{};
        liveStep2bCameraPose.camOrigin = {camOriginArr[0], camOriginArr[1], camOriginArr[2]};
        for (std::size_t pi = 0u; pi < 5u; ++pi)
        {
            liveStep2bCameraPose.frustumPlanes[pi * 4u + 0u] = step2bFrustumPlanes[pi].valid ? step2bFrustumPlanes[pi].nx : 0.0f;
            liveStep2bCameraPose.frustumPlanes[pi * 4u + 1u] = step2bFrustumPlanes[pi].valid ? step2bFrustumPlanes[pi].ny : 0.0f;
            liveStep2bCameraPose.frustumPlanes[pi * 4u + 2u] = step2bFrustumPlanes[pi].valid ? step2bFrustumPlanes[pi].nz : 0.0f;
            liveStep2bCameraPose.frustumPlanes[pi * 4u + 3u] = step2bFrustumPlanes[pi].valid ? step2bFrustumPlanes[pi].nw : 0.0f;
        }
        liveStep2bCameraPose.sunToLight = {step2bSunToLight[0], step2bSunToLight[1], step2bSunToLight[2]};
        liveStep2bCameraPose.camZoomFactorSq = camZoomFactorSq;
        liveStep2bCameraPose.zFar = zFar;
        liveStep2bCameraPose.sunShadowActive = step2bSunShadowActive;
        liveStep2bCameraPose.dxrOmniRoomActive = step2bDxrOmniRoomActive;
        liveStep2bCameraPose.planarMirrorActive = planarMirrorActive;

        firedodo_step2a_cache::RetainedStep2bOctBatchLiveState liveStep2bBatchState{};
        liveStep2bBatchState.arenaGeneration = sStaticArenaGeneration;
        liveStep2bBatchState.worldTexEvictionEpoch = curStep2bTexEvictionEpochTop;
        liveStep2bBatchState.gltfMatMutationEpoch = curStep2bGltfMatEpochTop;
        liveStep2bBatchState.worldGeneration = step2bWorldGeneration;
        liveStep2bBatchState.volumeOctreeEpoch = curStep2bVolumeOctreeEpochTop;
        liveStep2bBatchState.retainedInvalidationsTotal = curStep2bRetainedInvTotalTop;
        liveStep2bBatchState.lateVboInvEpoch = curStep2bLateVboInvEpochTop;
        liveStep2bBatchState.staticArenaRetiredSig = curStep2bStaticArenaRetiredSigTop;
        liveStep2bBatchState.retainedStampedGroupsHash = frameRetainedStampedGroupsHash;
        liveStep2bBatchState.totalObjects = static_cast<std::size_t>(std::max<S32>(0, totalObjs));
        liveStep2bBatchState.deadObjectCount = curStep2bDeadObjs;
        liveStep2bBatchState.regionCount = curStep2bRegionCount;
        liveStep2bBatchState.cachedCandidateCount = sCachedStep2bCandidates.size();
        liveStep2bBatchState.fastReplayCacheSize = sStep2bFastReplayCache.size();
        liveStep2bBatchState.staticSliceCacheSize = staticVboSliceCache.size();
        liveStep2bBatchState.retainedStampedGroupCount = frameRetainedStampedGroupsCount;
        liveStep2bBatchState.frameNum = frameNum;
        liveStep2bBatchState.cameraPose = liveStep2bCameraPose;
        liveStep2bBatchState.tailIntact = step2bTailIntact;
        liveStep2bBatchState.regionChangedOrUnloaded = regionChangedOrUnloaded;
        liveStep2bBatchState.needFullStep2bRescan = needFullStep2bRescan;
        static thread_local FiredodoFlatStampSet<const LLViewerObject*, 4096u> sStep2aDirtyVolSet;
        sStep2aDirtyVolSet.clear();
        bool dirtyVolOverlapsBatch = false;
        for (LLViewerObject* dirtyVol : sStep2aDirtyVisibleVolumes)
        {
            if (dirtyVol != nullptr)
            {
                sStep2aDirtyVolSet.insert(dirtyVol);
                if (!dirtyVolOverlapsBatch &&
                    sRetainedStep2bOctBatch.epochSnap.valid &&
                    sRetainedStep2bOctBatch.entryObjSet.contains(dirtyVol))
                {
                    dirtyVolOverlapsBatch = true;
                }
            }
        }
        liveStep2bBatchState.hasDirtyVisibleVolumes = dirtyVolOverlapsBatch;

        U32 frameStep2bFastReplayHits = 0u;
        U32 frameStep2bCachedMetaHits = 0u;
        usedRetainedStep2bOctBatch = false;
        allowRetainedStep2bOctBatch =
            retainedStep2bOctEnabled &&
            !showDebugAlpha &&
            tracedPbrFace == nullptr &&
            !traceWorldTextureDemand &&
            !needObjectWorldRot &&
            step2bVisibilitySample == nullptr &&
            !gSnapshot &&
            !gCubeSnapshot &&
            hasStep2bFrustumPlanes;

        const bool needBatchTexCommitVerify =
            sRetainedStep2bOctBatch.epochSnap.valid &&
            (sRetainedStep2bOctBatch.worldTexCommitEpoch != curStep2bTexCommitEpochTop);
        const bool needBatchTexEvictVerify =
            sRetainedStep2bOctBatch.epochSnap.valid &&
            (sRetainedStep2bOctBatch.epochSnap.worldTexEvictionEpoch != curStep2bTexEvictionEpochTop);
        bool batchTexSlotChanged = false;
        if (allowRetainedStep2bOctBatch && (needBatchTexCommitVerify || needBatchTexEvictVerify))
        {
            for (const Step2bCachedReplayTexRef& tr : sRetainedStep2bOctBatch.uniqueTexRefs)
            {
                if (tr.key == 0u) continue;
                if (!firedodoIsWorldTexSrvSlot(tr.slot))
                {
                    if (needBatchTexCommitVerify)
                    {
                        batchTexSlotChanged = true;
                        break;
                    }
                    continue;
                }
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(tr.slot);
                if (wi >= kDirectNativeWorldTexSlotCount ||
                    step2bCutoverSt.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != tr.key ||
                    (!tr.isNormalRole &&
                     step2bCutoverSt.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)))
                {
                    batchTexSlotChanged = true;
                    break;
                }
            }
        }
        liveStep2bBatchState.hasBatchTextureSlotChanged = batchTexSlotChanged;

        const bool needBatchStaticSliceVerify =
            sRetainedStep2bOctBatch.epochSnap.valid &&
            (sRetainedStep2bOctBatch.epochSnap.staticArenaRetiredSig != liveStep2bBatchState.staticArenaRetiredSig ||
             liveStep2bBatchState.staticSliceCacheSize < sRetainedStep2bOctBatch.epochSnap.staticSliceCacheSize);
        bool batchStaticSliceRetired = false;
        if (allowRetainedStep2bOctBatch && needBatchStaticSliceVerify)
        {
            for (const auto& slRef : sRetainedStep2bOctBatch.slices)
            {
                const auto itSl = staticVboSliceCache.find(slRef.sliceKey);
                if (itSl == staticVboSliceCache.end() ||
                    itSl->second.arenaGeneration != sStaticArenaGeneration ||
                    itSl->second.arenaBaseVert != slRef.arenaBaseVert ||
                    itSl->second.arenaFirstIdx != slRef.arenaFirstIdx)
                {
                    batchStaticSliceRetired = true;
                    break;
                }
            }
        }
        liveStep2bBatchState.hasBatchStaticSliceRetired = batchStaticSliceRetired;
        if (sRetainedStep2bOctBatch.epochSnap.valid && !batchStaticSliceRetired &&
            liveStep2bBatchState.staticSliceCacheSize < sRetainedStep2bOctBatch.epochSnap.staticSliceCacheSize)
        {
            sRetainedStep2bOctBatch.epochSnap.staticSliceCacheSize = liveStep2bBatchState.staticSliceCacheSize;
        }
        liveStep2bBatchState.hasBatchRelevantObjListChurn = step2bTailAdmittedAnyNewCand;

        bool batchRelevantOctreeMutation = false;
        if (sRetainedStep2bOctBatch.epochSnap.valid &&
            (sRetainedStep2bOctBatch.epochSnap.volumeOctreeEpoch != liveStep2bBatchState.volumeOctreeEpoch ||
             sRetainedStep2bOctBatch.epochSnap.retainedInvalidationsTotal != liveStep2bBatchState.retainedInvalidationsTotal))
        {
            if (sLastFrameInvalidatedSpatialGroups.empty())
            {
                batchRelevantOctreeMutation = true;
            }
            else
            {
                for (const LLSpatialGroup* invSg : sLastFrameInvalidatedSpatialGroups)
                {
                    if (invSg != nullptr && sRetainedStep2bOctBatch.batchSgs.contains(invSg))
                    {
                        batchRelevantOctreeMutation = true;
                        break;
                    }
                }
            }
        }
        liveStep2bBatchState.hasBatchRelevantOctreeMutation = batchRelevantOctreeMutation;
        if (sRetainedStep2bOctBatch.epochSnap.valid &&
            !batchRelevantOctreeMutation &&
            !step2bTailAdmittedAnyNewCand &&
            liveStep2bBatchState.fastReplayCacheSize < sRetainedStep2bOctBatch.epochSnap.fastReplayCacheSize)
        {
            // Pass 1 validates every retained entry against sStep2bFastReplayCache; reconcile unrelated Stream-2 erasures.
            sRetainedStep2bOctBatch.epochSnap.fastReplayCacheSize = liveStep2bBatchState.fastReplayCacheSize;
        }

        bool batchDroppedStampedGroup = false;
        if (sRetainedStep2bOctBatch.epochSnap.valid &&
            (sRetainedStep2bOctBatch.epochSnap.retainedStampedGroupCount != liveStep2bBatchState.retainedStampedGroupCount ||
             sRetainedStep2bOctBatch.epochSnap.retainedStampedGroupsHash != liveStep2bBatchState.retainedStampedGroupsHash))
        {
            for (const LLSpatialGroup* prevStampedSg : sRetainedStep2bOctBatch.capturedStampedGroups)
            {
                if (prevStampedSg != nullptr && !sRetainedStampedGroupsThisFrame.contains(prevStampedSg))
                {
                    batchDroppedStampedGroup = true;
                    break;
                }
            }
        }
        liveStep2bBatchState.hasDroppedStampedGroup = batchDroppedStampedGroup;

        frameStep2bOctMissMask = 0u;
        if (!allowRetainedStep2bOctBatch)
        {
            frameStep2bOctMissMask |= (1u << 0u);
        }
        if (allowRetainedStep2bOctBatch &&
            firedodo_step2a_cache::canUseRetainedStep2bOctBatchFastPath(
                sRetainedStep2bOctBatch.epochSnap, liveStep2bBatchState, 120u))
        {
            const bool frameHasHiddenNow = !hiddenVbIntervalNodes.empty();
            static thread_local std::vector<std::uint8_t> sBatchEmitFlags;
            const std::size_t entryCount = sRetainedStep2bOctBatch.entries.size();
            sBatchEmitFlags.assign(entryCount, 0u);
            bool batchValid = true;

            // Pass 1: Validate ALL retained entries BEFORE emitting any draw (zero partial emissions on miss).
            for (std::size_t ei = 0u; ei < entryCount; ++ei)
            {
                RetainedStep2bOctBatchEntry& re = sRetainedStep2bOctBatch.entries[ei];
                if (re.candidateIdx >= sCachedStep2bCandidates.size())
                {
                    batchValid = false;
                    break;
                }
                const CachedStep2bCandidate& ce = sCachedStep2bCandidates[re.candidateIdx];
                LLViewerObject* liveObj = (re.hintListIdx >= 0 && re.hintListIdx < totalObjs)
                    ? gObjectList.getObject(re.hintListIdx)
                    : nullptr;
                if (liveObj != re.objPtr &&
                    ce.hintPtr == re.objPtr &&
                    ce.hintListIdx >= 0 && ce.hintListIdx < totalObjs &&
                    gObjectList.getObject(ce.hintListIdx) == re.objPtr)
                {
                    re.hintListIdx = ce.hintListIdx;
                    liveObj = const_cast<LLViewerObject*>(re.objPtr);
                }
                const auto itFastLive = sStep2bFastReplayCache.find(re.objKey64);
                if (liveObj != re.objPtr || !ce.cachedMetaValid || ce.hintPtr != re.objPtr ||
                    itFastLive == sStep2bFastReplayCache.end() ||
                    itFastLive->second.drawable != re.drawable ||
                    itFastLive->second.sg != re.sg ||
                    itFastLive->second.arenaGeneration != sStaticArenaGeneration ||
                    itFastLive->second.texRefs.size() != re.texCount)
                {
                    batchValid = false;
                    break;
                }
                const bool objBad = (liveObj == nullptr || liveObj->isDead() ||
                                     liveObj->isHUDAttachment() || liveObj->isAttachment());
                LLDrawable* liveDraw = (!objBad) ? liveObj->mDrawable.get() : nullptr;
                LLVOVolume* liveVov = (!objBad) ? fastAsVolume(liveObj) : nullptr;
                const F32 liveVolDetail = (liveVov != nullptr && liveVov->getVolume() != nullptr)
                    ? liveVov->getVolume()->getDetail()
                    : -1.0f;
                const bool liveMeshStale =
                    (liveVov != nullptr && liveVov->isMesh() &&
                     (!liveVov->isMeshAtTargetLod() ||
                      liveVov->hasStaleMeshFaceGeometry() ||
                      liveVolDetail != itFastLive->second.volumeDetail ||
                      liveVov->getLOD() != itFastLive->second.volumeLod));
                const bool drawBad = (liveDraw == nullptr || liveDraw->isDead() ||
                                      liveDraw->isActive() ||
                                      liveDraw->isState(LLDrawable::ANIMATED_CHILD | LLDrawable::FORCE_INVISIBLE) ||
                                      liveVov == nullptr || liveVov->isRiggedMesh() ||
                                      liveVov->isAnimatedObject() || liveVov->isFlexibleFast() ||
                                      liveVov->mTextureAnimp != nullptr ||
                                      liveMeshStale);
                LLSpatialGroup* liveSg = (!drawBad) ? liveDraw->getSpatialGroup() : nullptr;
                const bool reWasUnbuiltBehindCam = (re.vbCount == 0u);
                const bool sgBad = (liveSg == nullptr || liveSg->isDead() ||
                                    (reWasUnbuiltBehindCam
                                         ? (!planarMirrorActive || liveSg->isVisible() || !liveSg->mDrawMap.empty())
                                         : (liveSg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) ||
                                            liveSg->mDrawMap.empty())));
                LLViewerRegion* liveReg = (!drawBad) ? (liveDraw->getRegion() ? liveDraw->getRegion() : liveObj->getRegion()) : nullptr;
                const LLMatrix4* liveMm = liveReg ? &(liveReg->mRenderMatrix) : nullptr;
                const LLVector3 livePos = (!objBad) ? liveObj->getPositionAgent() : LLVector3::zero;

                firedodo_step2a_cache::RetainedStep2bOctEntrySnapshot eSnap{};
                eSnap.objPtr = re.objPtr;
                eSnap.drawablePtr = re.drawable;
                eSnap.sgPtr = re.sg;
                eSnap.modelMatPtr = re.modelMatPtr;
                eSnap.arenaGeneration = sRetainedStep2bOctBatch.epochSnap.arenaGeneration;
                eSnap.worldTexCommitEpoch = sRetainedStep2bOctBatch.worldTexCommitEpoch;
                eSnap.worldTexEvictionEpoch = sRetainedStep2bOctBatch.epochSnap.worldTexEvictionEpoch;
                eSnap.gltfMatMutationEpoch = sRetainedStep2bOctBatch.epochSnap.gltfMatMutationEpoch;
                eSnap.faceBindingStamp = re.faceBindingStamp;
                eSnap.drawableState = re.drawableState;
                eSnap.numFaces = re.numFaces;
                eSnap.localId = re.localId;
                eSnap.posAgent = re.posAgent;
                eSnap.modelMat12 = re.modelMat12;
                eSnap.hasAnyGltfMat = re.hasAnyGltfMat;

                firedodo_step2a_cache::RetainedStep2bOctEntryLiveState eLive{};
                eLive.liveObjPtr = liveObj;
                eLive.liveDrawablePtr = liveDraw;
                eLive.liveSgPtr = liveSg;
                eLive.liveModelMatPtr = liveMm;
                eLive.liveModelMat12 = liveMm ? &liveMm->mMatrix[0][0] : nullptr;
                eLive.arenaGeneration = sStaticArenaGeneration;
                eLive.worldTexCommitEpoch = curStep2bTexCommitEpochTop;
                eLive.worldTexEvictionEpoch = curStep2bTexEvictionEpochTop;
                eLive.gltfMatMutationEpoch = curStep2bGltfMatEpochTop;
                eLive.faceBindingStamp = (!drawBad) ? liveDraw->getOwnerFaceBindingStamp() : 0u;
                eLive.drawableState = (!drawBad) ? liveDraw->getState() : 0u;
                eLive.numFaces = (!drawBad) ? liveDraw->getNumFaces() : 0;
                eLive.frameNum = frameNum;
                eLive.posAgent = {livePos.mV[0], livePos.mV[1], livePos.mV[2]};
                eLive.objDeadOrAttachmentOrHud = objBad;
                eLive.drawableDeadOrDynamic = drawBad;
                eLive.sgDeadOrDirty = sgBad;
                eLive.candidateMetaValid = ce.cachedMetaValid;
                eLive.hasLateVboInvalidations = step2bVboOrArenaChurnSinceLastFrame;

                const auto eDec = firedodo_step2a_cache::evaluateRetainedStep2bOctEntry(eSnap, eLive);
                if (!eDec.valid)
                {
                    batchValid = false;
                    break;
                }
                if (isObjKey64Rendered(re.objKey64) || renderedDrawables.contains(liveDraw))
                {
                    sBatchEmitFlags[ei] = 0u;
                    continue;
                }
                if (eDec.needGltfAudit)
                {
                    const std::uint64_t liveGltfStamp = computeDrawableGltfMatContentStamp(liveDraw, liveObj);
                    if (liveGltfStamp != re.gltfMatContentStamp)
                    {
                        bumpLiveGltfMatMutationEpoch();
                        batchValid = false;
                        break;
                    }
                }
                if (eDec.needVboAudit)
                {
                    for (U32 si = 0u; si < re.sliceCount; ++si)
                    {
                        const auto& slRef = sRetainedStep2bOctBatch.slices[re.sliceStart + si];
                        const auto itSl = staticVboSliceCache.find(slRef.sliceKey);
                        if (itSl == staticVboSliceCache.end() ||
                            itSl->second.arenaGeneration != sStaticArenaGeneration ||
                            itSl->second.arenaBaseVert != slRef.arenaBaseVert ||
                            itSl->second.arenaFirstIdx != slRef.arenaFirstIdx)
                        {
                            batchValid = false;
                            break;
                        }
                    }
                    if (!batchValid) break;
                }
                for (U32 vi = 0u; vi < re.vbCount; ++vi)
                {
                    const auto& vm = sRetainedStep2bOctBatch.vbMarks[re.vbStart + vi];
                    if (const FrameVboStampPair* cachedStamp = frameVboStamps.findPtr(vm.vb))
                    {
                        if (cachedStamp->serial != vm.vboSerial || cachedStamp->epoch != vm.vboEpoch)
                        {
                            batchValid = false;
                            break;
                        }
                    }
                    else if (eDec.needVboAudit)
                    {
                        uint64_t liveSerial = 0u;
                        uint32_t liveEpoch = 0u;
                        queryVboSerialAndEpochCached(vm.vb, liveSerial, liveEpoch);
                        if (liveSerial != vm.vboSerial || liveEpoch != vm.vboEpoch)
                        {
                            batchValid = false;
                            break;
                        }
                    }
                    if (isVbRangeRendered(vm.vb, vm.vStart, vm.vEnd) ||
                        (frameHasHiddenNow && doesVbRangeOverlapHidden(vm.vb, vm.vStart, vm.vEnd)))
                    {
                        batchValid = false;
                        break;
                    }
                }
                if (!batchValid) break;
                sBatchEmitFlags[ei] = 1u;
            }

            // Pass 2: Direct O(N_draws) replay of all validated clean static Step-2bOct draws!
            if (batchValid)
            {
                if (needBatchTexCommitVerify || needBatchTexEvictVerify)
                {
                    sRetainedStep2bOctBatch.worldTexCommitEpoch = curStep2bTexCommitEpochTop;
                    sRetainedStep2bOctBatch.epochSnap.worldTexEvictionEpoch = curStep2bTexEvictionEpochTop;
                }
                if (needBatchStaticSliceVerify)
                {
                    sRetainedStep2bOctBatch.epochSnap.staticArenaRetiredSig = curStep2bStaticArenaRetiredSigTop;
                }
                sRetainedStep2bOctBatch.epochSnap.volumeOctreeEpoch = curStep2bVolumeOctreeEpochTop;
                sRetainedStep2bOctBatch.epochSnap.retainedInvalidationsTotal = curStep2bRetainedInvTotalTop;
                sRetainedStep2bOctBatch.epochSnap.totalObjects = liveStep2bBatchState.totalObjects;
                sRetainedStep2bOctBatch.epochSnap.deadObjectCount = liveStep2bBatchState.deadObjectCount;
                const U32 savedBatchGoal = texResolverPtr->activeDrawScreenGoalDim;
                for (std::size_t ei = 0u; ei < entryCount; ++ei)
                {
                    if (mergedDraws.size() >= kMaxDirectNativeSceneDraws)
                    {
                        break;
                    }
                    const RetainedStep2bOctBatchEntry& re = sRetainedStep2bOctBatch.entries[ei];
                    if (sBatchEmitFlags[ei] == 0u)
                    {
                        continue;
                    }
                    const bool refreshBatchStatsNow = (((frameNum + re.localId) & 7u) == 0u);
                    for (U32 ti = 0u; ti < re.texCount; ++ti)
                    {
                        const auto& tr = sRetainedStep2bOctBatch.texRefs[re.texStart + ti];
                        if (tr.tex && (refreshBatchStatsNow || !firedodoIsWorldTexSrvSlot(tr.slot)))
                        {
                            texResolverPtr->activeDrawScreenGoalDim = tr.goalDim;
                            refreshReplayedWorldTextureStats(
                                tr.tex,
                                static_cast<float>(tr.goalDim) * static_cast<float>(tr.goalDim),
                                tr.slot,
                                tr.isNormalRole);
                        }
                        if (firedodoIsWorldTexSrvSlot(tr.slot) && tr.key != 0u)
                        {
                            harvestedTextureKeys.note(tr.slot, tr.key);
                            touchWorldTexSlotFrame(tr.slot);
                        }
                    }
                    if (((frameNum + re.localId) & 31u) == 0u)
                    {
                        if (auto itFastMut = sStep2bFastReplayCache.find(re.objKey64);
                            itFastMut != sStep2bFastReplayCache.end())
                        {
                            itFastMut->second.lastUsedFrame = frameNum;
                            itFastMut->second.worldTexCommitEpoch = curStep2bTexCommitEpochTop;
                        }
                        for (U32 si = 0u; si < re.sliceCount; ++si)
                        {
                            const auto& slRef = sRetainedStep2bOctBatch.slices[re.sliceStart + si];
                            if (auto itSl = staticVboSliceCache.find(slRef.sliceKey);
                                itSl != staticVboSliceCache.end())
                            {
                                itSl->second.lastUsedFrame = frameNum;
                            }
                        }
                    }
                    for (U32 vi = 0u; vi < re.vbCount; ++vi)
                    {
                        const auto& vm = sRetainedStep2bOctBatch.vbMarks[re.vbStart + vi];
                        markVbRangeRendered(vm.vb, vm.vStart, vm.vEnd, vm.sliceKey);
                    }
                    const bool checkBatchMultiLod =
                        persistentGpuSceneWant &&
                        re.objKey64 != 0u &&
                        firedodo_d3d12_gpu_scene::isVolumeOwnedWithResidentLods(re.objKey64);
                    bool allBatchDrawsHaveMultiLod = (re.drawCount > 0u);
                    for (U32 di = 0u; di < re.drawCount; ++di)
                    {
                        if (mergedDraws.size() >= kMaxDirectNativeSceneDraws ||
                            staticDrawsEmitted >= kMaxDirectNativeStaticDraws)
                        {
                            allBatchDrawsHaveMultiLod = false;
                            break;
                        }
                        const Step2bCachedReplayDraw& cd = sRetainedStep2bOctBatch.draws[re.drawStart + di];
                        if (checkBatchMultiLod)
                        {
                            const auto itLod = (cd.multiLodSliceKey != 0u)
                                ? sSliceKeyToMultiLodMap.find(cd.multiLodSliceKey)
                                : sSliceKeyToMultiLodMap.end();
                            if (itLod == sSliceKeyToMultiLodMap.end() ||
                                itLod->second.arenaGen != sStaticArenaGeneration ||
                                (itLod->second.lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) == 0u)
                            {
                                allBatchDrawsHaveMultiLod = false;
                            }
                        }
                        D3D12NativeMeshDrawItem draw = cd.drawTemplate;
                        draw.worldMatrixCamRel[3] = cd.worldTranslation[0] - camOriginArr[0];
                        draw.worldMatrixCamRel[7] = cd.worldTranslation[1] - camOriginArr[1];
                        draw.worldMatrixCamRel[11] = cd.worldTranslation[2] - camOriginArr[2];
                        sPendingExactWorldTrans = {
                            cd.worldTranslation[0],
                            cd.worldTranslation[1],
                            cd.worldTranslation[2]};
                        sPendingExactWorldTransValid = true;
                        sPendingMultiLodSliceKey = cd.multiLodSliceKey;
                        sPendingVolObjKey64 = cd.volObjKey64;
                        pushMergedDraw(draw, cd.velKey, false, /*alreadySanitized=*/true);
                        ++staticArenaDrawsEmittedThisFrame;
                        ++staticDrawsEmitted;
                        staticIndicesEmitted += draw.indexCount;
                        if (cd.firstSubOfSlice)
                        {
                            staticVertsEmitted += cd.vCount;
                        }
                        if (draw.pipelineKind == 3u)
                        {
                            ++waterDrawsEmitted;
                        }
                    }
                    if (checkBatchMultiLod && !allBatchDrawsHaveMultiLod)
                    {
                        firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(re.objKey64);
                    }
                    markObjKey64Rendered(re.objKey64);
                    ++frameStep2bFastReplayHits;
                    ++frameStep2bCachedMetaHits;
                    if (rebuildPickablesThisFrame &&
                        re.hasPickTemplate &&
                        recorded.size() < kMaxPickableRecordsPerFrame &&
                        !sRecordedPickableObjs.contains(re.objPtr))
                    {
                        const float dx = re.pickCenterAgent[0] - orig.mV[0];
                        const float dy = re.pickCenterAgent[1] - orig.mV[1];
                        const float dz = re.pickCenterAgent[2] - orig.mV[2];
                        if ((dx * dx + dy * dy + dz * dz) <= pickMaxDistSq)
                        {
                            sRecordedPickableObjs.insert(re.objPtr);
                            D3D12PickableObjectRecord rec = re.pickTemplate;
                            rec.centerCamRel = {dx, dy, dz};
                            rec.canSelect = re.pickTemplate.canSelect && (re.objPtr->getRegion() == agentRegionNow);
                            recorded.push_back(rec);
                        }
                    }
                }
                texResolverPtr->activeDrawScreenGoalDim = savedBatchGoal;
                usedRetainedStep2bOctBatch = true;
                sLastRealStep2bOctMissMask = 0u;
            }
            else
            {
                frameStep2bOctMissMask |= (1u << 15u);
                sLastRealStep2bOctMissMask = frameStep2bOctMissMask & 0xFFFFu;
                sRetainedStep2bOctBatch.clear();
            }
        }
        else
        {
            const auto& snapChk = sRetainedStep2bOctBatch.epochSnap;
            const auto& liveChk = liveStep2bBatchState;
            if (!snapChk.valid)
            {
                frameStep2bOctMissMask |= (1u << 1u) | ((sLastRealStep2bOctMissMask & 0xFFFFu) << 16u);
            }
            else
            {
                if ((!liveChk.tailIntact && liveChk.hasBatchRelevantObjListChurn) ||
                    liveChk.regionChangedOrUnloaded || liveChk.needFullStep2bRescan)
                    frameStep2bOctMissMask |= (1u << 2u);
                if (liveChk.hasDirtyVisibleVolumes)
                    frameStep2bOctMissMask |= (1u << 3u);
                if (liveChk.hasBatchTextureSlotChanged)
                    frameStep2bOctMissMask |= (1u << 4u);
                if (snapChk.arenaGeneration != liveChk.arenaGeneration ||
                    snapChk.gltfMatMutationEpoch != liveChk.gltfMatMutationEpoch ||
                    snapChk.worldGeneration != liveChk.worldGeneration)
                    frameStep2bOctMissMask |= (1u << 5u);
                if (snapChk.volumeOctreeEpoch != liveChk.volumeOctreeEpoch &&
                    liveChk.hasBatchRelevantOctreeMutation)
                    frameStep2bOctMissMask |= (1u << 6u);
                if (snapChk.retainedInvalidationsTotal != liveChk.retainedInvalidationsTotal &&
                    liveChk.hasBatchRelevantOctreeMutation)
                    frameStep2bOctMissMask |= (1u << 7u);
                if (snapChk.lateVboInvEpoch != liveChk.lateVboInvEpoch)
                    frameStep2bOctMissMask |= (1u << 8u);
                if (snapChk.staticArenaRetiredSig != liveChk.staticArenaRetiredSig &&
                    liveChk.hasBatchStaticSliceRetired)
                    frameStep2bOctMissMask |= (1u << 9u);
                if ((snapChk.retainedStampedGroupCount != liveChk.retainedStampedGroupCount ||
                     snapChk.retainedStampedGroupsHash != liveChk.retainedStampedGroupsHash) &&
                    liveChk.hasDroppedStampedGroup)
                    frameStep2bOctMissMask |= (1u << 10u);
                if (((snapChk.totalObjects != liveChk.totalObjects ||
                      snapChk.deadObjectCount != liveChk.deadObjectCount) &&
                     liveChk.hasBatchRelevantObjListChurn) ||
                    snapChk.regionCount != liveChk.regionCount)
                    frameStep2bOctMissMask |= (1u << 11u);
                if (snapChk.cachedCandidateCount != liveChk.cachedCandidateCount ||
                    liveChk.fastReplayCacheSize < snapChk.fastReplayCacheSize ||
                    liveChk.staticSliceCacheSize < snapChk.staticSliceCacheSize)
                    frameStep2bOctMissMask |= (1u << 12u);
                if (liveChk.frameNum < snapChk.capturedFrame || (liveChk.frameNum - snapChk.capturedFrame) >= 120u)
                    frameStep2bOctMissMask |= (1u << 13u);
                if (!firedodo_step2a_cache::isRetainedStep2bOctCameraPoseCompatible(
                        snapChk.cameraPose, liveChk.cameraPose, 0.08f, 0.003f))
                    frameStep2bOctMissMask |= (1u << 14u);
                sLastRealStep2bOctMissMask = frameStep2bOctMissMask & 0xFFFFu;
            }
            sRetainedStep2bOctBatch.clear();
        }

        canCaptureRetainedStep2bOctBatch =
            allowRetainedStep2bOctBatch &&
            !usedRetainedStep2bOctBatch &&
            (frameStep2aRetainedCaptures == 0u) &&
            firedodo_step2a_cache::shouldCaptureRetainedStep2bOctBatch(sRetainedStep2bOctBackoff, liveStep2bBatchState);
        if (canCaptureRetainedStep2bOctBatch)
        {
            sStep2bCandFate.assign(sCachedStep2bCandidates.size(), 0u);
        }

        // R145: O(1) suppressed/proxy/off-frustum avatar set so Step 2bOct rejects their
        // attachments directly without requiring avatar_harvest to insert ~16K keys/frame
        // into renderedObjKeys64 via stampAllAvatarAttachmentsRendered.
        static thread_local FiredodoFlatStampSet<const LLVOAvatar*, 512u> sStep2bSuppressedAvPtrs;
        sStep2bSuppressedAvPtrs.clear();
        bool anyStep2bSuppressedAv = false;
        for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
        {
            const auto& avDec = sRoFrameAvatarDecisions[di];
            if (!avDec.isSelf && avDec.avatarp != nullptr &&
                (avDec.isInvisible || avDec.isCloudUnready || avDec.isJellyDoll ||
                 avDec.suppress3DInMainView || avDec.culledOffFrustum ||
                 (avDec.useAnimatedProxy && !avDec.proxyDiscoveryHold && !avDec.proxyCrossfadeActive)))
            {
                sStep2bSuppressedAvPtrs.insert(avDec.avatarp);
                anyStep2bSuppressedAv = true;
            }
        }

        auto appendStep2bPlainCandidate = [&](
            LLViewerObject* obj,
            U32 knownLocalId,
            LLPCode knownPcode,
            bool fromDirtyVisibleGroup,
            CachedStep2bCandidate* optCacheEntry = nullptr,
            S32 candIdx = -1) {
            if (!obj || obj->isDead() || obj->isHUDAttachment() || sStep2bVisitedObjs.contains(obj))
            {
                return;
            }
            // Fast O(1) skip for objects belonging to clean retained Step-2a groups already emitted this frame.
            // Always check renderedDrawables.contains(fastD) (O(1) flat-set lookup) before skipping so
            // unrendered/off-frustum/excluded drawables in a partially-retained group are never missed.
            if (optCacheEntry != nullptr &&
                !fromDirtyVisibleGroup &&
                optCacheEntry->cachedMetaValid &&
                optCacheEntry->cachedSg != nullptr &&
                sRetainedStampedGroupsThisFrame.contains(optCacheEntry->cachedSg))
            {
                LLDrawable* fastD = obj->mDrawable.get();
                if (fastD != nullptr &&
                    fastD == optCacheEntry->cachedDrawable &&
                    fastD->getSpatialGroup() == optCacheEntry->cachedSg &&
                    renderedDrawables.contains(fastD))
                {
                    return;
                }
            }
            const U32 objLocalId = (knownLocalId != 0u) ? knownLocalId : static_cast<U32>(obj->getLocalID());
            const std::uint64_t objKey64 = makeRegionScopedObjKey64(obj->getRegion(), objLocalId);
            if (isObjKey64Rendered(objKey64))
            {
                if (canCaptureRetainedStep2bOctBatch && candIdx >= 0 &&
                    static_cast<std::size_t>(candIdx) < sStep2bCandFate.size())
                {
                    LLDrawable* rdCheck = obj->mDrawable.get();
                    LLSpatialGroup* sgCheck = (rdCheck && !rdCheck->isDead()) ? rdCheck->getSpatialGroup() : nullptr;
                    if (!sgCheck || !sRetainedStampedGroupsThisFrame.contains(sgCheck))
                    {
                        sStep2bCandFate[static_cast<std::size_t>(candIdx)] = 1u;
                    }
                }
                return;
            }
            const std::uint16_t attOwnerDecIdx = sRoFrameAttachmentOwners.findByObjLocalId(objLocalId);
            if (attOwnerDecIdx != 0u && attOwnerDecIdx < sRoFrameAvatarDecisions.size())
            {
                const auto& ownerDec = sRoFrameAvatarDecisions[attOwnerDecIdx];
                if ((!ownerDec.isSelf &&
                     (ownerDec.isInvisible || ownerDec.isCloudUnready || ownerDec.isJellyDoll ||
                      ownerDec.suppress3DInMainView || ownerDec.culledOffFrustum ||
                      (ownerDec.useAnimatedProxy && !ownerDec.proxyDiscoveryHold && !ownerDec.proxyCrossfadeActive))) ||
                    (ownerDec.isSelf && !sBakeRedirect.active && !retainMouselookHiddenSelfDraws && isSelfDrawInfoHiddenInMouselook(nullptr, objLocalId)))
                {
                    markObjKey64Rendered(objKey64);
                    return;
                }
            }
            else if (obj->isAttachment() && anyStep2bSuppressedAv)
            {
                if (LLVOAvatar* attAvFast = resolveObjAttachmentAvatar(obj);
                    attAvFast != nullptr && sStep2bSuppressedAvPtrs.contains(attAvFast))
                {
                    markObjKey64Rendered(objKey64);
                    return;
                }
            }
            if ((obj->mReflectionProbe.notNull() || obj->isReflectionProbe()) &&
                !isSinglePrimAuthoredMirrorSurface(obj))
            {
                return;
            }
            const LLPCode pcode = (knownPcode != 0) ? knownPcode : obj->getPCode();
            if (pcode != LL_PCODE_VOLUME &&
                pcode != LL_PCODE_LEGACY_TREE &&
                pcode != LL_PCODE_LEGACY_GRASS)
            {
                return;
            }
            sStep2bVisitedObjs.insert(obj);

            if (!obj->isAttachment() && obj->mDrawable.notNull() && !obj->mDrawable->isDead())
            {
                LLDrawable* d = obj->mDrawable.get();
                if (renderedDrawables.contains(d))
                {
                    markObjKey64Rendered(objKey64);
                    if (canCaptureRetainedStep2bOctBatch && candIdx >= 0 &&
                        static_cast<std::size_t>(candIdx) < sStep2bCandFate.size())
                    {
                        LLSpatialGroup* sgRd = d->getSpatialGroup();
                        if (!sgRd || !sRetainedStampedGroupsThisFrame.contains(sgRd))
                        {
                            sStep2bCandFate[static_cast<std::size_t>(candIdx)] = 1u;
                        }
                    }
                    return;
                }
                const bool isLegacyTreeOrGrassCand =
                    (pcode == LL_PCODE_LEGACY_TREE || pcode == LL_PCODE_LEGACY_GRASS);
                LLSpatialGroup* sg = d->getSpatialGroup();
                const bool sgUnbuiltStaticBehindCam =
                    planarMirrorActive &&
                    sg != nullptr &&
                    !sg->isDead() &&
                    !sg->isVisible() &&
                    sg->mDrawMap.empty();
                const bool sgDirtyOrUnbuilt =
                    sg == nullptr ||
                    sg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) ||
                    sg->mDrawMap.empty();
                const bool sgAllowsCachedMeta = !sgDirtyOrUnbuilt || sgUnbuiltStaticBehindCam;
                if (!fromDirtyVisibleGroup &&
                    !isLegacyTreeOrGrassCand &&
                    !sgDirtyOrUnbuilt &&
                    hasAnyPipelineVisibleGroups &&
                    staticDrawsEmitted < (kMaxDirectNativeStaticDraws - 64u) &&
                    !d->isActive() &&
                    !d->isState(LLDrawable::ANIMATED_CHILD) &&
                    !sg->isDead() &&
                    sg->isVisible() &&
                    sg->mDistance > 32.0f &&
                    sg->mPixelArea > 0.0f &&
                    sg->mPixelArea < 3.14159f)
                {
                    markObjKey64Rendered(objKey64);
                    return;
                }
                if (optCacheEntry != nullptr &&
                    !fromDirtyVisibleGroup &&
                    !isLegacyTreeOrGrassCand &&
                    sgAllowsCachedMeta &&
                    !needObjectWorldRot &&
                    !d->isActive() &&
                    !d->isState(LLDrawable::ANIMATED_CHILD) &&
                    !sg->isDead() &&
                    optCacheEntry->cachedMetaValid &&
                    optCacheEntry->cachedDrawable == d &&
                    optCacheEntry->cachedSg == sg &&
                    optCacheEntry->cachedRegion == obj->getRegion() &&
                    optCacheEntry->cachedDrawableState == d->getState())
                {
                    const float dx = optCacheEntry->cachedPos[0] - orig.mV[0];
                    const float dy = optCacheEntry->cachedPos[1] - orig.mV[1];
                    const float dz = optCacheEntry->cachedPos[2] - orig.mV[2];
                    if ((dx * dx + dy * dy + dz * dz) > step2bFallbackDistSqLimit)
                    {
                        return;
                    }
                    Step2bPlainCandidate fastCand{};
                    fastCand.obj = obj;
                    fastCand.pos[0] = optCacheEntry->cachedPos[0];
                    fastCand.pos[1] = optCacheEntry->cachedPos[1];
                    fastCand.pos[2] = optCacheEntry->cachedPos[2];
                    fastCand.cullPos[0] = optCacheEntry->cachedPos[0];
                    fastCand.cullPos[1] = optCacheEntry->cachedPos[1];
                    fastCand.cullPos[2] = optCacheEntry->cachedPos[2];
                    fastCand.rot[3] = 1.0f;
                    fastCand.extMin[0] = optCacheEntry->cachedExtMin[0];
                    fastCand.extMin[1] = optCacheEntry->cachedExtMin[1];
                    fastCand.extMin[2] = optCacheEntry->cachedExtMin[2];
                    fastCand.extMax[0] = optCacheEntry->cachedExtMax[0];
                    fastCand.extMax[1] = optCacheEntry->cachedExtMax[1];
                    fastCand.extMax[2] = optCacheEntry->cachedExtMax[2];
                    fastCand.baseRad = optCacheEntry->cachedBaseRad;
                    fastCand.candidateIdx = candIdx;
                    fastCand.hasSpatialExtents = optCacheEntry->cachedHasSpatialExtents;
                    if (canCaptureRetainedStep2bOctBatch && candIdx >= 0 &&
                        static_cast<std::size_t>(candIdx) < sStep2bCandFate.size())
                    {
                        sStep2bCandFate[static_cast<std::size_t>(candIdx)] = 2u;
                    }
                    sStep2bPlainCandidates.push_back(fastCand);
                    ++frameStep2bCachedMetaHits;
                    return;
                }
                if (isLegacyTreeOrGrassCand || fromDirtyVisibleGroup || sgDirtyOrUnbuilt)
                {
                    const LLVector3 dp = obj->getPositionAgent() - orig;
                    if (dp.magVecSquared() > step2bMaxZFarDistSq)
                    {
                        return;
                    }
                }
                else if (sg != nullptr && !d->isState(LLDrawable::ANIMATED_CHILD))
                {
                    const LLVector3 dp = obj->getPositionAgent() - orig;
                    if (dp.magVecSquared() > step2bFallbackDistSqLimit)
                    {
                        LLVOVolume* vov = (pcode == LL_PCODE_VOLUME) ? fastAsVolume(obj) : nullptr;
                        const bool isDynamicSpecial =
                            d->isActive() ||
                            (vov != nullptr && (vov->isRiggedMesh() || vov->isAnimatedObject() || vov->mTextureAnimp != nullptr));
                        if (!isDynamicSpecial)
                        {
                            return;
                        }
                    }
                }
            }

            // Compute true agent-space world position & rotation on main thread into plain POD struct
            LLVector3 p = obj->getPositionAgent();
            LLQuaternion q = needObjectWorldRot
                ? resolveEffectiveObjectRotation(obj, obj->getWorldRotation())
                : LLQuaternion::DEFAULT;
            const bool isAttachment = obj->isAttachment();
            LLVOAvatar* attAv = isAttachment ? resolveObjAttachmentAvatar(obj) : nullptr;
            const bool isSelfAttachment = isAttachment && attAv && !attAv->isDead() && (attAv->isSelf() != false);
            if (isSelfAttachment && !sBakeRedirect.active && !retainMouselookHiddenSelfDraws && isSelfDrawInfoHiddenInMouselook(nullptr, objLocalId))
            {
                markObjKey64Rendered(objKey64);
                return;
            }
            if (isAttachment && obj->mDrawable.notNull() && !obj->mDrawable->isDead())
            {
                p = obj->mDrawable->getWorldPosition();
                if (needObjectWorldRot)
                {
                    q = obj->mDrawable->getWorldRotation();
                }
            }
            else if (!obj->isRootEdit() && (needObjectWorldRot || obj->mDrawable.isNull() || obj->mDrawable->isDead()))
            {
                LLViewerObject* parentObj = static_cast<LLViewerObject*>(obj->getParent());
                if (parentObj && !parentObj->isDead())
                {
                    const LLVector3 rootPos = parentObj->getPositionAgent();
                    const LLQuaternion rootRot = resolveEffectiveObjectRotation(parentObj, parentObj->getWorldRotation());
                    p = rootPos + (obj->getPosition() * rootRot);
                    if (needObjectWorldRot)
                    {
                        q = obj->getRotation() * rootRot;
                    }
                }
            }

            Step2bPlainCandidate cand{};
            cand.obj = obj;
            cand.pos[0] = p.mV[0];
            cand.pos[1] = p.mV[1];
            cand.pos[2] = p.mV[2];
            if (isAttachment && !isSelfAttachment && attAv && !attAv->isDead())
            {
                LLVector3 avRootPos = attAv->getRenderPosition();
                if (!std::isfinite(avRootPos.mV[0]) || !std::isfinite(avRootPos.mV[1]) || !std::isfinite(avRootPos.mV[2]))
                {
                    avRootPos = attAv->getPositionAgent();
                }
                cand.cullPos[0] = avRootPos.mV[0];
                cand.cullPos[1] = avRootPos.mV[1];
                cand.cullPos[2] = avRootPos.mV[2];
            }
            else
            {
                cand.cullPos[0] = p.mV[0];
                cand.cullPos[1] = p.mV[1];
                cand.cullPos[2] = p.mV[2];
            }
            cand.rot[0] = q.mQ[0];
            cand.rot[1] = q.mQ[1];
            cand.rot[2] = q.mQ[2];
            cand.rot[3] = q.mQ[3];
            cand.isAttachment = isAttachment;
            cand.isSelfAttachment = isSelfAttachment;
            if (isAttachment && !isSelfAttachment)
            {
                cand.hasSpatialExtents = false;
                cand.baseRad = 4.5f;
            }
            else if (obj->mDrawable.notNull() && !obj->mDrawable->isDead())
            {
                if (obj->mDrawable->getEntry() != nullptr)
                {
                    const LLVector4a* ext = obj->mDrawable->getSpatialExtents();
                    if (ext)
                    {
                        const F32* eMin = ext[0].getF32ptr();
                        const F32* eMax = ext[1].getF32ptr();
                        if (eMin && eMax &&
                            std::isfinite(eMin[0]) && std::isfinite(eMin[1]) && std::isfinite(eMin[2]) &&
                            std::isfinite(eMax[0]) && std::isfinite(eMax[1]) && std::isfinite(eMax[2]) &&
                            (eMax[0] > eMin[0] || eMax[1] > eMin[1] || eMax[2] > eMin[2]))
                        {
                            cand.extMin[0] = eMin[0];
                            cand.extMin[1] = eMin[1];
                            cand.extMin[2] = eMin[2];
                            cand.extMax[0] = eMax[0];
                            cand.extMax[1] = eMax[1];
                            cand.extMax[2] = eMax[2];
                            cand.hasSpatialExtents = true;
                        }
                    }
                }
                if (!isAttachment)
                {
                    const LLVector3 s = obj->getScale();
                    const float drawRad = obj->mDrawable->getRadius();
                    const float maxScale = std::max(s.mV[0], std::max(s.mV[1], s.mV[2]));
                    cand.baseRad = std::max({1.0f, drawRad * 1.25f, maxScale * 0.9f});
                }
            }
            else if (!isAttachment)
            {
                const LLVector3 s = obj->getScale();
                const float maxScale = std::max(s.mV[0], std::max(s.mV[1], s.mV[2]));
                cand.baseRad = std::max(1.0f, maxScale * 0.9f);
            }
            if (optCacheEntry != nullptr)
            {
                LLDrawable* dMeta = obj->mDrawable.get();
                LLSpatialGroup* sgMeta = dMeta ? dMeta->getSpatialGroup() : nullptr;
                LLVOVolume* vovMeta = (pcode == LL_PCODE_VOLUME) ? fastAsVolume(obj) : nullptr;
                if (!fromDirtyVisibleGroup &&
                    !isAttachment &&
                    !needObjectWorldRot &&
                    pcode == LL_PCODE_VOLUME &&
                    dMeta != nullptr &&
                    !dMeta->isDead() &&
                    !dMeta->isActive() &&
                    !dMeta->isState(LLDrawable::ANIMATED_CHILD) &&
                    sgMeta != nullptr &&
                    !sgMeta->isDead() &&
                    ((!sgMeta->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) &&
                      !sgMeta->mDrawMap.empty()) ||
                     (planarMirrorActive && !sgMeta->isVisible() && sgMeta->mDrawMap.empty())) &&
                    (vovMeta == nullptr || (!vovMeta->isRiggedMesh() && !vovMeta->isAnimatedObject() && !vovMeta->isFlexibleFast() && vovMeta->mTextureAnimp == nullptr)))
                {
                    optCacheEntry->cachedDrawable = dMeta;
                    optCacheEntry->cachedSg = sgMeta;
                    optCacheEntry->cachedRegion = obj->getRegion();
                    optCacheEntry->cachedDrawableState = dMeta->getState();
                    optCacheEntry->cachedPos[0] = cand.pos[0];
                    optCacheEntry->cachedPos[1] = cand.pos[1];
                    optCacheEntry->cachedPos[2] = cand.pos[2];
                    optCacheEntry->cachedExtMin[0] = cand.extMin[0];
                    optCacheEntry->cachedExtMin[1] = cand.extMin[1];
                    optCacheEntry->cachedExtMin[2] = cand.extMin[2];
                    optCacheEntry->cachedExtMax[0] = cand.extMax[0];
                    optCacheEntry->cachedExtMax[1] = cand.extMax[1];
                    optCacheEntry->cachedExtMax[2] = cand.extMax[2];
                    optCacheEntry->cachedBaseRad = cand.baseRad;
                    optCacheEntry->cachedHasSpatialExtents = cand.hasSpatialExtents;
                    optCacheEntry->cachedMetaValid = true;
                    if (canCaptureRetainedStep2bOctBatch && candIdx >= 0 &&
                        static_cast<std::size_t>(candIdx) < sStep2bCandFate.size())
                    {
                        sStep2bCandFate[static_cast<std::size_t>(candIdx)] = 2u;
                    }
                }
                else
                {
                    optCacheEntry->cachedMetaValid = false;
                    if (canCaptureRetainedStep2bOctBatch && candIdx >= 0 &&
                        static_cast<std::size_t>(candIdx) < sStep2bCandFate.size())
                    {
                        sStep2bCandFate[static_cast<std::size_t>(candIdx)] = 4u;
                    }
                }
            }
            cand.candidateIdx = candIdx;
            sStep2bPlainCandidates.push_back(cand);
        };

        if (usedRetainedStep2bOctBatch)
        {
            for (const std::size_t dynIdx : sRetainedStep2bOctBatch.dynamicCandidateIndices)
            {
                if (dynIdx < sCachedStep2bCandidates.size())
                {
                    CachedStep2bCandidate& entry = sCachedStep2bCandidates[dynIdx];
                    appendStep2bPlainCandidate(
                        resolveStep2bCachedObj(entry),
                        entry.localId,
                        entry.pcode,
                        false,
                        &entry,
                        static_cast<S32>(dynIdx));
                }
            }
        }
        else
        {
            for (std::size_t ci = 0u; ci < sCachedStep2bCandidates.size(); ++ci)
            {
                CachedStep2bCandidate& entry = sCachedStep2bCandidates[ci];
                appendStep2bPlainCandidate(
                    resolveStep2bCachedObj(entry),
                    entry.localId,
                    entry.pcode,
                    false,
                    &entry,
                    static_cast<S32>(ci));
                if (canCaptureRetainedStep2bOctBatch &&
                    sStep2bCandFate[ci] == 0u &&
                    !entry.cachedMetaValid &&
                    entry.hintPtr != nullptr)
                {
                    // Keep non-static/moving/dirty candidates in Stream 2 even if culled this frame.
                    LLViewerObject* maybeDyn = entry.hintListIdx >= 0 && entry.hintListIdx < totalObjs
                        ? gObjectList.getObject(entry.hintListIdx)
                        : nullptr;
                    if (maybeDyn == entry.hintPtr && !maybeDyn->isDead() && !maybeDyn->isHUDAttachment() &&
                        !maybeDyn->isAttachment())
                    {
                        LLDrawable* md = maybeDyn->mDrawable.get();
                        LLSpatialGroup* msg = (md && !md->isDead()) ? md->getSpatialGroup() : nullptr;
                        if (!msg || !sRetainedStampedGroupsThisFrame.contains(msg))
                        {
                            sStep2bCandFate[ci] = 4u;
                        }
                    }
                }
            }
        }
        sRetainedSceneDiag.step2bCachedMetaHitsLastFrame.store(frameStep2bCachedMetaHits, std::memory_order_relaxed);
        for (LLViewerObject* dirtyVol : sStep2aDirtyVisibleVolumes)
        {
            appendStep2bPlainCandidate(dirtyVol, 0u, LL_PCODE_VOLUME, true);
        }
        for (LLViewerObject* attVol : sPendingStep2bAvatarAttachments)
        {
            appendStep2bPlainCandidate(attVol, 0u, attVol ? attVol->getPCode() : 0, true);
        }

        static thread_local std::vector<std::uint8_t> sStep2bSortedMirrorOnly;
        sStep2bSortedMirrorOnly.assign(sortedObjects.size(), 0u);
        const std::size_t numPlainStep2b = sStep2bPlainCandidates.size();
        if (numPlainStep2b >= 64u)
        {
            sStep2bEvalResults.resize(numPlainStep2b);
            const Step2bPlainCandidate* const plainPtr = sStep2bPlainCandidates.data();
            Step2bEvalResult* const resPtr = sStep2bEvalResults.data();
            constexpr std::size_t kStep2bChunkSize = 16u;
            const std::size_t chunkCount = (numPlainStep2b + kStep2bChunkSize - 1u) / kStep2bChunkSize;
            sD3D12MultiCoreWorkerCount = FiredodoD3D12MultiCorePool::instance().workerCount();
            FiredodoD3D12MultiCorePool::instance().parallelFor(
                chunkCount,
                [&](std::size_t chunkIdx) {
                    const std::size_t startIdx = chunkIdx * kStep2bChunkSize;
                    const std::size_t endIdx = std::min<std::size_t>(numPlainStep2b, startIdx + kStep2bChunkSize);
                    for (std::size_t ci = startIdx; ci < endIdx; ++ci)
                    {
                        evaluateStep2bPlainCandidate(plainPtr[ci], resPtr[ci]);
                    }
                });
            for (std::size_t ci = 0u; ci < numPlainStep2b; ++ci)
            {
                if (resPtr[ci].passed != 0u)
                {
                    const auto& c = plainPtr[ci];
                    if (canCaptureRetainedStep2bOctBatch && c.candidateIdx >= 0 &&
                        static_cast<std::size_t>(c.candidateIdx) < sStep2bCandFate.size())
                    {
                        sStep2bCandFate[static_cast<std::size_t>(c.candidateIdx)] = 4u;
                    }
                    sortedObjects.push_back({
                        c.obj,
                        resPtr[ci].distSq,
                        LLVector3(c.pos[0], c.pos[1], c.pos[2]),
                        LLQuaternion(c.rot[0], c.rot[1], c.rot[2], c.rot[3]),
                        c.candidateIdx,
                        static_cast<U32>(sortedObjects.size())});
                    sStep2bSortedMirrorOnly.push_back((resPtr[ci].passed == 2u) ? 1u : 0u);
                }
            }
        }
        else
        {
            for (std::size_t ci = 0u; ci < numPlainStep2b; ++ci)
            {
                Step2bEvalResult res{};
                evaluateStep2bPlainCandidate(sStep2bPlainCandidates[ci], res);
                if (res.passed != 0u)
                {
                    const auto& c = sStep2bPlainCandidates[ci];
                    if (canCaptureRetainedStep2bOctBatch && c.candidateIdx >= 0 &&
                        static_cast<std::size_t>(c.candidateIdx) < sStep2bCandFate.size())
                    {
                        sStep2bCandFate[static_cast<std::size_t>(c.candidateIdx)] = 4u;
                    }
                    sortedObjects.push_back({
                        c.obj,
                        res.distSq,
                        LLVector3(c.pos[0], c.pos[1], c.pos[2]),
                        LLQuaternion(c.rot[0], c.rot[1], c.rot[2], c.rot[3]),
                        c.candidateIdx,
                        static_cast<U32>(sortedObjects.size())});
                    sStep2bSortedMirrorOnly.push_back((res.passed == 2u) ? 1u : 0u);
                }
            }
        }

        if (sortedObjects.size() > 1u)
        {
            std::sort(
                sortedObjects.begin(),
                sortedObjects.end(),
                [](const ObjectDistEntry& a, const ObjectDistEntry& b) noexcept {
                    if (a.distSq != b.distSq) return a.distSq < b.distSq;
                    return a.origOrder < b.origOrder;
                });
        }
        t2bOctCandEnd = step2bOctClockNow();

        if (((frameNum & 127u) == 0u) && sStep2bFastReplayCache.size() > 4096u)
        {
            bool prunedAnyFastReplay = false;
            for (auto itPr = sStep2bFastReplayCache.begin(); itPr != sStep2bFastReplayCache.end();)
            {
                if (frameNum > itPr->second.lastUsedFrame + 600u)
                {
                    sRetainedStep2bOctObjMeta.erase(itPr->first);
                    itPr = sStep2bFastReplayCache.erase(itPr);
                    prunedAnyFastReplay = true;
                }
                else
                {
                    ++itPr;
                }
            }
            if (prunedAnyFastReplay)
            {
                sRetainedStep2bOctBatch.clear();
            }
        }
        // Once the main pass is drawing the world, camera motion needs the same
        // cold geometry budget during region warmup as it does in a settled scene.
        Step2bColdBudget coldBudget{
            (!inInitialWarmupWindow || isCameraMovingForBudget) &&
                !gSnapshot && !gCubeSnapshot && !gHeadlessClient &&
                hasAnyPipelineVisibleGroups && step2aDirectDraws > 0u,
            isCameraMovingForBudget};
        bool any2bOctColdMissDeferred = false;
        U32 coldDeferred = 0u;
        U32 boostCalls = 0u;
        double boostMs = 0.0;
        double largestColdMs = 0.0;
        auto harvestCold = [&](const ObjectDistEntry& entry, bool mirrorOnly, bool allowFadeIn) {
            if (allowFadeIn && smoothLodFadeInEnabled && coldBudget.enabled && coldBudget.moving &&
                !inInitialWarmupWindow && !mirrorOnly &&
                entry.obj != nullptr && !entry.obj->isAttachment() &&
                entry.obj->getPCode() == LL_PCODE_VOLUME &&
                (entry.obj->mDrawable.isNull() || !entry.obj->mDrawable->isActive()) &&
                sStep2bColdFadeInStartFrame.size() < 2048u)
            {
                const U32 fadeLid = static_cast<U32>(entry.obj->getLocalID());
                if (fadeLid != 0u)
                {
                    sStep2bColdFadeInStartFrame.try_emplace(fadeLid, frameNum);
                }
            }
            const auto start = ClubClock::now();
            harvestUnrenderedDrawableFaces(entry.obj, nullptr, entry.distSq);
            const double ms = std::chrono::duration<double, std::milli>(ClubClock::now() - start).count();
            coldBudget.buildMs += ms;
            ++coldBudget.objects;
            if (mirrorOnly) ++coldBudget.mirrorObjects;
            largestColdMs = std::max(largestColdMs, ms);
        };
        auto mirrorOnlyCold = [&](const ObjectDistEntry& entry) {
            return entry.origOrder < sStep2bSortedMirrorOnly.size() &&
                sStep2bSortedMirrorOnly[entry.origOrder] != 0u;
        };
        auto isWarmTexAnimVolCold = [&](LLViewerObject* obj, U64 objKey64, bool hadTexAnimFaceHint) -> bool {
            if (!obj || obj->getPCode() != LL_PCODE_VOLUME) return false;
            LLVOVolume* coldVov = fastAsVolume(obj);
            if (!coldVov || coldVov->isRiggedMesh() || coldVov->isAnimatedObject()) return false;
            bool hasTexAnim = hadTexAnimFaceHint || (coldVov->mTextureAnimp != nullptr);
            if (!hasTexAnim && obj->mDrawable.notNull() && !obj->mDrawable->isDead())
            {
                LLDrawable* cd = obj->mDrawable.get();
                const S32 nf = cd->getNumFaces();
                for (S32 fi = 0; fi < nf; ++fi)
                {
                    if (const LLFace* f = cd->getFace(fi); f && f->isState(LLFace::TEXTURE_ANIM))
                    {
                        hasTexAnim = true;
                        break;
                    }
                }
            }
            if (!hasTexAnim) return false;
            const U64 key = (objKey64 != 0u) ? objKey64 : makeObjKey64(obj);
            if (key == 0u) return false;
            const auto itWarmSlices = lastObjectSliceKeys.find(key);
            return itWarmSlices != lastObjectSliceKeys.end() &&
                itWarmSlices->second.objectId == obj->getID() &&
                !itWarmSlices->second.sliceKeys.empty();
        };
        if (!sortedObjects.empty() && !showDebugAlpha && tracedPbrFace == nullptr && !traceWorldTextureDemand)
        {
            enum class Step2bParAction : std::uint8_t
            {
                Skip = 0u,
                AlreadyRendered = 1u,
                Replayed = 2u,
                NeedsMainThread = 3u
            };
            struct Step2bParDraw
            {
                D3D12NativeMeshDrawItem draw{};
                std::array<float, 3> exactWorldTranslation{0.0f, 0.0f, 0.0f};
                std::uint64_t velKey = 0u;
                std::uint64_t multiLodSliceKey = 0u;
                std::uint64_t sliceCacheKey = 0u;
                std::uint64_t volObjKey64 = 0u;
                U32 vCount = 0u;
                bool firstSubOfSlice = true;
            };
            struct Step2bParTexRef
            {
                LLViewerTexture* tex = nullptr;
                U32 goalDim = 0u;
                U32 slot = 0u;
                U64 key = 0u;
                bool isNormalRole = false;
            };
            struct Step2bDeferredBoost
            {
                LLViewerTexture* tex = nullptr;
                U32 goalDim = 0u;
                bool isNormalRole = false;
                bool wantAlpha = false;
            };
            struct Step2bParVbMark
            {
                const LLVertexBuffer* vb = nullptr;
                U32 vStart = 0u;
                U32 vEnd = 0u;
                std::uint64_t sliceKey = 0u;
            };
            struct Step2bParObjOut
            {
                Step2bParAction action = Step2bParAction::Skip;
                U32 localId = 0u;
                std::uint64_t objKey64 = 0u;
                U32 drawStart = 0u;
                U32 drawCount = 0u;
                U32 texStart = 0u;
                U32 texCount = 0u;
                U32 vbStart = 0u;
                U32 vbCount = 0u;
                bool fromFastReplayCache = false;
                bool hadDeferredBoost = false;
                bool refreshedTexCommitEpoch = false;
                bool refreshedGlobalVboEpoch = false;
                bool hadTexAnimFace = false;
            };
            struct Step2bParChunkBucket
            {
                std::vector<Step2bParObjOut> objs;
                std::vector<Step2bParDraw> draws;
                std::vector<Step2bParTexRef> texRefs;
                std::vector<Step2bParVbMark> vbMarks;
                std::vector<Step2bDeferredBoost> deferredBoosts;
                U32 visibleAlphaMaskMarked = 0u;
                U32 fastReplayHits = 0u;
            };

            static thread_local std::vector<Step2bParChunkBucket> sStep2bParBuckets;
            constexpr std::size_t kStep2bReplayChunk = 16u;
            const std::size_t totalSorted = sortedObjects.size();
            const std::size_t numReplayChunks = (totalSorted + kStep2bReplayChunk - 1u) / kStep2bReplayChunk;
            if (sStep2bParBuckets.size() < numReplayChunks)
            {
                sStep2bParBuckets.resize(numReplayChunks);
            }

            const ObjectDistEntry* const sortedPtr = sortedObjects.data();
            Step2bParChunkBucket* const bucketPtr = sStep2bParBuckets.data();
            const auto& roRenderedObjKeys64 = renderedObjKeys64;
            const float roStep2bParReplayMaxDistSq = std::max({256.0f * 256.0f, step2bFallbackDistSqLimit, step2bMaxZFarDistSq});
            const auto& roStaticRegMats = sStaticRegionRenderMatPtrs;
            const auto& roRenderedDrawables = renderedDrawables;
            const auto& roExactVb = renderedExactVbRanges;
            const auto& roVbCoverHeads = renderedVbCoverHeads;
            const auto& roVbCoverNodes = renderedVbCoverNodes;
            const auto& roHiddenHeads = hiddenVbIntervalHeads;
            const auto& roHiddenNodes = hiddenVbIntervalNodes;
            const auto& roObjSliceKeys = lastObjectSliceKeys;
            const auto& roSliceCache = staticVboSliceCache;
            const auto& roFastReplayCache = sStep2bFastReplayCache;
            const auto& roStep2bObjMeta = sRetainedStep2bOctObjMeta;
            const auto& roFrameVboStamps = frameVboStamps;
            const bool roHasHiddenIntervals = !hiddenVbIntervalNodes.empty();
            const bool roRetainedStep2bOct = retainedStep2bOctEnabled;
            const bool roPlanarMirrorActive = planarMirrorActive;
            const std::uint64_t roArenaGen = sStaticArenaGeneration;
            const auto& roCutoverSt = nativeCutoverState();
            const U64 curStep2bWorldTexCommitEpoch =
                static_cast<U64>(roCutoverSt.worldTexCommitSerialAtomic.load(std::memory_order_acquire));
            const U64 curStep2bWorldTexEvictionEpoch = roCutoverSt.worldGpuBudgetEvictionsTotal;
            const U64 curStep2bLiveGltfEpoch = liveGltfMatMutationEpoch();
            const bool roStep2bHasLateVboInv = step2bVboOrArenaChurnSinceLastFrame;
            sRoWorldTexKeyToSlot.rebuildIfNeeded(roCutoverSt);
            const auto& roTexKeyToSlot = sRoWorldTexKeyToSlot;
            const U32 roPbrGoalDim = nativePbrTextureGoalDim(false);

            auto roIsVbRendered = [&](const LLVertexBuffer* vb, U32 vStart, U32 vEnd) noexcept -> bool {
                if (!vb) return false;
                const U32 effEnd = (vEnd >= vStart) ? vEnd : vStart;
                if (roExactVb.contains(hashExactVbRange(vb, vStart, effEnd)))
                {
                    return true;
                }
                const S32* headPtr = roVbCoverHeads.findPtr(vb);
                if (!headPtr) return false;
                return firedodo_step2a_cache::isVbRangeCoveredByCoalescedNodes(*headPtr, roVbCoverNodes, vStart, effEnd);
            };
            auto roIsVbHidden = [&](const LLVertexBuffer* vb, U32 vStart, U32 vEnd) noexcept -> bool {
                if (!vb) return false;
                const S32* headPtr = roHiddenHeads.findPtr(vb);
                for (S32 idx = headPtr ? *headPtr : -1; idx >= 0; idx = roHiddenNodes[static_cast<std::size_t>(idx)].nextIdx)
                {
                    const auto& iv = roHiddenNodes[static_cast<std::size_t>(idx)];
                    if (vStart <= iv.vEnd && vEnd >= iv.vStart)
                    {
                        return true;
                    }
                }
                return false;
            };
            auto roResolveStep2bTexSlot = [&](
                Step2bParChunkBucket& bk,
                const D3D12CachedWorldTexture& ref,
                U32 cachedSlot,
                U32 fallbackSlot,
                U32 minReadyDim,
                bool isNormalRole,
                bool wantAlpha,
                bool checkFullTrans,
                bool& outFullyTrans) noexcept -> U32 {
                outFullyTrans = false;
                if (ref.key == 0u)
                {
                    return (cachedSlot == fallbackSlot || cachedSlot == 0u || cachedSlot == 2u)
                        ? cachedSlot
                        : fallbackSlot;
                }
                U32 resolvedSlot = 0u;
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
                if (wi < kDirectNativeWorldTexSlotCount &&
                    roCutoverSt.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == ref.key)
                {
                    const std::uint16_t fmt = roCutoverSt.directPresentWorldTexFormat[wi];
                    if (isNormalRole || fmt != static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
                    {
                        resolvedSlot = cachedSlot;
                    }
                }
                if (resolvedSlot == 0u)
                {
                    resolvedSlot = roTexKeyToSlot.findSrvSlot(roCutoverSt, ref.key, isNormalRole);
                }
                if (resolvedSlot == 0u)
                {
                    if (LLViewerTexture* boostTex = ref.handle.get())
                    {
                        bk.deferredBoosts.push_back(Step2bDeferredBoost{
                            boostTex,
                            minReadyDim,
                            isNormalRole,
                            wantAlpha});
                    }
                    return fallbackSlot;
                }
                const U32 resWi = firedodoWorldTexSrvSlotToPoolIdx(resolvedSlot);
                if (resWi < kDirectNativeWorldTexSlotCount)
                {
                    const U32 srcExt = roCutoverSt.directPresentWorldTexSrcExtentAtomic[resWi].load(std::memory_order_relaxed);
                    LLViewerTexture* boostTex = ref.handle.get();
                    const U32 fullExt = boostTex
                        ? static_cast<U32>(std::max<S32>(boostTex->getFullWidth(), boostTex->getFullHeight()))
                        : 0u;
                    const U32 effMinReadyDim = (fullExt > 0u) ? std::min<U32>(minReadyDim, fullExt) : minReadyDim;
                    if (srcExt < effMinReadyDim && boostTex != nullptr)
                    {
                        bk.deferredBoosts.push_back(Step2bDeferredBoost{
                            boostTex,
                            effMinReadyDim,
                            isNormalRole,
                            wantAlpha});
                    }
                    if (checkFullTrans && srcExt >= 128u)
                    {
                        outFullyTrans = roCutoverSt.directPresentWorldTexIsFullyTransparentAtomic[resWi].load(std::memory_order_acquire);
                    }
                }
                return resolvedSlot;
            };
            auto roSliceMatMatches = [&](const StaticVboSlice& slice, const F32* modelMat) noexcept -> bool {
                return (modelMat == nullptr)
                    ? (!slice.hasCachedModelMat)
                    : (slice.hasCachedModelMat &&
                       ((slice.lastValidatedFrame == frameNum && slice.lastModelMatPtr == modelMat) ||
                        std::memcmp(modelMat, slice.cachedModelMat.data(), 12u * sizeof(float)) == 0));
            };
            auto roComputeSliceHalfExtents = [&](const StaticVboSlice& slice, const F32* modelMat) noexcept -> std::array<float, 3> {
                if (slice.hasCachedWorldBox && roSliceMatMatches(slice, modelMat))
                {
                    return slice.cachedWorldHalfExtents;
                }
                const RenderedPbrWorldBox box = computeWorldBoxFromLocalExtents(slice.localMinE, slice.localMaxE, modelMat);
                return {
                    0.5f * std::fabs(box.maxW[0] - box.minW[0]),
                    0.5f * std::fabs(box.maxW[1] - box.minW[1]),
                    0.5f * std::fabs(box.maxW[2] - box.minW[2])};
            };
            auto roComputeSubBatchHalfExtents = [&](
                const StaticVboSlice& slice,
                const D3D12CachedStaticSubBatch& sb,
                const F32* modelMat) noexcept -> std::array<float, 3> {
                if (sb.hasCachedWorldBox && roSliceMatMatches(slice, modelMat))
                {
                    return sb.cachedWorldHalfExtents;
                }
                const RenderedPbrWorldBox box = computeWorldBoxFromLocalExtents(sb.subMinE, sb.subMaxE, modelMat);
                return {
                    0.5f * std::fabs(box.maxW[0] - box.minW[0]),
                    0.5f * std::fabs(box.maxW[1] - box.minW[1]),
                    0.5f * std::fabs(box.maxW[2] - box.minW[2])};
            };

            sD3D12MultiCoreWorkerCount = FiredodoD3D12MultiCorePool::instance().workerCount();
            FiredodoD3D12MultiCorePool::instance().parallelFor(
                numReplayChunks,
                [&](std::size_t chunkIdx) {
                    auto& bk = bucketPtr[chunkIdx];
                    bk.objs.clear();
                    bk.draws.clear();
                    bk.texRefs.clear();
                    bk.vbMarks.clear();
                    bk.deferredBoosts.clear();
                    bk.visibleAlphaMaskMarked = 0u;
                    bk.fastReplayHits = 0u;
                    const std::size_t startIdx = chunkIdx * kStep2bReplayChunk;
                    const std::size_t endIdx = std::min<std::size_t>(totalSorted, startIdx + kStep2bReplayChunk);
                    bk.objs.reserve(endIdx - startIdx);

                    for (std::size_t si = startIdx; si < endIdx; ++si)
                    {
                        Step2bParObjOut outObj{};
                        LLViewerObject* obj = sortedPtr[si].obj;
                        if (!obj || obj->isDead() || obj->isHUDAttachment())
                        {
                            bk.objs.push_back(outObj);
                            continue;
                        }
                        const LLPCode pcode = obj->getPCode();
                        if (pcode != LL_PCODE_VOLUME &&
                            pcode != LL_PCODE_LEGACY_TREE &&
                            pcode != LL_PCODE_LEGACY_GRASS)
                        {
                            bk.objs.push_back(outObj);
                            continue;
                        }
                        const U32 localId = static_cast<U32>(obj->getLocalID());
                        const std::uint64_t objKey64 = makeRegionScopedObjKey64(obj->getRegion(), localId);
                        outObj.localId = localId;
                        outObj.objKey64 = objKey64;
                        if (objKey64 != 0u && roRenderedObjKeys64.contains(objKey64))
                        {
                            bk.objs.push_back(outObj);
                            continue;
                        }
                        if ((obj->mReflectionProbe.notNull() || obj->isReflectionProbe()) &&
                            !isSinglePrimAuthoredMirrorSurface(obj))
                        {
                            bk.objs.push_back(outObj);
                            continue;
                        }
                        LLDrawable* d = obj->mDrawable.get();
                        if (!d || d->isDead() || d->isState(LLDrawable::FORCE_INVISIBLE))
                        {
                            bk.objs.push_back(outObj);
                            continue;
                        }
                        if (!obj->isAttachment() && roRenderedDrawables.contains(d))
                        {
                            outObj.action = Step2bParAction::AlreadyRendered;
                            bk.objs.push_back(outObj);
                            continue;
                        }

                        LLVOVolume* vov = (pcode == LL_PCODE_VOLUME) ? fastAsVolume(obj) : nullptr;
                        const bool isUnriggedAttachment =
                            obj->isAttachment() &&
                            !d->isState(LLDrawable::REBUILD_ALL) &&
                            vov != nullptr &&
                            !vov->isRiggedMesh() &&
                            !vov->isAnimatedObject() &&
                            !vov->isFlexibleFast() &&
                            vov->mTextureAnimp == nullptr;
                        LLSpatialGroup* parSg = d->getSpatialGroup();
                        const bool parSgCleanAndBuilt =
                            parSg != nullptr &&
                            !parSg->isDead() &&
                            !parSg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) &&
                            !parSg->mDrawMap.empty();
                        const U32 parPendingRebuildFlags = parSgCleanAndBuilt
                            ? static_cast<U32>(LLDrawable::ANIMATED_CHILD)
                            : static_cast<U32>(LLDrawable::ANIMATED_CHILD | LLDrawable::REBUILD_ALL);
                        const bool eligibleStaticVol =
                            (pcode == LL_PCODE_VOLUME) &&
                            ((!obj->isAttachment() &&
                              !d->isActive() &&
                              !d->isState(parPendingRebuildFlags) &&
                              vov != nullptr &&
                              !vov->isRiggedMesh() &&
                              !vov->isAnimatedObject() &&
                              vov->mTextureAnimp == nullptr) ||
                             isUnriggedAttachment);
                        if (!eligibleStaticVol)
                        {
                            outObj.action = Step2bParAction::NeedsMainThread;
                            bk.objs.push_back(outObj);
                            continue;
                        }

                        if (!isUnriggedAttachment && objKey64 != 0u && sortedPtr[si].distSq <= roStep2bParReplayMaxDistSq)
                        {
                            auto itFast = roFastReplayCache.find(objKey64);
                            if (itFast != roFastReplayCache.end())
                            {
                                const Step2bFastReplayCacheEntry& fe = itFast->second;
                                LLViewerRegion* fReg = d->getRegion() ? d->getRegion() : obj->getRegion();
                                const LLMatrix4* fModelMat = fReg ? &(fReg->mRenderMatrix) : nullptr;
                                const F32* fMmPtr = fModelMat ? &fModelMat->mMatrix[0][0] : nullptr;
                                LLSpatialGroup* curSg = d->getSpatialGroup();
                                const LLVolume* fastVol = (vov != nullptr) ? vov->getVolume() : nullptr;
                                const bool fastMeshOk =
                                    (vov == nullptr || !vov->isMesh() ||
                                     (fastVol != nullptr &&
                                      fastVol->isMeshAssetLoaded() &&
                                      fastVol->getDetail() == fe.volumeDetail &&
                                      vov->getLOD() == fe.volumeLod &&
                                      !vov->hasStaleMeshFaceGeometry()));
                                if (fastMeshOk &&
                                    fe.objectId == obj->getID() &&
                                    fe.drawable == d &&
                                    fe.drawableState == d->getState() &&
                                    fe.numFaces == d->getNumFaces() &&
                                    curSg != nullptr &&
                                    fe.sg == curSg &&
                                    !curSg->isDead() &&
                                    (fe.vbMarks.empty()
                                         ? (roPlanarMirrorActive && !curSg->isVisible() && curSg->mDrawMap.empty() &&
                                            !curSg->hasState(LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO))
                                         : (!curSg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) && !curSg->mDrawMap.empty())) &&
                                    fe.arenaGeneration == roArenaGen &&
                                    fe.modelMatPtr == fModelMat &&
                                    (fMmPtr == nullptr || std::memcmp(fMmPtr, fe.modelMat12.data(), 12u * sizeof(float)) == 0) &&
                                    !fe.draws.empty())
                                {
                                    const auto itMeta = roRetainedStep2bOct ? roStep2bObjMeta.find(objKey64) : roStep2bObjMeta.end();
                                    const bool hasMetaFast =
                                        roRetainedStep2bOct &&
                                        (itMeta != roStep2bObjMeta.end()) &&
                                        (vov != nullptr && !vov->isFlexibleFast()) &&
                                        (d->getOwnerFaceBindingStamp() == itMeta->second.faceBindingStamp);
                                    bool needGltfAudit = true;
                                    bool needVboSerialAudit = true;
                                    bool needTexSlotVerify = true;
                                    bool posOk = true;
                                    if (hasMetaFast)
                                    {
                                        const RetainedStep2bOctObjMeta& meta = itMeta->second;
                                        const LLVector3 livePos = obj->getPositionAgent();
                                        posOk =
                                            std::fabs(livePos.mV[0] - meta.posAgent[0]) <= 1.0e-4f &&
                                            std::fabs(livePos.mV[1] - meta.posAgent[1]) <= 1.0e-4f &&
                                            std::fabs(livePos.mV[2] - meta.posAgent[2]) <= 1.0e-4f;
                                        needTexSlotVerify =
                                            (meta.verifiedTexCommitEpoch != curStep2bWorldTexCommitEpoch) ||
                                            (meta.worldTexEvictionEpoch != curStep2bWorldTexEvictionEpoch);
                                        needGltfAudit =
                                            meta.hasAnyGltfMat ||
                                            (meta.gltfMatMutationEpoch != curStep2bLiveGltfEpoch);
                                        needVboSerialAudit =
                                            roStep2bHasLateVboInv ||
                                            (meta.verifiedGlobalVboEpoch != curStep2bGlobalVboEpochTop) ||
                                            (((frameNum + localId) & 63u) == 0u);
                                    }
                                    bool gltfStampMatches = posOk;
                                    if (gltfStampMatches && needGltfAudit)
                                    {
                                        const std::uint64_t liveGltfStamp = computeDrawableGltfMatContentStamp(d, obj);
                                        gltfStampMatches = (fe.gltfMatContentStamp == liveGltfStamp);
                                        if (!gltfStampMatches)
                                        {
                                            bumpLiveGltfMatMutationEpoch();
                                        }
                                    }
                                    bool texSlotsStillValid = gltfStampMatches && !needTexSlotVerify;
                                    bool verifiedNewTexEpoch = false;
                                    if (!texSlotsStillValid && gltfStampMatches)
                                    {
                                        const bool commitChanged = hasMetaFast
                                            ? (itMeta->second.verifiedTexCommitEpoch != curStep2bWorldTexCommitEpoch)
                                            : (fe.worldTexCommitEpoch != curStep2bWorldTexCommitEpoch);
                                        texSlotsStillValid = true;
                                        for (const auto& tr : fe.texRefs)
                                        {
                                            if (tr.key == 0u) continue;
                                            if (!firedodoIsWorldTexSrvSlot(tr.slot))
                                            {
                                                if (commitChanged || (((frameNum + localId) & 7u) == 0u))
                                                {
                                                    texSlotsStillValid = false;
                                                    break;
                                                }
                                                continue;
                                            }
                                            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(tr.slot);
                                            if (wi >= kDirectNativeWorldTexSlotCount ||
                                                roCutoverSt.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != tr.key ||
                                                (!tr.isNormalRole &&
                                                 roCutoverSt.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)))
                                            {
                                                texSlotsStillValid = false;
                                                break;
                                            }
                                        }
                                        verifiedNewTexEpoch = texSlotsStillValid;
                                    }
                                    bool anyVbConflict = !texSlotsStillValid;
                                    for (const auto& vm : fe.vbMarks)
                                    {
                                        if (anyVbConflict) break;
                                        if (const FrameVboStampPair* cachedStamp = roFrameVboStamps.findPtr(vm.vb))
                                        {
                                            if (cachedStamp->serial != vm.vboSerial || cachedStamp->epoch != vm.vboEpoch)
                                            {
                                                anyVbConflict = true;
                                                break;
                                            }
                                        }
                                        else if (needVboSerialAudit)
                                        {
                                            uint64_t liveSerial = 0u;
                                            uint32_t liveEpoch = 0u;
                                            firedodoQueryVertexBufferSerialAndEpoch(vm.vb, liveSerial, liveEpoch);
                                            if (liveSerial != vm.vboSerial || liveEpoch != vm.vboEpoch)
                                            {
                                                anyVbConflict = true;
                                                break;
                                            }
                                        }
                                        if (roIsVbRendered(vm.vb, vm.vStart, vm.vEnd) ||
                                            (roHasHiddenIntervals && roIsVbHidden(vm.vb, vm.vStart, vm.vEnd)))
                                        {
                                            anyVbConflict = true;
                                            break;
                                        }
                                    }
                                    // Face coverage marks intentionally have sliceKey == 0. Track
                                    // allocation ownership independently of those visibility marks.
                                    bool allSlicesLive = !anyVbConflict && !fe.slices.empty();
                                    for (const auto& allocation : fe.slices)
                                    {
                                        if (!allSlicesLive) break;
                                        const auto liveSlice = roSliceCache.find(allocation.sliceKey);
                                        if (liveSlice == roSliceCache.end() ||
                                            liveSlice->second.arenaGeneration != roArenaGen ||
                                            liveSlice->second.arenaBaseVert != allocation.arenaBaseVert ||
                                            liveSlice->second.arenaFirstIdx != allocation.arenaFirstIdx)
                                        {
                                            allSlicesLive = false;
                                            break;
                                        }
                                    }
                                    if (!anyVbConflict && allSlicesLive)
                                    {
                                        const U32 fDrawStart = static_cast<U32>(bk.draws.size());
                                        const U32 fTexStart = static_cast<U32>(bk.texRefs.size());
                                        const U32 fVbStart = static_cast<U32>(bk.vbMarks.size());
                                        for (const auto& vm : fe.vbMarks)
                                        {
                                            bk.vbMarks.push_back(Step2bParVbMark{vm.vb, vm.vStart, vm.vEnd, vm.sliceKey});
                                        }
                                        for (const auto& tr : fe.texRefs)
                                        {
                                            bk.texRefs.push_back(Step2bParTexRef{tr.tex, tr.goalDim, tr.slot, tr.key, tr.isNormalRole});
                                        }
                                        for (const auto& cd : fe.draws)
                                        {
                                            D3D12NativeMeshDrawItem draw = cd.drawTemplate;
                                            draw.worldMatrixCamRel[3] = cd.worldTranslation[0] - camOriginArr[0];
                                            draw.worldMatrixCamRel[7] = cd.worldTranslation[1] - camOriginArr[1];
                                            draw.worldMatrixCamRel[11] = cd.worldTranslation[2] - camOriginArr[2];
                                            bk.draws.push_back(Step2bParDraw{
                                                draw,
                                                {cd.worldTranslation[0], cd.worldTranslation[1], cd.worldTranslation[2]},
                                                cd.velKey,
                                                cd.multiLodSliceKey,
                                                cd.sliceCacheKey,
                                                cd.volObjKey64,
                                                cd.vCount,
                                                cd.firstSubOfSlice});
                                        }
                                        outObj.action = Step2bParAction::Replayed;
                                        outObj.drawStart = fDrawStart;
                                        outObj.drawCount = static_cast<U32>(bk.draws.size()) - fDrawStart;
                                        outObj.texStart = fTexStart;
                                        outObj.texCount = static_cast<U32>(bk.texRefs.size()) - fTexStart;
                                        outObj.vbStart = fVbStart;
                                        outObj.vbCount = static_cast<U32>(bk.vbMarks.size()) - fVbStart;
                                        outObj.fromFastReplayCache = true;
                                        outObj.refreshedTexCommitEpoch = verifiedNewTexEpoch;
                                        outObj.refreshedGlobalVboEpoch = needVboSerialAudit;
                                        ++bk.fastReplayHits;
                                        bk.objs.push_back(outObj);
                                        continue;
                                    }
                                }
                            }
                        }

                        const S32 numFaces = d->getNumFaces();
                        bool anyRenderableFace = false;
                        bool allFacesRendered = true;
                        bool anyTexAnimFace = false;
                        bool anyFacePartiallyRenderedOrHidden = false;
                        bool step2bHasFoliageOrMask = (pcode == LL_PCODE_LEGACY_TREE || pcode == LL_PCODE_LEGACY_GRASS);
                        std::uint64_t stampH = 14695981039346656037ULL;
                        auto mixStamp = [&](std::uint64_t v) noexcept {
                            stampH ^= v;
                            stampH *= 1099511628211ULL;
                        };
                        for (S32 fi = 0; fi < numFaces; ++fi)
                        {
                            LLFace* f = d->getFace(fi);
                            if (!f || !f->hasGeometry()) continue;
                            const U32 fPool = f->getPoolType();
                            if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                                fPool == LLDrawPool::POOL_WATER ||
                                fPool == LLDrawPool::POOL_WL_SKY)
                            {
                                continue;
                            }
                            if (fPool == LLDrawPool::POOL_TREE || fPool == LLDrawPool::POOL_GRASS || fPool == LLDrawPool::POOL_ALPHA_MASK)
                            {
                                step2bHasFoliageOrMask = true;
                            }
                            else if (const LLTextureEntry* fTe = f->getTextureEntry())
                            {
                                const LLGLTFMaterial* fgm = sanitizeLiveGltfMat(
                                    fTe->getGLTFRenderMaterial() ? fTe->getGLTFRenderMaterial() : fTe->getGLTFMaterial());
                                if (fgm && fgm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
                                {
                                    step2bHasFoliageOrMask = true;
                                }
                            }
                            LLVertexBuffer* fVb = f->getVertexBuffer();
                            uint64_t vbSerial = 0u;
                            uint32_t vbEpoch = 0u;
                            if (fVb)
                            {
                                if (const FrameVboStampPair* cachedStamp = roFrameVboStamps.findPtr(fVb))
                                {
                                    vbSerial = cachedStamp->serial;
                                    vbEpoch = cachedStamp->epoch;
                                }
                                else
                                {
                                    firedodoQueryVertexBufferSerialAndEpoch(fVb, vbSerial, vbEpoch);
                                }
                            }
                            mixStamp(static_cast<std::uint64_t>(static_cast<U32>(fi)));
                            mixStamp(vbSerial);
                            mixStamp(static_cast<std::uint64_t>(vbEpoch));
                            mixStamp((static_cast<std::uint64_t>(f->getGeomStart()) << 32u) | static_cast<std::uint64_t>(f->getGeomCount()));
                            mixStamp((static_cast<std::uint64_t>(static_cast<U32>(std::max<S32>(0, f->getIndicesStart()))) << 32u) |
                                     static_cast<std::uint64_t>(f->getIndicesCount()));
                            const LLTextureEntry* fTe = f->getTextureEntry();
                            const LLGLTFMaterial* fGltf = fTe
                                ? (fTe->getGLTFRenderMaterial() ? fTe->getGLTFRenderMaterial() : fTe->getGLTFMaterial())
                                : nullptr;
                            mixStamp(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(f->getTexture())));
                            mixStamp(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(fGltf)));
                            mixStamp(computeLiveGltfMatContentHash(fGltf));

                            const U32 fVCount = f->getGeomCount();
                            if (!fVb || fVCount < 3u)
                            {
                                allFacesRendered = false;
                                continue;
                            }
                            anyRenderableFace = true;
                            const U32 fVStart = f->getGeomStart();
                            const U32 fVEnd = fVStart + fVCount - 1u;
                            if (f->isState(LLFace::TEXTURE_ANIM))
                            {
                                anyTexAnimFace = true;
                                allFacesRendered = false;
                            }
                            else
                            {
                                const bool faceRendered = roIsVbRendered(fVb, fVStart, fVEnd);
                                const bool faceHidden = roHasHiddenIntervals && roIsVbHidden(fVb, fVStart, fVEnd);
                                if (!faceRendered || faceHidden)
                                {
                                    allFacesRendered = false;
                                }
                                if (faceRendered || faceHidden)
                                {
                                    anyFacePartiallyRenderedOrHidden = true;
                                }
                            }
                        }

                        const auto itObjSlices = roObjSliceKeys.find(objKey64);
                        const bool hasMatchingCachedRec =
                            (itObjSlices != roObjSliceKeys.end()) &&
                            (itObjSlices->second.objectId == obj->getID()) &&
                            !itObjSlices->second.sliceKeys.empty();

                        if (anyRenderableFace && allFacesRendered)
                        {
                            outObj.action = Step2bParAction::AlreadyRendered;
                            bk.objs.push_back(outObj);
                            continue;
                        }

                        const S32 parActualVolLod = (vov->getVolume() != nullptr)
                            ? std::clamp(LLVolumeLODGroup::getVolumeDetailFromScale(vov->getVolume()->getDetail()), 0, 3)
                            : 0;
                        const bool isMeshLodLoaded =
                            vov->getVolume() != nullptr &&
                            (!vov->isMesh() ||
                             (vov->getVolume()->isMeshAssetLoaded() &&
                              parActualVolLod == std::clamp(vov->getLOD(), 0, 3) &&
                              !vov->hasStaleMeshFaceGeometry()));
                        const bool canParallelReplay =
                            !anyTexAnimFace &&
                            !anyFacePartiallyRenderedOrHidden &&
                            sortedPtr[si].distSq <= roStep2bParReplayMaxDistSq &&
                            hasMatchingCachedRec &&
                            isMeshLodLoaded &&
                            ((!anyRenderableFace) || (itObjSlices->second.vboStampHash == stampH));
                        if (!anyRenderableFace && !hasMatchingCachedRec)
                        {
                            // Every face lacks a live VBO and no cached static arena slice exists; harvestUnrenderedDrawableFaces would emit 0 draws.
                            outObj.action = Step2bParAction::Skip;
                            bk.objs.push_back(outObj);
                            continue;
                        }
                        if (!canParallelReplay)
                        {
                            outObj.action = Step2bParAction::NeedsMainThread;
                            outObj.hadTexAnimFace = anyTexAnimFace;
                            bk.objs.push_back(outObj);
                            continue;
                        }

                        LLViewerRegion* drawReg = d->getRegion() ? d->getRegion() : obj->getRegion();
                        const LLMatrix4* curModelMat = d->isState(LLDrawable::ANIMATED_CHILD)
                            ? &d->getWorldMatrix()
                            : ((d->isActive() || isUnriggedAttachment)
                                   ? &d->getRenderMatrix()
                                   : (drawReg ? &(drawReg->mRenderMatrix) : nullptr));
                        const F32* curMmPtr = curModelMat ? &curModelMat->mMatrix[0][0] : nullptr;
                        const bool step2bDynamicCaster = isUnriggedAttachment || isDrawableMovingShadowState(d);
                        const U32 screenGoal = computeScreenCoverageGoalDim(
                            sortedPtr[si].distSq,
                            std::max(0.25f, d->getRadius()),
                            kDirectNativeWorldTexDim,
                            step2bHasFoliageOrMask,
                            false);

                        const U32 savedDrawStart = static_cast<U32>(bk.draws.size());
                        const U32 savedTexStart = static_cast<U32>(bk.texRefs.size());
                        const U32 savedVbStart = static_cast<U32>(bk.vbMarks.size());
                        const U32 savedBoostStart = static_cast<U32>(bk.deferredBoosts.size());
                        if (anyRenderableFace)
                        {
                            for (S32 fi = 0; fi < numFaces; ++fi)
                            {
                                LLFace* f = d->getFace(fi);
                                if (!f || !f->hasGeometry()) continue;
                                const U32 fPool = f->getPoolType();
                                if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                                    fPool == LLDrawPool::POOL_WATER ||
                                    fPool == LLDrawPool::POOL_WL_SKY)
                                {
                                    continue;
                                }
                                LLVertexBuffer* fVb = f->getVertexBuffer();
                                const U32 fVCount = f->getGeomCount();
                                if (fVb && fVCount >= 3u)
                                {
                                    const U32 fVStart = f->getGeomStart();
                                    bk.vbMarks.push_back(Step2bParVbMark{fVb, fVStart, fVStart + fVCount - 1u, 0u});
                                }
                            }
                        }
                        bool allSlicesValid = true;
                        bool anySliceAccounted = false;
                        bool skippedUnreadyAlphaSlice = false;

                        for (std::uint64_t sliceKey : itObjSlices->second.sliceKeys)
                        {
                            auto itSl = roSliceCache.find(sliceKey);
                            if (itSl == roSliceCache.end())
                            {
                                allSlicesValid = false;
                                break;
                            }
                            const StaticVboSlice& sl = itSl->second;
                            if (sl.arenaGeneration != roArenaGen ||
                                sl.vCount < 3u ||
                                sl.emittedIndexCount < 3u ||
                                (sl.cachedMaterialFlags & 1024u) != 0u)
                            {
                                allSlicesValid = false;
                                break;
                            }
                            if (!isUnriggedAttachment && sl.hasCachedModelMat && curMmPtr != nullptr)
                            {
                                if (std::fabs(curMmPtr[12] - sl.cachedModelMat[12]) > 32.0f ||
                                    std::fabs(curMmPtr[13] - sl.cachedModelMat[13]) > 32.0f)
                                {
                                    allSlicesValid = false;
                                    break;
                                }
                            }

                            const U32 wantGoal = sl.isPbrSurface
                                ? std::min<U32>(roPbrGoalDim, screenGoal)
                                : screenGoal;
                            bool dummyTrans = false;
                            const U32 resNormSlot = roResolveStep2bTexSlot(
                                bk, sl.cachedNormalTex, sl.cachedNormalTexSlot, 0u, wantGoal, true, false, false, dummyTrans);
                            const U32 resOrmSlot = roResolveStep2bTexSlot(
                                bk, sl.cachedOrmTex, sl.cachedOrmTexSlot, 0u, wantGoal, false, false, false, dummyTrans);
                            const U32 resEmSlot = roResolveStep2bTexSlot(
                                bk, sl.cachedEmissiveTex, sl.cachedEmissiveTexSlot, 0u, wantGoal, false, false, false, dummyTrans);

                            const F32* mm = sl.hasCachedModelMat
                                ? (curMmPtr ? curMmPtr : sl.cachedModelMat.data())
                                : curMmPtr;
                            const auto& refOrigin = sl.refOrigin;
                            const U64 sliceWorldTransformHash =
                                computeStaticWorldTransformHashFromSliceMm(mm, sl.usesModelOrigin, refOrigin);
                            std::array<float, 16> sliceWorldMatCamRel;
                            std::array<float, 3> sliceExactWorldTrans;
                            if (mm)
                            {
                                if (sl.usesModelOrigin)
                                {
                                    sliceExactWorldTrans = {mm[12], mm[13], mm[14]};
                                }
                                else
                                {
                                    sliceExactWorldTrans = {
                                        mm[0] * refOrigin[0] + mm[4] * refOrigin[1] + mm[8] * refOrigin[2] + mm[12],
                                        mm[1] * refOrigin[0] + mm[5] * refOrigin[1] + mm[9] * refOrigin[2] + mm[13],
                                        mm[2] * refOrigin[0] + mm[6] * refOrigin[1] + mm[10] * refOrigin[2] + mm[14]};
                                }
                                sliceWorldMatCamRel = {
                                    mm[0], mm[4], mm[8], sl.usesModelOrigin ? mm[12] - camOriginArr[0]
                                        : mm[0] * refOrigin[0] + mm[4] * refOrigin[1] + mm[8] * refOrigin[2] + (mm[12] - camOriginArr[0]),
                                    mm[1], mm[5], mm[9], sl.usesModelOrigin ? mm[13] - camOriginArr[1]
                                        : mm[1] * refOrigin[0] + mm[5] * refOrigin[1] + mm[9] * refOrigin[2] + (mm[13] - camOriginArr[1]),
                                    mm[2], mm[6], mm[10], sl.usesModelOrigin ? mm[14] - camOriginArr[2]
                                        : mm[2] * refOrigin[0] + mm[6] * refOrigin[1] + mm[10] * refOrigin[2] + (mm[14] - camOriginArr[2]),
                                    0.0f,  0.0f,  0.0f,   1.0f};
                            }
                            else
                            {
                                sliceExactWorldTrans = refOrigin;
                                sliceWorldMatCamRel = {
                                    1.0f, 0.0f, 0.0f, refOrigin[0] - camOriginArr[0],
                                    0.0f, 1.0f, 0.0f, refOrigin[1] - camOriginArr[1],
                                    0.0f, 0.0f, 1.0f, refOrigin[2] - camOriginArr[2],
                                    0.0f, 0.0f, 0.0f, 1.0f};
                            }

                            U32 replayMatFlags = (sl.cachedMaterialFlags & ~kPbrSingleSidedBlend) & ~(1u | 2u | 4u | 8u);
                            if (resNormSlot != 0u) replayMatFlags |= 1u;
                            if (sl.isPbrSurface)
                            {
                                if (resOrmSlot != 0u) replayMatFlags |= 2u;
                                if (resEmSlot != 0u) replayMatFlags |= 4u;
                            }
                            else
                            {
                                if (resOrmSlot != 0u) replayMatFlags |= 8u;
                            }
                            bool isStaticRegMat = !isUnriggedAttachment && (curMmPtr == nullptr);
                            if (!isUnriggedAttachment && curMmPtr != nullptr)
                            {
                                for (const F32* regMatPtr : roStaticRegMats)
                                {
                                    if (regMatPtr == curMmPtr)
                                    {
                                        isStaticRegMat = true;
                                        break;
                                    }
                                }
                            }
                            const std::uint64_t replayBaseId = isStaticRegMat
                                ? 0u
                                : computeStaticVboSliceKey(
                                      nullptr,
                                      sl.vboSerial != 0u
                                          ? sl.vboSerial
                                          : static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(sl.mappedVertsPtr)),
                                      0u,
                                      sl.vStart,
                                      sl.vCount,
                                      sl.iOffset,
                                      sl.iCount,
                                      0u);

                            if (sl.cachedNormalTex.key != 0u && resNormSlot != 0u)
                            {
                                bk.texRefs.push_back(Step2bParTexRef{sl.cachedNormalTex.handle.get(), wantGoal, resNormSlot, sl.cachedNormalTex.key, true});
                            }
                            if (sl.cachedOrmTex.key != 0u && resOrmSlot != 0u)
                            {
                                bk.texRefs.push_back(Step2bParTexRef{sl.cachedOrmTex.handle.get(), wantGoal, resOrmSlot, sl.cachedOrmTex.key, false});
                            }
                            if (sl.cachedEmissiveTex.key != 0u && resEmSlot != 0u)
                            {
                                bk.texRefs.push_back(Step2bParTexRef{sl.cachedEmissiveTex.handle.get(), wantGoal, resEmSlot, sl.cachedEmissiveTex.key, false});
                            }

                            if (!sl.subBatches.empty())
                            {
                                bool firstSub = true;
                                for (const auto& sb : sl.subBatches)
                                {
                                    if (sb.indexCount < 3u ||
                                        static_cast<std::size_t>(sb.firstIndexInSlice) + static_cast<std::size_t>(sb.indexCount) > sl.emittedIndexCount)
                                    {
                                        continue;
                                    }
                                    const D3D12CachedWorldTexture& sbTexRef =
                                        (sb.cachedTex.key != 0u) ? sb.cachedTex : sl.cachedPrimaryTex;
                                    const U32 sbInitSlot =
                                        (sb.cachedTexSlot != 2u || sb.cachedTex.key != 0u) ? sb.cachedTexSlot : sl.cachedTexSlot;
                                    const bool sbWantAlpha = !sl.isPbrSurface &&
                                        (sl.basePipelineKind != 0u || sl.canPromoteBlinnAlpha || sl.canAutoPromoteMask);
                                    bool sbFullTrans = false;
                                    const U32 sbSlot = roResolveStep2bTexSlot(
                                        bk,
                                        sbTexRef,
                                        sbInitSlot,
                                        2u,
                                        wantGoal,
                                        false,
                                        sbWantAlpha,
                                        sbWantAlpha,
                                        sbFullTrans);
                                    U32 sbEffKind = sl.basePipelineKind;
                                    float sbEffCutoff = sl.baseAlphaCutoff;
                                    if (sbEffKind == 0u && (sl.canAutoPromoteMask || sl.canPromoteBlinnAlpha))
                                    {
                                        const bool isMasked = texSlotIsMaskedByKey(sbSlot, sbTexRef.key);
                                        if (isMasked)
                                        {
                                            if (sl.canAutoPromoteMask)
                                            {
                                                sbEffKind = 1u;
                                                sbEffCutoff = sl.autoMaskCutoff;
                                            }
                                        }
                                        else if (sl.canPromoteBlinnAlpha &&
                                                 texSlotHasAlphaChannelByKey(sbSlot, sbTexRef.key, sbTexRef.handle.get()))
                                        {
                                            sbEffKind = 2u;
                                            sbEffCutoff = 0.01f;
                                        }
                                    }
                                    else if (sl.canDemoteOpaqueBc1Alpha &&
                                             alphaDrawIsSolidByKey(sbEffKind, sbEffCutoff, sbSlot, sbTexRef.key, sbTexRef.handle.get()))
                                    {
                                        sbEffKind = 0u;
                                        sbEffCutoff = 0.0f;
                                    }
                                    if (sbTexRef.key != 0u && sbSlot != 0u)
                                    {
                                        bk.texRefs.push_back(Step2bParTexRef{sbTexRef.handle.get(), wantGoal, sbSlot, sbTexRef.key, false});
                                    }
                                    if (!sl.isPbrSurface &&
                                        sbEffKind != 0u &&
                                        (isBuiltInInvisibleTexture(sbTexRef.handle.get()) ||
                                         sb.cachedIsFullyTransparent ||
                                         sbFullTrans ||
                                         texSlotIsFullyTransparentByKey(sbSlot, sbTexRef.key)))
                                    {
                                        anySliceAccounted = true;
                                        continue;
                                    }
                                    if (sbEffKind == 1u || sbEffKind == 2u || sl.canAutoPromoteMask || sl.canPromoteBlinnAlpha)
                                    {
                                        markDualKeyVisibleAlphaOrMask(sbTexRef.handle.get(), sbTexRef.key, frameNum);
                                        ++bk.visibleAlphaMaskMarked;
                                        if ((sbSlot == 2u || sbSlot == 0u) && sbTexRef.handle.get() != nullptr)
                                        {
                                            bk.deferredBoosts.push_back(Step2bDeferredBoost{
                                                sbTexRef.handle.get(),
                                                std::max<U32>(wantGoal, 256u),
                                                false,
                                                true});
                                        }
                                    }
                                    if ((sbEffKind == 1u || sbEffKind == 2u) &&
                                        (sbSlot == 2u || sbSlot == 0u) &&
                                        sbTexRef.key != 0u)
                                    {
                                        skippedUnreadyAlphaSlice = true;
                                        anySliceAccounted = true;
                                        continue;
                                    }
                                    D3D12NativeMeshDrawItem draw{};
                                    draw.drawId = localId;
                                    draw.firstIndex = sl.arenaFirstIdx + sb.firstIndexInSlice;
                                    draw.indexCount = sb.indexCount;
                                    draw.baseVertex = sl.arenaBaseVert;
                                    draw.opaqueDoubleSidedOrMirrored =
                                        firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                                            sl.doubleSidedMaterialOrTree,
                                            firedodo_d3d12_shadow_opt::hasPositiveModelMatrixDet(sliceWorldMatCamRel.data()),
                                            false);
                                    draw.dxrSliceSourceVbo = sl.vboSerial;
                                    draw.dxrSliceRevision = sl.dxrRangeRevision;
                                    draw.dxrSliceVertexCount = sl.vCount;
                                    draw.textureSlot = sbSlot;
                                    draw.normalTextureSlot = resNormSlot;
                                    draw.ormTextureSlot = resOrmSlot;
                                    draw.emissiveTextureSlot = resEmSlot;
                                    draw.materialFlags = replayMatFlags;
                                    draw.pipelineKind = sbEffKind;
                                    draw.isWater = (sbEffKind == 3u);
                                    draw.useStaticArena = true;
                                    draw.isDynamicShadowCaster =
                                        step2bDynamicCaster || ((replayMatFlags & kPbrAuthoredTextureAnimation) != 0u);
                                    draw.isAttachment = isUnriggedAttachment;
                                    draw.staticWorldTransformHash = sliceWorldTransformHash;
                                    draw.hasLocalCenter = true;
                                    draw.localCenter = sb.localCenterOffset;
                                    draw.worldHalfExtents = roComputeSubBatchHalfExtents(sl, sb, mm);
                                    draw.worldMatrixCamRel = sliceWorldMatCamRel;
                                    draw.baseColor = sl.cachedBaseColor;
                                    draw.materialParams = sl.cachedMaterialParams;
                                    draw.pbrEmissiveRgb = sl.cachedPbrEmissiveRgb;
                                    draw.texCoordScaleBias = {
                                        sl.cachedNormScaleU,
                                        sl.cachedNormScaleV,
                                        (sbEffKind == 2u) ? 0.01f : sbEffCutoff,
                                        (sbEffKind == 2u) ? 1.0f : 0.0f};
                                    sanitizeAndPadSceneDrawCullBounds(draw, false);
                                    bk.draws.push_back(Step2bParDraw{
                                        draw,
                                        sliceExactWorldTrans,
                                        replayBaseId != 0u ? makeDrawVelocityKey(replayBaseId, 0u, sb.textureListIndex + 1u) : 0u,
                                        0u,
                                        sliceKey,
                                        (!isUnriggedAttachment && !step2bDynamicCaster) ? objKey64 : 0u,
                                        sl.vCount,
                                        firstSub});
                                    firstSub = false;
                                    anySliceAccounted = true;
                                }
                                if (!allSlicesValid) break;
                            }
                            else
                            {
                                const U32 primFallback = (sl.isPbrSurface && sl.cachedPrimaryTex.key == 0u) ? 0u : 2u;
                                const bool primWantAlpha = !sl.isPbrSurface &&
                                    (sl.basePipelineKind != 0u || sl.canPromoteBlinnAlpha || sl.canAutoPromoteMask);
                                bool primFullTrans = false;
                                const U32 primSlot = roResolveStep2bTexSlot(
                                    bk,
                                    sl.cachedPrimaryTex,
                                    sl.cachedTexSlot,
                                    primFallback,
                                    wantGoal,
                                    false,
                                    primWantAlpha,
                                    primWantAlpha,
                                    primFullTrans);
                                U32 effKind = sl.basePipelineKind;
                                float effCutoff = sl.baseAlphaCutoff;
                                if (effKind == 0u && (sl.canAutoPromoteMask || sl.canPromoteBlinnAlpha))
                                {
                                    const bool isMasked = texSlotIsMaskedByKey(primSlot, sl.cachedPrimaryTex.key);
                                    if (isMasked)
                                    {
                                        if (sl.canAutoPromoteMask)
                                        {
                                            effKind = 1u;
                                            effCutoff = sl.autoMaskCutoff;
                                        }
                                    }
                                    else if (sl.canPromoteBlinnAlpha &&
                                             texSlotHasAlphaChannelByKey(primSlot, sl.cachedPrimaryTex.key, sl.cachedPrimaryTex.handle.get()))
                                    {
                                        effKind = 2u;
                                        effCutoff = 0.01f;
                                    }
                                }
                                else if (sl.canDemoteOpaqueBc1Alpha &&
                                         alphaDrawIsSolidByKey(effKind, effCutoff, primSlot, sl.cachedPrimaryTex.key, sl.cachedPrimaryTex.handle.get()))
                                {
                                    effKind = 0u;
                                    effCutoff = 0.0f;
                                }
                                if (sl.cachedPrimaryTex.key != 0u && primSlot != 0u)
                                {
                                    bk.texRefs.push_back(Step2bParTexRef{sl.cachedPrimaryTex.handle.get(), wantGoal, primSlot, sl.cachedPrimaryTex.key, false});
                                }
                                if (effKind == 1u || effKind == 2u || sl.canAutoPromoteMask || sl.canPromoteBlinnAlpha)
                                {
                                    markDualKeyVisibleAlphaOrMask(sl.cachedPrimaryTex.handle.get(), sl.cachedPrimaryTex.key, frameNum);
                                    ++bk.visibleAlphaMaskMarked;
                                    if ((primSlot == 2u || primSlot == 0u) && sl.cachedPrimaryTex.handle.get() != nullptr)
                                    {
                                        bk.deferredBoosts.push_back(Step2bDeferredBoost{
                                            sl.cachedPrimaryTex.handle.get(),
                                            std::max<U32>(wantGoal, 256u),
                                            false,
                                            true});
                                    }
                                }
                                if (!sl.isPbrSurface &&
                                    effKind != 0u &&
                                    (isBuiltInInvisibleTexture(sl.cachedPrimaryTex.handle.get()) ||
                                     sl.cachedIsFullyTransparent ||
                                     primFullTrans ||
                                     texSlotIsFullyTransparentByKey(primSlot, sl.cachedPrimaryTex.key)))
                                {
                                    anySliceAccounted = true;
                                }
                                else if ((effKind == 1u || effKind == 2u) &&
                                         (primSlot == 2u || primSlot == 0u) &&
                                         sl.cachedPrimaryTex.key != 0u)
                                {
                                    skippedUnreadyAlphaSlice = true;
                                    anySliceAccounted = true;
                                }
                                else
                                {
                                    D3D12NativeMeshDrawItem draw{};
                                    draw.drawId = localId;
                                    draw.firstIndex = sl.arenaFirstIdx;
                                    draw.indexCount = sl.emittedIndexCount;
                                    draw.baseVertex = sl.arenaBaseVert;
                                    draw.opaqueDoubleSidedOrMirrored =
                                        firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                                            sl.doubleSidedMaterialOrTree,
                                            firedodo_d3d12_shadow_opt::hasPositiveModelMatrixDet(sliceWorldMatCamRel.data()),
                                            false);
                                    draw.dxrSliceSourceVbo = sl.vboSerial;
                                    draw.dxrSliceRevision = sl.dxrRangeRevision;
                                    draw.dxrSliceVertexCount = sl.vCount;
                                    draw.textureSlot = primSlot;
                                    draw.normalTextureSlot = resNormSlot;
                                    draw.ormTextureSlot = resOrmSlot;
                                    draw.emissiveTextureSlot = resEmSlot;
                                    draw.materialFlags = replayMatFlags;
                                    draw.pipelineKind = effKind;
                                    draw.isWater = (effKind == 3u);
                                    draw.useStaticArena = true;
                                    draw.isDynamicShadowCaster =
                                        step2bDynamicCaster || ((replayMatFlags & kPbrAuthoredTextureAnimation) != 0u);
                                    draw.isAttachment = isUnriggedAttachment;
                                    draw.staticWorldTransformHash = sliceWorldTransformHash;
                                    draw.hasLocalCenter = true;
                                    draw.localCenter = sl.localCenterOffset;
                                    draw.worldHalfExtents = roComputeSliceHalfExtents(sl, mm);
                                    draw.worldMatrixCamRel = sliceWorldMatCamRel;
                                    draw.baseColor = sl.cachedBaseColor;
                                    draw.materialParams = sl.cachedMaterialParams;
                                    draw.pbrEmissiveRgb = sl.cachedPbrEmissiveRgb;
                                    draw.texCoordScaleBias = {
                                        sl.cachedNormScaleU,
                                        sl.cachedNormScaleV,
                                        (effKind == 2u) ? 0.01f : effCutoff,
                                        (effKind == 2u) ? 1.0f : 0.0f};
                                    sanitizeAndPadSceneDrawCullBounds(draw, false);
                                    bk.draws.push_back(Step2bParDraw{
                                        draw,
                                        sliceExactWorldTrans,
                                        replayBaseId != 0u ? makeDrawVelocityKey(replayBaseId, 0u, 0u) : 0u,
                                        sliceKey,
                                        sliceKey,
                                        (!isUnriggedAttachment && !step2bDynamicCaster) ? objKey64 : 0u,
                                        sl.vCount,
                                        true});
                                    anySliceAccounted = true;
                                }
                            }
                        }

                        if (allSlicesValid && anySliceAccounted)
                        {
                            outObj.action = Step2bParAction::Replayed;
                            outObj.drawStart = savedDrawStart;
                            outObj.drawCount = static_cast<U32>(bk.draws.size()) - savedDrawStart;
                            outObj.texStart = savedTexStart;
                            outObj.texCount = static_cast<U32>(bk.texRefs.size()) - savedTexStart;
                            outObj.vbStart = savedVbStart;
                            outObj.vbCount = static_cast<U32>(bk.vbMarks.size()) - savedVbStart;
                            outObj.hadDeferredBoost = (bk.deferredBoosts.size() > savedBoostStart) || skippedUnreadyAlphaSlice;
                        }
                        else
                        {
                            bk.draws.resize(savedDrawStart);
                            bk.texRefs.resize(savedTexStart);
                            bk.vbMarks.resize(savedVbStart);
                            outObj.action = Step2bParAction::NeedsMainThread;
                        }
                        bk.objs.push_back(outObj);
                    }
                });
            t2bOctParEnd = step2bOctClockNow();

            static thread_local FiredodoFlatStampMap<const LLViewerTexture*, U32, 4096u> sStep2bBoostedTexGoals;
            sStep2bBoostedTexGoals.clear();
            for (std::size_t chunkIdx = 0u; chunkIdx < numReplayChunks; ++chunkIdx)
            {
                const auto& bk = sStep2bParBuckets[chunkIdx];
                sFrameVisibleAlphaMaskMarkedCount += bk.visibleAlphaMaskMarked;
                frameStep2bFastReplayHits += bk.fastReplayHits;
                for (const Step2bDeferredBoost& db : bk.deferredBoosts)
                {
                    if (!db.tex) continue;
                    const U32 wantGoal = std::max<U32>(1u, db.goalDim);
                    const U32* prevGoal = sStep2bBoostedTexGoals.findPtr(db.tex);
                    if (prevGoal && *prevGoal >= wantGoal)
                    {
                        continue;
                    }
                    sStep2bBoostedTexGoals.set(db.tex, wantGoal);
                    const U32 savedBoostGoal = texResolverPtr->activeDrawScreenGoalDim;
                    texResolverPtr->activeDrawScreenGoalDim = db.goalDim;
                    ++boostCalls;
                    const U32 boostedSlot = resolveWorldTextureSrvSlot(
                        db.tex,
                        db.isNormalRole ? 0u : 2u,
                        false,
                        db.goalDim,
                        db.isNormalRole,
                        db.wantAlpha);
                    texResolverPtr->activeDrawScreenGoalDim = savedBoostGoal;
                    if (db.wantAlpha)
                    {
                        markAndBoostVisibleAlphaOrMaskTex(db.tex, 0u, boostedSlot);
                    }
                }
            }

            boostMs = std::chrono::duration<double, std::milli>(ClubClock::now() - t2bOctParEnd).count();

            for (std::size_t chunkIdx = 0u; chunkIdx < numReplayChunks; ++chunkIdx)
            {
                if (mergedDraws.size() >= kMaxDirectNativeSceneDraws)
                {
                    break;
                }
                const auto& bk = sStep2bParBuckets[chunkIdx];
                const std::size_t baseSortedIdx = chunkIdx * kStep2bReplayChunk;
                for (std::size_t oi = 0u; oi < bk.objs.size(); ++oi)
                {
                    if (mergedDraws.size() >= kMaxDirectNativeSceneDraws)
                    {
                        break;
                    }
                    const auto& oRes = bk.objs[oi];
                    const auto& entry = sortedObjects[baseSortedIdx + oi];
                    if (oRes.action == Step2bParAction::Skip)
                    {
                        if (persistentGpuSceneWant && oRes.objKey64 != 0u)
                        {
                            firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(oRes.objKey64);
                        }
                        if (canCaptureRetainedStep2bOctBatch &&
                            entry.candidateIdx >= 0 &&
                            static_cast<std::size_t>(entry.candidateIdx) < sStep2bCandFate.size() &&
                            entry.obj != nullptr &&
                            !entry.obj->isDead() &&
                            !entry.obj->isAttachment() &&
                            entry.obj->getPCode() == LL_PCODE_VOLUME &&
                            !sStep2aDirtyVolSet.contains(entry.obj) &&
                            entry.obj->mDrawable.notNull() &&
                            !entry.obj->mDrawable->isDead() &&
                            !entry.obj->mDrawable->isActive() &&
                            !entry.obj->mDrawable->isState(LLDrawable::ANIMATED_CHILD | LLDrawable::REBUILD_ALL))
                        {
                            LLVOVolume* skipVov = fastAsVolume(entry.obj);
                            LLSpatialGroup* skipSg = entry.obj->mDrawable->getSpatialGroup();
                            const bool skipMeshLoaded =
                                skipVov != nullptr &&
                                (!skipVov->isMesh() ||
                                 (skipVov->getVolume() != nullptr && skipVov->getVolume()->isMeshAssetLoaded() &&
                                  skipVov->isMeshAtTargetLod() &&
                                  !skipVov->hasStaleMeshFaceGeometry()));
                            const bool skipSgSafeForFate5 =
                                skipSg != nullptr &&
                                !skipSg->isDead() &&
                                ((!skipSg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) &&
                                  !skipSg->mDrawMap.empty()) ||
                                 (planarMirrorActive && !skipSg->isVisible() && skipSg->mDrawMap.empty()));
                            if (skipMeshLoaded && skipSgSafeForFate5)
                            {
                                sRetainedStep2bOctBatch.batchSgs.insert(skipSg);
                                sStep2bCandFate[static_cast<std::size_t>(entry.candidateIdx)] = 5u;
                            }
                        }
                        continue;
                    }
                    if (oRes.action == Step2bParAction::AlreadyRendered)
                    {
                        if (persistentGpuSceneWant &&
                            oRes.objKey64 != 0u &&
                            entry.obj != nullptr &&
                            entry.obj->mDrawable.notNull() &&
                            firedodo_d3d12_gpu_scene::isVolumeOwnedWithResidentLods(oRes.objKey64))
                        {
                            LLDrawable* arDraw = entry.obj->mDrawable.get();
                            LLVOVolume* arVov = fastAsVolume(entry.obj);
                            const S32 arNumFaces = arDraw->getNumFaces();
                            bool allArHaveLod3 =
                                (arNumFaces > 0) &&
                                (!arVov || !arVov->isMesh() ||
                                 (arVov->isMeshAtTargetLod() && !arVov->hasStaleMeshFaceGeometry()));
                            for (S32 afi = 0; allArHaveLod3 && afi < arNumFaces; ++afi)
                            {
                                LLFace* aface = arDraw->getFace(afi);
                                if (!aface || !aface->hasGeometry()) continue;
                                const U32 afPool = aface->getPoolType();
                                if (afPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                                    afPool == LLDrawPool::POOL_WATER ||
                                    afPool == LLDrawPool::POOL_WL_SKY)
                                {
                                    continue;
                                }
                                LLVertexBuffer* avb = aface->getVertexBuffer();
                                const U32 avc = aface->getGeomCount();
                                if (!avb || avc < 3u)
                                {
                                    allArHaveLod3 = false;
                                    break;
                                }
                                const U32 avs = aface->getGeomStart();
                                const std::uint64_t exactKey = findExactRenderedVbSliceKey(avb, avs, avs + avc - 1u);
                                const auto itLod = (exactKey != 0u)
                                    ? sSliceKeyToMultiLodMap.find(exactKey)
                                    : sSliceKeyToMultiLodMap.end();
                                if (itLod == sSliceKeyToMultiLodMap.end() ||
                                    itLod->second.arenaGen != sStaticArenaGeneration ||
                                    (itLod->second.lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) == 0u)
                                {
                                    allArHaveLod3 = false;
                                    break;
                                }
                            }
                            if (!allArHaveLod3)
                            {
                                firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(oRes.objKey64);
                                firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(oRes.objKey64);
                            }
                        }
                        markObjKey64Rendered(oRes.objKey64);
                        continue;
                    }
                    if (oRes.action == Step2bParAction::Replayed && !isObjKey64Rendered(oRes.objKey64))
                    {
                        bool overlapConflict = false;
                        for (U32 vi = 0u; vi < oRes.vbCount; ++vi)
                        {
                            const auto& vm = bk.vbMarks[oRes.vbStart + vi];
                            if (isVbRangeRendered(vm.vb, vm.vStart, vm.vEnd))
                            {
                                overlapConflict = true;
                                break;
                            }
                        }
                        if (!overlapConflict)
                        {
                            const bool refreshStatsNow =
                                (((frameNum + oRes.localId) & 7u) == 0u);
                            for (U32 ti = 0u; ti < oRes.texCount; ++ti)
                            {
                                const auto& tr = bk.texRefs[oRes.texStart + ti];
                                if (tr.tex && (refreshStatsNow || !firedodoIsWorldTexSrvSlot(tr.slot)))
                                {
                                    const U32 savedParGoal = texResolverPtr->activeDrawScreenGoalDim;
                                    texResolverPtr->activeDrawScreenGoalDim = tr.goalDim;
                                    refreshReplayedWorldTextureStats(
                                        tr.tex,
                                        static_cast<float>(tr.goalDim) * static_cast<float>(tr.goalDim),
                                        tr.slot,
                                        tr.isNormalRole);
                                    texResolverPtr->activeDrawScreenGoalDim = savedParGoal;
                                }
                                if (firedodoIsWorldTexSrvSlot(tr.slot) && tr.key != 0u)
                                {
                                    harvestedTextureKeys.note(tr.slot, tr.key);
                                    touchWorldTexSlotFrame(tr.slot);
                                }
                            }
                            const bool touchStagger = (((frameNum + oRes.localId) & 31u) == 0u);
                            const Step2bFastReplayCacheEntry* feCapPtr = nullptr;
                            const RetainedStep2bOctObjMeta* metaCapPtr = nullptr;
                            if (oRes.fromFastReplayCache &&
                                (oRes.refreshedTexCommitEpoch || oRes.refreshedGlobalVboEpoch || touchStagger ||
                                 (canCaptureRetainedStep2bOctBatch && !oRes.hadDeferredBoost)))
                            {
                                if (auto itFastMut = sStep2bFastReplayCache.find(oRes.objKey64);
                                    itFastMut != sStep2bFastReplayCache.end())
                                {
                                    if (oRes.refreshedTexCommitEpoch)
                                    {
                                        itFastMut->second.worldTexCommitEpoch = curStep2bTexCommitEpochTop;
                                    }
                                    if (touchStagger)
                                    {
                                        itFastMut->second.lastUsedFrame = frameNum;
                                    }
                                    feCapPtr = &itFastMut->second;
                                }
                                if (oRes.refreshedTexCommitEpoch || oRes.refreshedGlobalVboEpoch ||
                                    (canCaptureRetainedStep2bOctBatch && !oRes.hadDeferredBoost))
                                {
                                    if (auto itMetaMut = sRetainedStep2bOctObjMeta.find(oRes.objKey64);
                                        itMetaMut != sRetainedStep2bOctObjMeta.end())
                                    {
                                        if (oRes.refreshedTexCommitEpoch)
                                        {
                                            itMetaMut->second.verifiedTexCommitEpoch = curStep2bTexCommitEpochTop;
                                            itMetaMut->second.worldTexEvictionEpoch = curStep2bTexEvictionEpochTop;
                                        }
                                        if (oRes.refreshedGlobalVboEpoch)
                                        {
                                            itMetaMut->second.verifiedGlobalVboEpoch = curStep2bGlobalVboEpochTop;
                                        }
                                        metaCapPtr = &itMetaMut->second;
                                    }
                                }
                            }
                            if (touchStagger)
                            {
                                if (const auto itObjRec = lastObjectSliceKeys.find(oRes.objKey64);
                                    itObjRec != lastObjectSliceKeys.end())
                                {
                                    for (std::uint64_t sliceKey : itObjRec->second.sliceKeys)
                                    {
                                        if (auto itSl = staticVboSliceCache.find(sliceKey); itSl != staticVboSliceCache.end())
                                        {
                                            itSl->second.lastUsedFrame = frameNum;
                                        }
                                    }
                                }
                            }
                            for (U32 vi = 0u; vi < oRes.vbCount; ++vi)
                            {
                                const auto& vm = bk.vbMarks[oRes.vbStart + vi];
                                markVbRangeRendered(vm.vb, vm.vStart, vm.vEnd, vm.sliceKey);
                            }
                            const bool checkParMultiLod =
                                persistentGpuSceneWant &&
                                oRes.objKey64 != 0u &&
                                firedodo_d3d12_gpu_scene::isVolumeOwnedWithResidentLods(oRes.objKey64);
                            bool allParDrawsHaveMultiLod = (oRes.drawCount > 0u);
                            const bool markMirrorOnlyNoShadow =
                                planarMirrorActive &&
                                entry.distSq > 144.0f &&
                                entry.origOrder < sStep2bSortedMirrorOnly.size() &&
                                sStep2bSortedMirrorOnly[entry.origOrder] != 0u;
                            for (U32 di = 0u; di < oRes.drawCount; ++di)
                            {
                                if (mergedDraws.size() >= kMaxDirectNativeSceneDraws ||
                                    staticDrawsEmitted >= kMaxDirectNativeStaticDraws)
                                {
                                    allParDrawsHaveMultiLod = false;
                                    break;
                                }
                                const auto& pd = bk.draws[oRes.drawStart + di];
                                if (checkParMultiLod)
                                {
                                    const auto itLod = (pd.multiLodSliceKey != 0u)
                                        ? sSliceKeyToMultiLodMap.find(pd.multiLodSliceKey)
                                        : sSliceKeyToMultiLodMap.end();
                                    if (itLod == sSliceKeyToMultiLodMap.end() ||
                                        itLod->second.arenaGen != sStaticArenaGeneration ||
                                        (itLod->second.lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) == 0u)
                                    {
                                        allParDrawsHaveMultiLod = false;
                                    }
                                }
                                sPendingExactWorldTrans = pd.exactWorldTranslation;
                                sPendingExactWorldTransValid = true;
                                sPendingMultiLodSliceKey = pd.multiLodSliceKey;
                                sPendingVolObjKey64 = pd.volObjKey64;
                                if (markMirrorOnlyNoShadow)
                                {
                                    D3D12NativeMeshDrawItem mirDraw = pd.draw;
                                    mirDraw.materialFlags |= kSceneRiggedNoShadowFlag;
                                    pushMergedDraw(mirDraw, pd.velKey, false, /*alreadySanitized=*/true);
                                }
                                else
                                {
                                    pushMergedDraw(pd.draw, pd.velKey, false, /*alreadySanitized=*/true);
                                }
                                ++staticArenaDrawsEmittedThisFrame;
                                ++staticDrawsEmitted;
                                staticIndicesEmitted += pd.draw.indexCount;
                                if (pd.firstSubOfSlice)
                                {
                                    staticVertsEmitted += pd.vCount;
                                }
                                if (pd.draw.pipelineKind == 3u)
                                {
                                    ++waterDrawsEmitted;
                                }
                            }
                            if (checkParMultiLod && !allParDrawsHaveMultiLod)
                            {
                                firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(oRes.objKey64);
                            }
                            bool cachedCleanStaticForBatch = oRes.fromFastReplayCache;
                            if (!oRes.fromFastReplayCache &&
                                !oRes.hadDeferredBoost &&
                                oRes.drawCount > 0u &&
                                oRes.objKey64 != 0u &&
                                entry.obj != nullptr &&
                                !entry.obj->isDead() &&
                                !entry.obj->isAttachment() &&
                                entry.obj->mDrawable.notNull() &&
                                !entry.obj->mDrawable->isDead())
                            {
                                LLDrawable* cDraw = entry.obj->mDrawable.get();
                                LLSpatialGroup* cSg = cDraw->getSpatialGroup();
                                LLVOVolume* cVov = fastAsVolume(entry.obj);
                                if (!cDraw->isActive() &&
                                    !cDraw->isState(LLDrawable::ANIMATED_CHILD | LLDrawable::FORCE_INVISIBLE) &&
                                    cVov != nullptr &&
                                    !cVov->isFlexibleFast() &&
                                    !cVov->isRiggedMesh() &&
                                    !cVov->isAnimatedObject() &&
                                    cVov->mTextureAnimp == nullptr &&
                                    (!cVov->isMesh() ||
                                     (cVov->isMeshAtTargetLod() && !cVov->hasStaleMeshFaceGeometry())) &&
                                    cSg != nullptr &&
                                    !cSg->isDead() &&
                                    ((!cSg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) &&
                                      !cSg->mDrawMap.empty()) ||
                                     (planarMirrorActive && !cSg->isVisible() && oRes.vbCount == 0u && cSg->mDrawMap.empty() &&
                                      !cSg->hasState(LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO))))
                                {
                                    LLViewerRegion* cReg = cDraw->getRegion() ? cDraw->getRegion() : entry.obj->getRegion();
                                    const LLMatrix4* cMm = cReg ? &(cReg->mRenderMatrix) : nullptr;
                                    Step2bFastReplayCacheEntry newFe{};
                                    newFe.objectId = entry.obj->getID();
                                    newFe.drawable = cDraw;
                                    newFe.sg = cSg;
                                    newFe.drawableState = cDraw->getState();
                                    newFe.numFaces = cDraw->getNumFaces();
                                    newFe.volumeDetail = (cVov->getVolume() != nullptr) ? cVov->getVolume()->getDetail() : -1.0f;
                                    newFe.volumeLod = cVov->getLOD();
                                    newFe.arenaGeneration = sStaticArenaGeneration;
                                    newFe.worldTexCommitEpoch = curStep2bTexCommitEpochTop;
                                    newFe.gltfMatContentStamp = computeDrawableGltfMatContentStamp(cDraw, entry.obj);
                                    newFe.modelMatPtr = cMm;
                                    if (cMm != nullptr)
                                    {
                                        std::memcpy(newFe.modelMat12.data(), &cMm->mMatrix[0][0], 12u * sizeof(float));
                                    }
                                    newFe.lastUsedFrame = frameNum;
                                    newFe.vbMarks.reserve(oRes.vbCount);
                                    for (U32 vi = 0u; vi < oRes.vbCount; ++vi)
                                    {
                                        const auto& vm = bk.vbMarks[oRes.vbStart + vi];
                                        Step2bCachedReplayVbMark mark{vm.vb, vm.vStart, vm.vEnd, vm.sliceKey};
                                        queryVboSerialAndEpochCached(vm.vb, mark.vboSerial, mark.vboEpoch);
                                        firedodoMarkVboTrackedForRetainedCache(vm.vb);
                                        newFe.vbMarks.push_back(mark);
                                    }
                                    if (const auto objectSlices = lastObjectSliceKeys.find(oRes.objKey64);
                                        objectSlices != lastObjectSliceKeys.end())
                                    {
                                        for (const auto sliceKey : objectSlices->second.sliceKeys)
                                        {
                                            Step2bCachedReplaySlice allocation{sliceKey};
                                            if (const auto liveSlice = staticVboSliceCache.find(sliceKey);
                                                liveSlice != staticVboSliceCache.end())
                                            {
                                                allocation.arenaBaseVert = liveSlice->second.arenaBaseVert;
                                                allocation.arenaFirstIdx = liveSlice->second.arenaFirstIdx;
                                            }
                                            newFe.slices.push_back(allocation);
                                        }
                                    }
                                    newFe.texRefs.reserve(oRes.texCount);
                                    for (U32 ti = 0u; ti < oRes.texCount; ++ti)
                                    {
                                        const auto& tr = bk.texRefs[oRes.texStart + ti];
                                        newFe.texRefs.push_back(Step2bCachedReplayTexRef{tr.tex, tr.goalDim, tr.slot, tr.key, tr.isNormalRole});
                                    }
                                    newFe.draws.reserve(oRes.drawCount);
                                    for (U32 di = 0u; di < oRes.drawCount; ++di)
                                    {
                                        const auto& pd = bk.draws[oRes.drawStart + di];
                                        Step2bCachedReplayDraw cd{};
                                        cd.drawTemplate = pd.draw;
                                        cd.worldTranslation[0] = pd.exactWorldTranslation[0];
                                        cd.worldTranslation[1] = pd.exactWorldTranslation[1];
                                        cd.worldTranslation[2] = pd.exactWorldTranslation[2];
                                        cd.velKey = pd.velKey;
                                        cd.multiLodSliceKey = pd.multiLodSliceKey;
                                        cd.sliceCacheKey = pd.sliceCacheKey;
                                        cd.volObjKey64 = pd.volObjKey64;
                                        cd.vCount = pd.vCount;
                                        cd.firstSubOfSlice = pd.firstSubOfSlice;
                                        newFe.draws.push_back(cd);
                                    }
                                    bool hasAnyGltf = false;
                                    const U8 numObjTes = entry.obj ? entry.obj->getNumTEs() : 0u;
                                    for (S32 gfi = 0; gfi < newFe.numFaces; ++gfi)
                                    {
                                        if (const LLFace* gf = cDraw->getFace(gfi))
                                        {
                                            const LLTextureEntry* gte = gf->getTextureEntry();
                                            if (!gte && entry.obj)
                                            {
                                                const S32 rawOff = gf->getTEOffset();
                                                const U8 teIdx = (rawOff >= 0 && rawOff < static_cast<S32>(numObjTes))
                                                    ? static_cast<U8>(rawOff)
                                                    : static_cast<U8>(gfi);
                                                if (teIdx < numObjTes)
                                                {
                                                    gte = entry.obj->getTE(teIdx);
                                                }
                                            }
                                            if (gte && (gte->getGLTFRenderMaterial() != nullptr || gte->getGLTFMaterial() != nullptr))
                                            {
                                                hasAnyGltf = true;
                                                break;
                                            }
                                        }
                                    }
                                    const LLVector3 cPos = entry.obj->getPositionAgent();
                                    RetainedStep2bOctObjMeta newMeta{};
                                    newMeta.faceBindingStamp = cDraw->getOwnerFaceBindingStamp();
                                    newMeta.worldTexEvictionEpoch = curStep2bTexEvictionEpochTop;
                                    newMeta.gltfMatMutationEpoch = curStep2bGltfMatEpochTop;
                                    newMeta.verifiedTexCommitEpoch = curStep2bTexCommitEpochTop;
                                    newMeta.verifiedGlobalVboEpoch = curStep2bGlobalVboEpochTop;
                                    newMeta.posAgent = {cPos.mV[0], cPos.mV[1], cPos.mV[2]};
                                    newMeta.hasAnyGltfMat = hasAnyGltf;
                                    const auto [itInsFe, feInserted] =
                                        sStep2bFastReplayCache.insert_or_assign(oRes.objKey64, std::move(newFe));
                                    (void)feInserted;
                                    indexStep2bFastReplayEntry(oRes.objKey64, itInsFe->second);
                                    const auto [itInsMeta, metaInserted] =
                                        sRetainedStep2bOctObjMeta.insert_or_assign(oRes.objKey64, newMeta);
                                    (void)metaInserted;
                                    feCapPtr = &itInsFe->second;
                                    metaCapPtr = &itInsMeta->second;
                                    cachedCleanStaticForBatch = true;
                                }
                            }
                            if (canCaptureRetainedStep2bOctBatch &&
                                cachedCleanStaticForBatch &&
                                !oRes.hadDeferredBoost &&
                                !entry.obj->isAttachment() &&
                                !sStep2aDirtyVolSet.contains(entry.obj) &&
                                entry.candidateIdx >= 0 &&
                                static_cast<std::size_t>(entry.candidateIdx) < sCachedStep2bCandidates.size())
                            {
                                const std::size_t cIdx = static_cast<std::size_t>(entry.candidateIdx);
                                const CachedStep2bCandidate& ceCap = sCachedStep2bCandidates[cIdx];
                                if (ceCap.cachedMetaValid &&
                                    ceCap.hintListIdx >= 0 &&
                                    ceCap.hintListIdx < totalObjs &&
                                    gObjectList.getObject(ceCap.hintListIdx) == entry.obj &&
                                    feCapPtr != nullptr &&
                                    metaCapPtr != nullptr &&
                                    feCapPtr->drawable != nullptr &&
                                    !feCapPtr->drawable->isSpatialBridge() &&
                                    !feCapPtr->draws.empty() &&
                                    !feCapPtr->slices.empty())
                                {
                                    const Step2bFastReplayCacheEntry& feCap = *feCapPtr;
                                    const RetainedStep2bOctObjMeta& metaCap = *metaCapPtr;
                                    RetainedStep2bOctBatchEntry be{};
                                    be.candidateIdx = cIdx;
                                    be.hintListIdx = ceCap.hintListIdx;
                                    be.objPtr = entry.obj;
                                    be.drawable = feCap.drawable;
                                    be.sg = feCap.sg;
                                    be.modelMatPtr = feCap.modelMatPtr;
                                    be.modelMat12 = feCap.modelMat12;
                                    be.posAgent = metaCap.posAgent;
                                    be.objKey64 = oRes.objKey64;
                                    be.localId = oRes.localId;
                                    be.drawableState = feCap.drawableState;
                                    be.numFaces = feCap.numFaces;
                                    be.faceBindingStamp = metaCap.faceBindingStamp;
                                    be.gltfMatContentStamp = feCap.gltfMatContentStamp;
                                    be.hasAnyGltfMat = metaCap.hasAnyGltfMat;
                                    be.drawStart = static_cast<U32>(sRetainedStep2bOctBatch.draws.size());
                                    be.drawCount = static_cast<U32>(feCap.draws.size());
                                    sRetainedStep2bOctBatch.draws.insert(
                                        sRetainedStep2bOctBatch.draws.end(), feCap.draws.begin(), feCap.draws.end());
                                    be.texStart = static_cast<U32>(sRetainedStep2bOctBatch.texRefs.size());
                                    be.texCount = static_cast<U32>(feCap.texRefs.size());
                                    sRetainedStep2bOctBatch.texRefs.insert(
                                        sRetainedStep2bOctBatch.texRefs.end(), feCap.texRefs.begin(), feCap.texRefs.end());
                                    be.vbStart = static_cast<U32>(sRetainedStep2bOctBatch.vbMarks.size());
                                    be.vbCount = static_cast<U32>(feCap.vbMarks.size());
                                    for (const Step2bCachedReplayVbMark& vmCap : feCap.vbMarks)
                                    {
                                        firedodoMarkVboTrackedForRetainedCache(vmCap.vb);
                                    }
                                    sRetainedStep2bOctBatch.vbMarks.insert(
                                        sRetainedStep2bOctBatch.vbMarks.end(), feCap.vbMarks.begin(), feCap.vbMarks.end());
                                    be.sliceStart = static_cast<U32>(sRetainedStep2bOctBatch.slices.size());
                                    be.sliceCount = static_cast<U32>(feCap.slices.size());
                                    sRetainedStep2bOctBatch.slices.insert(
                                        sRetainedStep2bOctBatch.slices.end(), feCap.slices.begin(), feCap.slices.end());

                                    LLVector3 pCenter = entry.obj->getPositionAgent();
                                    std::array<float, 3> pHalfExt{0.5f, 0.5f, 0.5f};
                                    bool pHasTight = false;
                                    if (const LLVector4a* pExt = feCap.drawable->getSpatialExtents())
                                    {
                                        const F32* eMin = pExt[0].getF32ptr();
                                        const F32* eMax = pExt[1].getF32ptr();
                                        if (eMin && eMax &&
                                            std::isfinite(eMin[0]) && std::isfinite(eMin[1]) && std::isfinite(eMin[2]) &&
                                            std::isfinite(eMax[0]) && std::isfinite(eMax[1]) && std::isfinite(eMax[2]) &&
                                            (eMax[0] >= eMin[0] && eMax[1] >= eMin[1] && eMax[2] >= eMin[2]) &&
                                            (eMax[0] > eMin[0] || eMax[1] > eMin[1] || eMax[2] > eMin[2]))
                                        {
                                            pCenter.setVec(
                                                0.5f * (eMin[0] + eMax[0]),
                                                0.5f * (eMin[1] + eMax[1]),
                                                0.5f * (eMin[2] + eMax[2]));
                                            pHalfExt = {
                                                std::max(0.05f, 0.5f * (eMax[0] - eMin[0])),
                                                std::max(0.05f, 0.5f * (eMax[1] - eMin[1])),
                                                std::max(0.05f, 0.5f * (eMax[2] - eMin[2]))};
                                            pHasTight = true;
                                        }
                                    }
                                    if (!pHasTight)
                                    {
                                        const LLVector3 ps = entry.obj->getScale();
                                        pHalfExt = {
                                            std::max(0.05f, 0.5f * std::fabs(ps.mV[0])),
                                            std::max(0.05f, 0.5f * std::fabs(ps.mV[1])),
                                            std::max(0.05f, 0.5f * std::fabs(ps.mV[2]))};
                                    }
                                    const float pHalfDiag = std::sqrt(
                                        pHalfExt[0] * pHalfExt[0] + pHalfExt[1] * pHalfExt[1] + pHalfExt[2] * pHalfExt[2]);
                                    LLViewerRegion* pReg = entry.obj->getRegion();
                                    be.pickCenterAgent = {pCenter.mV[0], pCenter.mV[1], pCenter.mV[2]};
                                    be.pickTemplate.drawId = oRes.localId;
                                    be.pickTemplate.radius = std::max(0.25f, std::isfinite(pHalfDiag) ? pHalfDiag : 0.5f);
                                    be.pickTemplate.objectUuid = entry.obj->getID();
                                    be.pickTemplate.regionKey = reinterpret_cast<std::uintptr_t>(pReg);
                                    be.pickTemplate.regionHandle = pReg ? pReg->getHandle() : 0u;
                                    be.pickTemplate.halfExtents = pHalfExt;
                                    be.pickTemplate.canSelect =
                                        entry.obj->mbCanSelect && (entry.obj->getClickAction() != CLICK_ACTION_IGNORE);
                                    be.pickTemplate.isAvatar = false;
                                    be.pickTemplate.isReflectionProbe =
                                        (entry.obj->mReflectionProbe.notNull() || entry.obj->isReflectionProbe());
                                    be.hasPickTemplate = true;

                                    sRetainedStep2bOctBatch.entries.push_back(be);
                                    sRetainedStep2bOctBatch.entryObjSet.insert(be.objPtr);
                                    if (be.sg != nullptr)
                                    {
                                        sRetainedStep2bOctBatch.batchSgs.insert(be.sg);
                                    }
                                    sStep2bCandFate[cIdx] = 3u;
                                }
                            }
                            else if (canCaptureRetainedStep2bOctBatch &&
                                     oRes.drawCount == 0u &&
                                     !oRes.hadDeferredBoost &&
                                     entry.obj != nullptr &&
                                     !entry.obj->isDead() &&
                                     !entry.obj->isAttachment() &&
                                     entry.obj->getPCode() == LL_PCODE_VOLUME &&
                                     !sStep2aDirtyVolSet.contains(entry.obj) &&
                                     entry.candidateIdx >= 0 &&
                                     static_cast<std::size_t>(entry.candidateIdx) < sStep2bCandFate.size() &&
                                     entry.obj->mDrawable.notNull() &&
                                     !entry.obj->mDrawable->isDead() &&
                                     !entry.obj->mDrawable->isActive() &&
                                     !entry.obj->mDrawable->isState(LLDrawable::ANIMATED_CHILD | LLDrawable::REBUILD_ALL))
                            {
                                LLVOVolume* emptyVov = fastAsVolume(entry.obj);
                                LLSpatialGroup* emptySg = entry.obj->mDrawable->getSpatialGroup();
                                const bool emptyMeshLoaded =
                                    emptyVov != nullptr &&
                                    (!emptyVov->isMesh() ||
                                     (emptyVov->getVolume() != nullptr && emptyVov->getVolume()->isMeshAssetLoaded() &&
                                      emptyVov->isMeshAtTargetLod() &&
                                      !emptyVov->hasStaleMeshFaceGeometry()));
                                const bool emptySgSafeForFate5 =
                                    emptySg != nullptr &&
                                    !emptySg->isDead() &&
                                    ((!emptySg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) &&
                                      !emptySg->mDrawMap.empty()) ||
                                     (planarMirrorActive && !emptySg->isVisible() && emptySg->mDrawMap.empty()));
                                if (emptyMeshLoaded && emptySgSafeForFate5)
                                {
                                    sRetainedStep2bOctBatch.batchSgs.insert(emptySg);
                                    sStep2bCandFate[static_cast<std::size_t>(entry.candidateIdx)] = 5u;
                                }
                            }
                            markObjKey64Rendered(oRes.objKey64);
                            continue;
                        }
                    }
                    if (oRes.objKey64 != 0u)
                    {
                        sStep2bFastReplayCache.erase(oRes.objKey64);
                        sRetainedStep2bOctObjMeta.erase(oRes.objKey64);
                    }
                    const bool isMirrorOnlyCold = mirrorOnlyCold(entry);
                    const LLPCode coldPcode = entry.obj ? entry.obj->getPCode() : 0;
                    const bool isLegacyTreeOrGrassCold =
                        (coldPcode == LL_PCODE_LEGACY_TREE || coldPcode == LL_PCODE_LEGACY_GRASS);
                    // Classic Linden trees/grass and already-cached texture-animated volumes bypass
                    // Step 2a/Step 2b fast replay; deferring them under the cold-geometry budget causes
                    // swaying canopies and their CSM shadows to blink in/out during camera motion.
                    const bool isWarmTexAnimCold =
                        !isMirrorOnlyCold && !isLegacyTreeOrGrassCold &&
                        isWarmTexAnimVolCold(entry.obj, oRes.objKey64, oRes.hadTexAnimFace);
                    if (!(!isMirrorOnlyCold && (isLegacyTreeOrGrassCold || isWarmTexAnimCold)) &&
                        !coldBudget.allows(entry.distSq, isMirrorOnlyCold))
                    {
                        // This object must be reconsidered before retaining the batch.
                        any2bOctColdMissDeferred = true;
                        ++coldDeferred;
                        continue;
                    }
                    harvestCold(entry, isMirrorOnlyCold, !isMirrorOnlyCold && !isLegacyTreeOrGrassCold && !isWarmTexAnimCold);
                }
            }
        }
        else
        {
            for (const ObjectDistEntry& entry : sortedObjects)
            {
                if (mergedDraws.size() >= kMaxDirectNativeSceneDraws)
                {
                    break;
                }
                LLViewerObject* obj = entry.obj;
                if (!obj || obj->isDead() || obj->isHUDAttachment())
                {
                    continue;
                }
                const LLPCode pcode = obj->getPCode();
                const bool isLegacyTreeOrGrassObj =
                    (pcode == LL_PCODE_LEGACY_TREE || pcode == LL_PCODE_LEGACY_GRASS);
                if (!isLegacyTreeOrGrassObj && pcode != LL_PCODE_VOLUME)
                {
                    continue;
                }
                const bool isMirrorOnlyCold = mirrorOnlyCold(entry);
                const bool isWarmTexAnimCold =
                    !isMirrorOnlyCold && !isLegacyTreeOrGrassObj &&
                    isWarmTexAnimVolCold(obj, 0u, false);
                if (!(!isMirrorOnlyCold && (isLegacyTreeOrGrassObj || isWarmTexAnimCold)) &&
                    !coldBudget.allows(entry.distSq, isMirrorOnlyCold))
                {
                    any2bOctColdMissDeferred = true;
                    ++coldDeferred;
                    continue;
                }
                harvestCold(entry, isMirrorOnlyCold, !isMirrorOnlyCold && !isLegacyTreeOrGrassObj && !isWarmTexAnimCold);
            }
        }
        t2bOctCommitEnd = step2bOctClockNow();
        if (smoothLodFadeInEnabled && !sStep2bColdFadeInStartFrame.empty())
        {
            for (auto itFade = sStep2bColdFadeInStartFrame.begin(); itFade != sStep2bColdFadeInStartFrame.end();)
            {
                if (frameNum < itFade->second || (frameNum - itFade->second) >= kStep2bColdFadeInFrames)
                {
                    itFade = sStep2bColdFadeInStartFrame.erase(itFade);
                }
                else
                {
                    ++itFade;
                }
            }
            if (!sStep2bColdFadeInStartFrame.empty())
            {
                for (std::size_t di = drawsBeforeStep2b; di < mergedDraws.size(); ++di)
                {
                    D3D12NativeMeshDrawItem& dr = mergedDraws[di];
                    if (dr.drawId == 0u || dr.pipelineKind > 1u || dr.isWater || dr.isTerrain ||
                        dr.isParticle || dr.isHudAttachment || dr.riggedAvatarId != 0u ||
                        dr.hideInMainCameraView)
                    {
                        continue;
                    }
                    const auto itFade = sStep2bColdFadeInStartFrame.find(dr.drawId);
                    if (itFade == sStep2bColdFadeInStartFrame.end())
                    {
                        continue;
                    }
                    const U32 age = frameNum - itFade->second;
                    const float u = static_cast<float>(age + 1u) / static_cast<float>(kStep2bColdFadeInFrames + 1u);
                    const float t = u * u * (3.0f - 2.0f * u);
                    const U32 cov = std::clamp<U32>(static_cast<U32>(std::lround(t * 254.0f)), 24u, 240u);
                    if (dr.ditherCoverage255 == 0u || dr.ditherCoverage255 == 255u)
                    {
                        dr.ditherCoverage255 = static_cast<std::uint8_t>(cov);
                        dr.invertBayerDither = 0u;
                        if (di < stagedPersistentMeta.size())
                        {
                            stagedPersistentMeta[di].isStaticPersistable = false;
                        }
                    }
                }
            }
        }
        const auto commitStart = t2bOctParEnd == ClubClock::time_point{} ? t2bOctCandEnd : t2bOctParEnd;
        const double commitMs = std::chrono::duration<double, std::milli>(t2bOctCommitEnd - commitStart).count();
        static thread_local U32 lastSlowCommitFrame = 0u;
        if (!gHeadlessClient && commitMs >= 8.0 && frameNum - lastSlowCommitFrame >= 30u)
        {
            lastSlowCommitFrame = frameNum;
            LL_INFOS("Firedodo") << "[D3D12Step2bCommitSlow] frame=" << frameNum
                << " commitMs=" << commitMs << " boostMs=" << boostMs << " boostCalls=" << boostCalls
                << " coldMs=" << coldBudget.buildMs << " maxObjectMs=" << largestColdMs
                << " coldObjects=" << coldBudget.objects << " deferred=" << coldDeferred
                << " budget=" << coldBudget.enabled << " moving=" << coldBudget.moving
                << " warmup=" << inInitialWarmupWindow << LL_ENDL;
        }
        bool capturedRetainedStep2bOctThisFrame = false;
        if (any2bOctColdMissDeferred && canCaptureRetainedStep2bOctBatch)
        {
            sRetainedStep2bOctBatch.clear();
        }
        if (canCaptureRetainedStep2bOctBatch && !any2bOctColdMissDeferred)
        {
            sRetainedStep2bOctBatch.uniqueTexRefs.clear();
            sRetainedStep2bOctBatch.uniqueTexRefs.reserve(
                std::min<std::size_t>(sRetainedStep2bOctBatch.texRefs.size(), 512u));
            for (const Step2bCachedReplayTexRef& tr : sRetainedStep2bOctBatch.texRefs)
            {
                if (tr.key != 0u)
                {
                    sRetainedStep2bOctBatch.uniqueTexRefs.push_back(
                        Step2bCachedReplayTexRef{nullptr, 0u, tr.slot, tr.key, tr.isNormalRole});
                }
            }
            std::sort(
                sRetainedStep2bOctBatch.uniqueTexRefs.begin(),
                sRetainedStep2bOctBatch.uniqueTexRefs.end(),
                [](const Step2bCachedReplayTexRef& a, const Step2bCachedReplayTexRef& b) noexcept {
                    if (a.key != b.key) return a.key < b.key;
                    if (a.slot != b.slot) return a.slot < b.slot;
                    return a.isNormalRole < b.isNormalRole;
                });
            sRetainedStep2bOctBatch.uniqueTexRefs.erase(
                std::unique(
                    sRetainedStep2bOctBatch.uniqueTexRefs.begin(),
                    sRetainedStep2bOctBatch.uniqueTexRefs.end(),
                    [](const Step2bCachedReplayTexRef& a, const Step2bCachedReplayTexRef& b) noexcept {
                        return a.key == b.key && a.slot == b.slot && a.isNormalRole == b.isNormalRole;
                    }),
                sRetainedStep2bOctBatch.uniqueTexRefs.end());
            sRetainedStep2bOctBatch.dynamicCandidateIndices.clear();
            for (std::size_t ci = 0u; ci < sStep2bCandFate.size(); ++ci)
            {
                if (sStep2bCandFate[ci] == 1u || sStep2bCandFate[ci] == 4u)
                {
                    sRetainedStep2bOctBatch.dynamicCandidateIndices.push_back(ci);
                }
            }
            sRetainedStep2bOctBatch.worldTexCommitEpoch =
                static_cast<U64>(nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire));
            auto& snap = sRetainedStep2bOctBatch.epochSnap;
            snap.arenaGeneration = sStaticArenaGeneration;
            snap.worldTexEvictionEpoch = nativeCutoverState().worldGpuBudgetEvictionsTotal;
            snap.gltfMatMutationEpoch = liveGltfMatMutationEpoch();
            snap.worldGeneration = step2bWorldGeneration;
            snap.volumeOctreeEpoch = sStaticWorldVolumeOctreeEpoch.load(std::memory_order_acquire);
            snap.retainedInvalidationsTotal =
                sStaticWorldRetainedInvalidationsTotal.load(std::memory_order_relaxed);
            snap.lateVboInvEpoch = firedodo_step2a_cache::lateVboInvalidationEpoch();
            const U64 snapStaticArenaRetiredSigRaw =
                firedodo_step2a_cache::makeStaticArenaRetiredSig(
                    sStaticArenaDeadVerts,
                    sStaticArenaDeadIndices,
                    sStaticArenaRetiredVertSpans.size(),
                    sStaticArenaRetiredIdxSpans.size()) ^
                (sStaticArenaRetireSerial * 0x9E3779B97F4A7C15ULL);
            snap.staticArenaRetiredSig =
                (snapStaticArenaRetiredSigRaw == 0u) ? 1u : snapStaticArenaRetiredSigRaw;
            snap.retainedStampedGroupsHash = frameRetainedStampedGroupsHash;
            snap.totalObjects = static_cast<std::size_t>(std::max<S32>(0, totalObjs));
            snap.deadObjectCount = curStep2bDeadObjs;
            snap.regionCount = curStep2bRegionCount;
            snap.cachedCandidateCount = sCachedStep2bCandidates.size();
            snap.fastReplayCacheSize = sStep2bFastReplayCache.size();
            snap.staticSliceCacheSize = staticVboSliceCache.size();
            snap.retainedStampedGroupCount = frameRetainedStampedGroupsCount;
            snap.capturedFrame = frameNum;
            snap.cameraPose = liveStep2bCameraPose;
            sRetainedStep2bOctBatch.capturedStampedGroups = sRetainedStampedGroupListThisFrame;
            snap.valid = true;
            capturedRetainedStep2bOctThisFrame = true;
        }
        firedodo_step2a_cache::noteRetainedStep2bOctBatchOutcome(
            sRetainedStep2bOctBackoff,
            liveStep2bCameraPose,
            frameNum,
            usedRetainedStep2bOctBatch,
            capturedRetainedStep2bOctThisFrame);
        sLastObservedStep2bLateVboInvEpoch = curStep2bLateVboInvEpochTop;
        sLastObservedStep2bGlobalVboEpoch = curStep2bGlobalVboEpochTop;
        sLastObservedStep2bStaticArenaRetiredSig = curStep2bStaticArenaRetiredSigTop;
        sRetainedSceneDiag.step2bFastReplayHitsLastFrame.store(frameStep2bFastReplayHits, std::memory_order_relaxed);
        sP23Step2bRiggedFastReplayHitsLastFrame.store(frameStep2bRiggedFastReplayHits, std::memory_order_relaxed);
        flushPendingDynamicPackJobs();
        tStep2bEnd = std::chrono::steady_clock::now();
        renderMapDrawsEmitted = mergedDraws.size() - drawsBeforeStep2A;
        (void)renderMapDrawsEmitted;

        struct CandidateVolumeFaceSlice
        {
            const LLVector4a* positions = nullptr;
            const LLVector4a* normals = nullptr;
            const LLVector2* texCoords = nullptr;
            const LLVector4a* weights = nullptr;
            const U16* indices = nullptr;
            S32 numVertices = 0;
            S32 numIndices = 0;
            const LLMatrix4a* skinPalette = nullptr;
            U32 skinPaletteCount = 0u;
            std::array<float, 4> baseColor{0.82f, 0.80f, 0.76f, 1.0f};
            std::array<std::uint8_t, 4> rgba{210u, 204u, 194u, 255u};
            float scaleS = 1.0f;
            float scaleT = 1.0f;
            float offsetS = 0.0f;
            float offsetT = 0.0f;
            float roughness = 0.68f;
            float metallic = 0.05f;
            float emissive = 0.0f;
            std::array<float, 4> pbrEmissiveRgb{};
            float alphaCutoff = 0.0f;
            U32 pipelineKind = 0u;
            U32 textureSlot = 2u;
            U32 normalTextureSlot = 0u;
            U32 ormTextureSlot = 0u;
            U32 emissiveTextureSlot = 0u;
            U32 materialFlags = 0u;
            std::array<float, 6> texMatrix2x3{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
            bool hasTexMatrix2x3 = false;
            bool isAttachment = false;
        };

        // Harvest nearby candidate objects on main thread with ref-counted LLVolume / LLVertexBuffer retention
        struct CandidateInput
        {
            U32 drawId = 0u;
            std::uint64_t objKey64 = 0u;
            U8 pcode = 0u;
            bool isAvatar = false;
            bool alreadyRendered = false;
            std::array<float, 3> pos{};
            std::array<float, 4> quat{};
            std::array<float, 3> scale{};
            LLPointer<LLVolume> volumeHold;
            std::array<CandidateVolumeFaceSlice, 16> volumeFaces{};
            U32 volumeFaceCount = 0u;
            LLPointer<LLVertexBuffer> terrainVbHold;
            const LLVector4a* terrainPosBase = nullptr;
            const LLVector4a* terrainNormBase = nullptr;
            const LLVector2* terrainUvBase = nullptr;
            const U16* terrainIdxBase = nullptr;
            U32 terrainGeomStart = 0u;
            U32 terrainGeomCount = 0u;
            U32 terrainIdxStart = 0u;
            U32 terrainIdxCount = 0u;
            U32 primaryTextureSlot = 2u;
            U32 riggedAvatarId = 0u;
            float riggedSortAnchorCamRel[3]{0.0f, 0.0f, 0.0f};
            bool hasRiggedSortAnchor = false;
            bool hideInMainCameraView = false;
        };

        // Harvest unrendered LLVolumeFace geometry ONLY on cold startup frames when spatial groups have not yet
        // populated the scene (never over open ocean where VisibleGroups is empty/sparse by design).
        needFallbackGeometryHarvest =
            (!hasAnyPipelineVisibleGroups && renderMapDrawsEmitted == 0u && !sortedObjects.empty());
        if (step2bVisibilitySample)
        {
            step2bVisibilitySample->rawVolumeFallback = needFallbackGeometryHarvest;
        }

        static thread_local std::vector<CandidateInput> candidates;
        candidates.clear();
        const std::size_t candidateLimit = std::min<std::size_t>(
            sortedObjects.size(),
            2048u);
        const std::size_t pickScanLimit = std::min<std::size_t>(
            sortedObjects.size(),
            kMaxPickableRecordsPerFrame);
        for (std::size_t idx = 0u; idx < pickScanLimit && recorded.size() < kMaxPickableRecordsPerFrame; ++idx)
        {
            tryPushPickableObjectRecord(sortedObjects[idx].obj);
        }
        if (!needFallbackGeometryHarvest)
        {
            if (candidates.capacity() > 0u)
            {
                std::vector<CandidateInput>().swap(candidates);
            }
        }
        else
        {
            candidates.reserve(candidateLimit);
        }

        for (std::size_t idx = 0u; needFallbackGeometryHarvest && idx < candidateLimit; ++idx)
        {
            LLViewerObject* obj = sortedObjects[idx].obj;
            if (!obj || obj->isDead()) continue;
            const LLVector3& p = sortedObjects[idx].worldPos;
            const LLQuaternion& q = sortedObjects[idx].worldRot;
            const LLVector3 s = obj->getScale();

            CandidateInput ci{};
            ci.drawId = static_cast<U32>(obj->getLocalID());
            ci.objKey64 = makeObjKey64(obj);
            ci.pcode = obj->getPCode();
            ci.isAvatar = obj->isAvatar();
            ci.alreadyRendered = !needFallbackGeometryHarvest || isObjKey64Rendered(ci.objKey64);
            ci.pos = {p.mV[0], p.mV[1], p.mV[2]};
            ci.quat = {q.mQ[0], q.mQ[1], q.mQ[2], q.mQ[3]};
            ci.scale = {s.mV[0], s.mV[1], s.mV[2]};

            if (ci.alreadyRendered)
            {
                candidates.push_back(std::move(ci));
                continue;
            }

            if (ci.isAvatar)
            {
                ci.primaryTextureSlot = resolveWorldTextureSrvSlot(obj->getTEImage(0), 0u);
            }
            else if (ci.pcode == LLViewerObject::LL_VO_SURFACE_PATCH)
            {
                LLFace* tFace = (obj->mDrawable.notNull() && !obj->mDrawable->isDead() &&
                                 obj->mDrawable->getNumFaces() > 0)
                    ? obj->mDrawable->getFace(0)
                    : nullptr;
                LLVertexBuffer* vb = (tFace && tFace->getGeomCount() >= 3 && tFace->getIndicesCount() >= 3)
                    ? tFace->getVertexBuffer()
                    : nullptr;
                if (vb && isVbRangeRendered(vb, tFace->getGeomStart()))
                {
                    ci.alreadyRendered = true;
                }
                else if (vb && vb->hasDataType(LLVertexBuffer::TYPE_VERTEX) &&
                    vb->getIndicesType() == GL_UNSIGNED_SHORT && vb->getIndicesStride() == 2 &&
                    vb->getMappedData() && vb->getMappedIndices())
                {
                    const U32 geomStart = tFace->getGeomStart();
                    const U32 geomCount = std::min<U32>(tFace->getGeomCount(), 4096u);
                    const U32 idxStart = static_cast<U32>(std::max<S32>(0, tFace->getIndicesStart()));
                    const U32 idxCount = std::min<U32>((tFace->getIndicesCount() / 3u) * 3u, 16384u);
                    if (geomCount >= 3u && idxCount >= 3u &&
                        static_cast<std::size_t>(geomStart) + static_cast<std::size_t>(geomCount) <= static_cast<std::size_t>(vb->getNumVerts()) &&
                        static_cast<std::size_t>(idxStart) + static_cast<std::size_t>(idxCount) <= static_cast<std::size_t>(vb->getNumIndices()))
                    {
                        ci.terrainVbHold = vb;
                        ci.terrainPosBase = reinterpret_cast<const LLVector4a*>(
                            vb->getMappedData() + vb->getOffset(LLVertexBuffer::TYPE_VERTEX));
                        ci.terrainNormBase = vb->hasDataType(LLVertexBuffer::TYPE_NORMAL)
                            ? reinterpret_cast<const LLVector4a*>(vb->getMappedData() + vb->getOffset(LLVertexBuffer::TYPE_NORMAL))
                            : nullptr;
                        ci.terrainUvBase = vb->hasDataType(LLVertexBuffer::TYPE_TEXCOORD0)
                            ? reinterpret_cast<const LLVector2*>(vb->getMappedData() + vb->getOffset(LLVertexBuffer::TYPE_TEXCOORD0))
                            : nullptr;
                        ci.terrainIdxBase = reinterpret_cast<const U16*>(vb->getMappedIndices());
                        ci.terrainGeomStart = geomStart;
                        ci.terrainGeomCount = geomCount;
                        ci.terrainIdxStart = idxStart;
                        ci.terrainIdxCount = idxCount;
                        ci.primaryTextureSlot = resolveWorldTextureSrvSlot(
                            tFace ? tFace->getTexture() : obj->getTEImage(0),
                            1u);
                    }
                }
            }
            else if (ci.pcode == LL_PCODE_VOLUME)
            {
                LLVOVolume* vovol = static_cast<LLVOVolume*>(obj);
                LLVolume* vol = obj->getVolume();
                const bool isRiggedVolume = vovol && vovol->isRiggedMesh();
                // The raw volume fallback builds its transform from absolute scale.
                const bool hasPositiveScale = std::all_of(ci.scale.begin(), ci.scale.end(),
                    [](float axis) { return std::isfinite(axis) && axis > 0.0f; });
                const bool isNearbyStaticMesh =
                    vovol != nullptr &&
                    vovol->isMesh() &&
                    !isRiggedVolume &&
                    !obj->isAttachment() &&
                    !vovol->isAnimatedObject() &&
                    sortedObjects[idx].distSq <= (256.0f * 256.0f);
                const bool isMeshLodLoaded =
                    vol != nullptr &&
                    vol->isMeshAssetLoaded();
                if (vol)
                {
                    ci.volumeHold = vol;
                    const LLMatrix4a* objSkinPalette = nullptr;
                    U32 objSkinPaletteCount = 0u;
                    if (isRiggedVolume)
                    {
                        LLVOAvatar* av = vovol->getAvatar();
                        if (!av || av->isDead() || !av->isSelf())
                        {
                            continue;
                        }
                        if (!sBakeRedirect.active &&
                            isSelfDrawInfoHiddenInMouselook(nullptr, static_cast<U32>(obj->getLocalID())))
                        {
                            if (!retainMouselookHiddenSelfDraws)
                            {
                                continue;
                            }
                            ci.hideInMainCameraView = true;
                        }
                        ci.riggedAvatarId = static_cast<U32>(av->getLocalID());
                        LLVector3 avRootWorld = av->getRenderPosition();
                        if (!std::isfinite(avRootWorld.mV[0]) ||
                            !std::isfinite(avRootWorld.mV[1]) ||
                            !std::isfinite(avRootWorld.mV[2]))
                        {
                            avRootWorld = av->getPositionAgent();
                        }
                        if (std::isfinite(avRootWorld.mV[0]) &&
                            std::isfinite(avRootWorld.mV[1]) &&
                            std::isfinite(avRootWorld.mV[2]))
                        {
                            ci.riggedSortAnchorCamRel[0] = avRootWorld.mV[0] - camOriginArr[0];
                            ci.riggedSortAnchorCamRel[1] = avRootWorld.mV[1] - camOriginArr[1];
                            ci.riggedSortAnchorCamRel[2] = avRootWorld.mV[2] - camOriginArr[2];
                            ci.hasRiggedSortAnchor = true;
                        }
                        if (sPerAvatarCpuRiggedVerts.get(av) < kMaxEmergencyCpuSkinnedVertsPerFrame &&
                            totalRiggedVertsSkinned < kMaxEmergencyCpuSkinnedVertsPerFrame)
                        {
                            const LLMeshSkinInfo* skinInfo = (obj->mDrawable.notNull() && obj->mDrawable->getNumFaces() > 0 && obj->mDrawable->getFace(0))
                                ? obj->mDrawable->getFace(0)->mSkinInfo.get()
                                : nullptr;
                            if (!skinInfo)
                            {
                                skinInfo = vovol->getSkinInfo();
                            }
                            if (skinInfo)
                            {
                                const auto& palette = av->updateSkinInfoCanonicalMatrixPalette(skinInfo);
                                if (!palette.empty())
                                {
                                    objSkinPalette = palette.data();
                                    objSkinPaletteCount = static_cast<U32>(palette.size());
                                }
                            }
                        }
                        if (!objSkinPalette || objSkinPaletteCount == 0u)
                        {
                            continue;
                        }
                    }

                    bool anyFaceAlreadyRendered = false;
                    const S32 numFaces = std::min<S32>(vol->getNumVolumeFaces(), 16);
                    for (S32 fIdx = 0; fIdx < numFaces && ci.volumeFaceCount < 16u; ++fIdx)
                    {
                        LLFace* dFace = (obj->mDrawable.notNull() && !obj->mDrawable->isDead() &&
                                         fIdx < obj->mDrawable->getNumFaces())
                            ? obj->mDrawable->getFace(fIdx)
                            : nullptr;
                        if (dFace && dFace->getVertexBuffer() &&
                            isVbRangeRendered(
                                dFace->getVertexBuffer(),
                                dFace->getGeomStart(),
                                dFace->getGeomStart() + std::max<U32>(1u, dFace->getGeomCount()) - 1u))
                        {
                            anyFaceAlreadyRendered = true;
                            continue;
                        }

                        // Most of these are hidden on purpose, and those are not opened.
                        const LLVolumeFace& vface = vol->peekVolumeFace(fIdx);
                        if ((!vface.isPacked() && (!vface.mPositions || !vface.mIndices)) ||
                             vface.mNumVertices <= 0 || vface.mNumVertices > 65536 ||
                             vface.mNumIndices < 3 || vface.mNumIndices > 196608)
                        {
                            continue;
                        }
                        const LLTextureEntry* te = obj->getTE(static_cast<U8>(fIdx));
                        const LLGLTFMaterial* rawTeGltfMat = te ? te->getGLTFRenderMaterial() : nullptr;
                        const LLGLTFMaterial* rawTeBaseGltf = te ? te->getGLTFMaterial() : nullptr;
                        const LLGLTFMaterial* teGltfMat = sanitizeLiveGltfMat(rawTeGltfMat);
                        const LLGLTFMaterial* teBaseGltfLive = sanitizeLiveGltfMat(rawTeBaseGltf);
                        const bool isFailedTeGltf =
                            (rawTeGltfMat != nullptr && teGltfMat == nullptr) ||
                            (rawTeGltfMat == nullptr && rawTeBaseGltf != nullptr && teBaseGltfLive == nullptr);
                        const bool hasPbrMaterial =
                            !isFailedTeGltf &&
                            te && (teGltfMat != nullptr || teBaseGltfLive != nullptr);
                        if (teGltfMat &&
                            teGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND &&
                            teGltfMat->mBaseColor.mV[3] < 0.004f)
                        {
                            anyFaceAlreadyRendered = true;
                            continue;
                        }
                        LLColor4 teCol = hasPbrMaterial
                            ? (teGltfMat ? teGltfMat->mBaseColor : LLColor4::white)
                            : (te ? te->getColor() : LLColor4(0.82f, 0.80f, 0.76f, 1.0f));
                        if (hasPbrMaterial &&
                            (!teGltfMat || teGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE))
                        {
                            teCol.mV[3] = 1.0f;
                        }
                        const bool authoredPbrMask = pbrAuthoredMaskTrialEnabled() && teGltfMat &&
                            teGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK;
                        if (!authoredPbrMask && teCol.mV[3] < 0.004f)
                        {
                            anyFaceAlreadyRendered = true;
                            continue;
                        }
                        const U8 shiny = (!hasPbrMaterial && te) ? te->getShiny() : 0u;

                        CandidateVolumeFaceSlice slice{};
                        vface.open();
                        slice.positions = vface.mPositions;
                        slice.normals = vface.mNormals;
                        slice.texCoords = vface.mTexCoords;
                        slice.weights = vface.mWeights;
                        slice.indices = vface.mIndices;
                        slice.numVertices = vface.mNumVertices;
                        slice.numIndices = vface.mNumIndices;
                        slice.skinPalette = objSkinPalette;
                        slice.skinPaletteCount = objSkinPaletteCount;
                        if (objSkinPalette != nullptr || isRiggedVolume)
                        {
                            slice.materialFlags |= 128u;
                        }
                        slice.isAttachment = (obj->isAttachment() && !obj->isHUDAttachment());
                        slice.baseColor = {teCol.mV[0], teCol.mV[1], teCol.mV[2], teCol.mV[3]};
                        slice.rgba = {255u, 255u, 255u, 255u};
                        slice.scaleS = teGltfMat
                            ? teGltfMat->mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].mScale.mV[0]
                            : (te ? te->getScaleS() : 1.0f);
                        slice.scaleT = teGltfMat
                            ? teGltfMat->mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].mScale.mV[1]
                            : (te ? te->getScaleT() : 1.0f);
                        slice.offsetS = teGltfMat
                            ? teGltfMat->mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].mOffset.mV[0]
                            : (te ? te->getOffsetS() : 0.0f);
                        slice.offsetT = teGltfMat
                            ? teGltfMat->mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].mOffset.mV[1]
                            : (te ? te->getOffsetT() : 0.0f);
                        if (dFace && dFace->mTextureMatrix)
                        {
                            if (LLVertexBuffer* dFaceVb = dFace->getVertexBuffer())
                            {
                                firedodoPinVboPreventColdCpuEviction(dFaceVb);
                                if (firedodoIsVboColdCpuEvicted(dFaceVb) &&
                                    obj->mDrawable.notNull() && !obj->mDrawable->isDead())
                                {
                                    gPipeline.markRebuild(obj->mDrawable, LLDrawable::REBUILD_TCOORD);
                                }
                            }
                            const F32* dFaceTexMat = &dFace->mTextureMatrix->mMatrix[0][0];
                            slice.texMatrix2x3 = extractGpuTexMatrix2x3(
                                dFaceTexMat,
                                false,
                                1.0f,
                                1.0f,
                                0.0f,
                                0.0f,
                                0.0f);
                            slice.hasTexMatrix2x3 = !firedodoIsIdentityTexMatrix2x3(slice.texMatrix2x3);
                            if (slice.hasTexMatrix2x3)
                            {
                                slice.materialFlags |= kMatFlagHasTexMatrix2x3 | kPbrAuthoredTextureAnimation;
                            }
                        }
                        const LLMaterial* teMat = (!hasPbrMaterial && te) ? te->getMaterialParams().get() : nullptr;
                        if (teGltfMat)
                        {
                            slice.roughness = std::clamp(teGltfMat->mRoughnessFactor, 0.0f, 1.0f);
                            slice.metallic = std::clamp(teGltfMat->mMetallicFactor, 0.0f, 1.0f);
                        }
                        else
                        {
                            static constexpr float kStep2bShinyToEnv[4] = {0.0f, 0.25f, 0.50f, 0.75f};
                            const float step2bShinySpec = kStep2bShinyToEnv[std::min<U8>(shiny, static_cast<U8>(3u))];
                            float step2bLegGloss = step2bShinySpec;
                            float step2bLegEnv = step2bShinySpec;
                            if (teMat != nullptr && teMat->getSpecularID().notNull())
                            {
                                step2bLegGloss = std::clamp(static_cast<float>(teMat->getSpecularLightExponent()) * (1.0f / 255.0f), 0.0f, 1.0f);
                                step2bLegEnv = std::clamp(static_cast<float>(teMat->getEnvironmentIntensity()) * (1.0f / 255.0f), 0.0f, 1.0f);
                                const LLColor4U& spCol = teMat->getSpecularLightColor();
                                slice.pbrEmissiveRgb = {
                                    static_cast<float>(spCol.mV[0]) * (1.0f / 255.0f),
                                    static_cast<float>(spCol.mV[1]) * (1.0f / 255.0f),
                                    static_cast<float>(spCol.mV[2]) * (1.0f / 255.0f),
                                    -1.0f};
                            }
                            else
                            {
                                slice.pbrEmissiveRgb = {step2bShinySpec, step2bShinySpec, step2bShinySpec, -1.0f};
                            }
                            slice.roughness = std::clamp(1.0f - step2bLegGloss, 0.0f, 1.0f);
                            slice.metallic = std::clamp(step2bLegEnv, 0.0f, 1.0f);
                        }
                        static LLCachedControl<bool> step2bRenderGlowCtrl(gSavedSettings, "RenderGlow", true);
                        const bool step2bGlowFeatureEnabled =
                            static_cast<bool>(step2bRenderGlowCtrl) && LLPipeline::sRenderGlow;
                        const float step2bGlow01 =
                            (step2bGlowFeatureEnabled && te != nullptr && std::isfinite(te->getGlow()))
                                ? std::clamp(te->getGlow(), 0.0f, 1.0f)
                                : 0.0f;
                        const bool step2bHasGlow = (step2bGlow01 > 1e-4f);
                        const float step2bHdrGlowEmissive = step2bHasGlow
                            ? (step2bGlow01 * (1.20f + step2bGlow01 * 1.80f))
                            : 0.0f;
                        if (teGltfMat)
                        {
                            const float em0 = std::isfinite(teGltfMat->mEmissiveColor.mV[0]) ? std::clamp(teGltfMat->mEmissiveColor.mV[0], 0.0f, 64.0f) : 0.0f;
                            const float em1 = std::isfinite(teGltfMat->mEmissiveColor.mV[1]) ? std::clamp(teGltfMat->mEmissiveColor.mV[1], 0.0f, 64.0f) : 0.0f;
                            const float em2 = std::isfinite(teGltfMat->mEmissiveColor.mV[2]) ? std::clamp(teGltfMat->mEmissiveColor.mV[2], 0.0f, 64.0f) : 0.0f;
                            const auto* fetchedEmGltf = dynamic_cast<const LLFetchedGLTFMaterial*>(teGltfMat);
                            const bool hasEmTex = (fetchedEmGltf && fetchedEmGltf->mEmissiveTexture.notNull()) ||
                                teGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull();
                            slice.emissive = std::max({em0, em1, em2});
                            if (slice.emissive > 0.0f || hasEmTex)
                            {
                                slice.pbrEmissiveRgb = {em0, em1, em2, hasEmTex ? 2.0f : 1.0f};
                                if (step2bHasGlow)
                                {
                                    slice.emissive = std::max(slice.emissive, step2bHdrGlowEmissive);
                                    slice.materialFlags |= 1024u;
                                }
                            }
                            else if (step2bHasGlow)
                            {
                                const auto& bc = teGltfMat->mBaseColor.mV;
                                const bool hasBaseTex =
                                    (fetchedEmGltf && fetchedEmGltf->mBaseColorTexture.notNull()) ||
                                    teGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].notNull();
                                const float br = std::isfinite(bc[0]) ? std::clamp(bc[0], 0.08f, 4.0f) : 1.0f;
                                const float bg = std::isfinite(bc[1]) ? std::clamp(bc[1], 0.08f, 4.0f) : 1.0f;
                                const float bb = std::isfinite(bc[2]) ? std::clamp(bc[2], 0.08f, 4.0f) : 1.0f;
                                slice.emissive = step2bHdrGlowEmissive;
                                slice.pbrEmissiveRgb = {
                                    br * step2bHdrGlowEmissive,
                                    bg * step2bHdrGlowEmissive,
                                    bb * step2bHdrGlowEmissive,
                                    hasBaseTex ? 3.0f : 4.0f};
                            }
                        }
                        else
                        {
                            if (!hasPbrMaterial && te && te->getFullbright())
                            {
                                // Wildfire R158: Preserve Fullbright+Glow additively above 0.55f on Step 2b volumes too.
                                slice.emissive = step2bHasGlow ? (0.55f + step2bHdrGlowEmissive) : 0.55f;
                                slice.materialFlags |= kSceneMatFlagUnlitFullbright;
                            }
                            else if (step2bHasGlow)
                            {
                                slice.emissive = step2bHdrGlowEmissive;
                                slice.materialFlags |= 1024u;
                            }
                            else
                            {
                                slice.emissive = 0.0f;
                            }
                        }
                        const bool isStep2bAvatarAtt = (objSkinPalette != nullptr || isRiggedVolume || obj->isAttachment());
                        const bool hasExplicitStep2bMask =
                            (teMat != nullptr && teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_MASK);
                        const bool hasExplicitStep2bBlend =
                            (teMat != nullptr && teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND);
                        if (!hasPbrMaterial &&
                            (hasExplicitStep2bBlend ||
                             teCol.mV[3] < 0.99f ||
                             (dFace && dFace->getPoolType() == LLDrawPool::POOL_ALPHA) ||
                             (isStep2bAvatarAtt && !hasExplicitStep2bMask && dFace &&
                              (dFace->getPoolType() == LLDrawPool::POOL_ALPHA_MASK ||
                               dFace->getPoolType() == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK ||
                               dFace->canRenderAsMask()))))
                        {
                            slice.pipelineKind = 2u;
                            slice.alphaCutoff = 0.01f;
                        }
                        else if (!hasPbrMaterial &&
                                 !hasExplicitStep2bBlend &&
                                 (hasExplicitStep2bMask ||
                                  (!isStep2bAvatarAtt && dFace &&
                                   (dFace->getPoolType() == LLDrawPool::POOL_ALPHA_MASK ||
                                    dFace->getPoolType() == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK ||
                                    dFace->canRenderAsMask()))))
                        {
                            slice.pipelineKind = 1u;
                            slice.alphaCutoff = 0.20f;
                            if (teMat && teMat->getAlphaMaskCutoff() > 0u)
                            {
                                slice.alphaCutoff = std::clamp(
                                    static_cast<float>(teMat->getAlphaMaskCutoff()) * (1.0f / 255.0f),
                                    0.02f,
                                    0.99f);
                            }
                        }
                        if (teMat &&
                            (teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_NONE ||
                             teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE) &&
                            teCol.mV[3] >= 0.99f)
                        {
                            slice.pipelineKind = 0u;
                            slice.alphaCutoff = 0.0f;
                            if (teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE)
                            {
                                slice.materialFlags |= 1024u;
                                if (!step2bHasGlow)
                                {
                                    slice.emissive = -1.0f;
                                }
                                else if (!(te && te->getFullbright()))
                                {
                                    slice.emissive = -(1.0f + step2bHdrGlowEmissive);
                                }
                            }
                        }
                        if (teGltfMat)
                        {
                            if (teGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
                            {
                                slice.pipelineKind = 1u;
                                slice.alphaCutoff = authoredPbrMask ? teGltfMat->mAlphaCutoff
                                    : std::clamp(teGltfMat->mAlphaCutoff, 0.02f, 0.99f);
                                if (authoredPbrMask) slice.materialFlags |= kPbrAuthoredMask;
                            }
                            else if (teGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND)
                            {
                                slice.pipelineKind = 2u;
                                slice.alphaCutoff = 0.01f;
                                if (vovol && !isRiggedVolume && hasPositiveScale && !teGltfMat->mDoubleSided)
                                    slice.materialFlags |= kPbrSingleSidedBlend;
                            }
                            else if (teGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE && teCol.mV[3] >= 0.99f)
                            {
                                slice.pipelineKind = 0u;
                                slice.alphaCutoff = 0.0f;
                            }
                        }

                        LLViewerTexture* faceTex = nullptr;
                        if (hasPbrMaterial)
                        {
                            if (dFace)
                            {
                                faceTex = dFace->getTexture(LLRender::BASECOLOR_MAP);
                            }
                            if (!faceTex)
                            {
                                if (auto* fetchedGltf = dynamic_cast<const LLFetchedGLTFMaterial*>(teGltfMat))
                                {
                                    faceTex = fetchedGltf->mBaseColorTexture.get();
                                }
                                if (!faceTex && teGltfMat)
                                {
                                    const LLUUID& baseColId = teGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR];
                                    if (baseColId.notNull() &&
                                        LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(baseColId))
                                    {
                                        LLVOAvatar* bomAv = vovol ? vovol->getAvatar() : obj->getAvatar();
                                        if (bomAv && !bomAv->isDead())
                                        {
                                            const auto bakedIdx =
                                                LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(baseColId);
                                            if (bakedIdx != LLAvatarAppearanceDefines::TEX_NUM_INDICES)
                                            {
                                                faceTex = bomAv->getBakedTexture(bakedIdx);
                                            }
                                        }
                                        if (!faceTex)
                                        {
                                            faceTex = obj->getBakedTextureForMagicId(baseColId);
                                        }
                                    }
                                }
                            }
                        }
                        else
                        {
                            faceTex = obj->getTEImage(static_cast<U8>(fIdx));
                            if (dFace && dFace->getTexture())
                            {
                                faceTex = dFace->getTexture();
                            }
                        }
                        const U32 sliceFallbackSlot = (hasPbrMaterial && faceTex == nullptr) ? 0u : 2u;
                        const bool sliceNeedsAlpha = (slice.pipelineKind == 1u || slice.pipelineKind == 2u);
                        if ((objSkinPalette != nullptr || isStep2bAvatarAtt) && faceTex != nullptr)
                        {
                            firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(worldTextureKeyForTex(faceTex));
                        }
                        slice.textureSlot = resolveWorldTextureSrvSlot(
                            faceTex,
                            sliceFallbackSlot,
                            objSkinPalette != nullptr || hasPbrMaterial,
                            hasPbrMaterial ? nativePbrTextureGoalDim(objSkinPalette != nullptr) : 0u,
                            false,
                            sliceNeedsAlpha);
                        if (faceTex != nullptr && sliceNeedsAlpha)
                        {
                            markAndBoostVisibleAlphaOrMaskTex(faceTex, 0u, slice.textureSlot);
                        }
                        if (faceTex != nullptr &&
                            (slice.textureSlot == 2u || slice.textureSlot == 0u) &&
                            (slice.pipelineKind == 1u || (slice.pipelineKind == 2u && objSkinPalette == nullptr)))
                        {
                            continue;
                        }
                        if (hasPbrMaterial && teGltfMat)
                        {
                            slice.materialFlags |= 32u;
                            if (teGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_OCCLUSION].notNull())
                            {
                                slice.materialFlags |= 64u;
                            }
                            LLViewerTexture* normTex = dFace ? dFace->getTexture(LLRender::NORMAL_MAP) : nullptr;
                            LLViewerTexture* ormTex = dFace ? dFace->getTexture(LLRender::METALLIC_ROUGHNESS_MAP) : nullptr;
                            LLViewerTexture* emTex = dFace ? dFace->getTexture(LLRender::EMISSIVE_MAP) : nullptr;
                            const auto* fetchedGltf = dynamic_cast<const LLFetchedGLTFMaterial*>(teGltfMat);
                            if (fetchedGltf)
                            {
                                if (!normTex) normTex = fetchedGltf->mNormalTexture.get();
                                if (!ormTex) ormTex = fetchedGltf->mMetallicRoughnessTexture.get();
                                if (!emTex) emTex = fetchedGltf->mEmissiveTexture.get();
                            }
                            if (normTex)
                            {
                                slice.normalTextureSlot = resolveWorldTextureSrvSlot(normTex, 0u, objSkinPalette != nullptr, 0u, true);
                                if (slice.normalTextureSlot != 0u) slice.materialFlags |= 1u;
                            }
                            const LLUUID& ormId = teGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS];
                            const auto* fetchedOrm =
                                (ormTex && (ormTex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                                            ormTex->getType() == LLViewerTexture::LOD_TEXTURE))
                                    ? static_cast<const LLViewerFetchedTexture*>(ormTex)
                                    : nullptr;
                            const bool ormMissing =
                                (fetchedOrm && fetchedOrm->isMissingAsset()) ||
                                (fetchedGltf && fetchedGltf->mMetallicRoughnessTexture.notNull() &&
                                 fetchedGltf->mMetallicRoughnessTexture->isMissingAsset());
                            if (ormTex && !ormMissing)
                            {
                                const U64 ormKey = worldTextureKeyForTex(ormTex);
                                firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(ormKey);
                                firedodo_d3d12_cutover::noteWorldTexLinearData(ormKey);
                                slice.ormTextureSlot = resolveWorldTextureSrvSlot(ormTex, 0u, objSkinPalette != nullptr);
                                if (slice.ormTextureSlot != 0u) slice.materialFlags |= 2u;
                            }
                            if ((ormId.notNull() || ormTex != nullptr) && !ormMissing && (slice.materialFlags & 2u) == 0u)
                            {
                                slice.materialFlags |= 4096u;
                            }
                            if (emTex)
                            {
                                slice.emissiveTextureSlot = resolveWorldTextureSrvSlot(emTex, 0u, objSkinPalette != nullptr);
                                if (slice.emissiveTextureSlot != 0u) slice.materialFlags |= 4u;
                            }
                        }
                        else if (dFace)
                        {
                            if (LLViewerTexture* normTex = dFace->getTexture(LLRender::NORMAL_MAP))
                            {
                                firedodo_d3d12_cutover::noteWorldTexLinearData(worldTextureKeyForTex(normTex));
                                if ((teMat != nullptr && teMat->getSpecularID().notNull()) ||
                                    shiny != 0u ||
                                    objSkinPalette != nullptr)
                                {
                                    firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(worldTextureKeyForTex(normTex));
                                }
                                slice.normalTextureSlot = resolveWorldTextureSrvSlot(normTex, 0u, objSkinPalette != nullptr, 0u, false);
                                if (slice.normalTextureSlot != 0u) slice.materialFlags |= 1u;
                            }
                            if (LLViewerTexture* specTex = dFace->getTexture(LLRender::SPECULAR_MAP))
                            {
                                const U64 specKey = worldTextureKeyForTex(specTex);
                                firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(specKey);
                                firedodo_d3d12_cutover::noteWorldTexLinearData(specKey);
                                slice.ormTextureSlot = resolveWorldTextureSrvSlot(specTex, 0u, objSkinPalette != nullptr);
                                if (slice.ormTextureSlot != 0u) slice.materialFlags |= 8u;
                            }
                        }
                        const bool allowSliceAutoMaskMode =
                            teGltfMat == nullptr &&
                            (teMat == nullptr ||
                             (teMat->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_NONE &&
                              teMat->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
                              teMat->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_BLEND));
                        const bool canAutoPromoteSliceMask =
                            isStep2bAvatarAtt &&
                            allowSliceAutoMaskMode;
                        const bool hasExplicitSliceBlinnBlend =
                            teGltfMat == nullptr &&
                            teMat != nullptr &&
                            teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND;
                        const bool canPromoteSliceBlinnAlpha =
                            teGltfMat == nullptr &&
                            (teMat == nullptr || hasExplicitSliceBlinnBlend);
                        const bool isStep2bBomBodyMaskTex = [&]() noexcept -> bool {
                            if (!isStep2bAvatarAtt || !faceTex) return false;
                            auto isBodyBakeUuid = [](const LLUUID& tid) noexcept -> bool {
                                if (!tid.notNull() ||
                                    !LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(tid))
                                {
                                    return false;
                                }
                                const auto bi =
                                    LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(tid);
                                return bi != LLAvatarAppearanceDefines::BAKED_HAIR &&
                                       bi != LLAvatarAppearanceDefines::BAKED_AUX1 &&
                                       bi != LLAvatarAppearanceDefines::BAKED_AUX2 &&
                                       bi != LLAvatarAppearanceDefines::BAKED_AUX3;
                            };
                            if (isBodyBakeUuid(faceTex->getID()) || (te != nullptr && isBodyBakeUuid(te->getID())))
                            {
                                return true;
                            }
                            LLVOAvatar* bomAv = vovol ? vovol->getAvatar() : obj->getAvatar();
                            if (bomAv && !bomAv->isDead())
                            {
                                static constexpr LLAvatarAppearanceDefines::EBakedTextureIndex kBodyBakes[] = {
                                    LLAvatarAppearanceDefines::BAKED_HEAD,
                                    LLAvatarAppearanceDefines::BAKED_UPPER,
                                    LLAvatarAppearanceDefines::BAKED_LOWER,
                                    LLAvatarAppearanceDefines::BAKED_EYES,
                                    LLAvatarAppearanceDefines::BAKED_SKIRT,
                                    LLAvatarAppearanceDefines::BAKED_LEFT_ARM,
                                    LLAvatarAppearanceDefines::BAKED_LEFT_LEG,
                                };
                                for (const auto bi : kBodyBakes)
                                {
                                    const LLViewerTexture* bt = bomAv->getBakedTexture(static_cast<U8>(bi));
                                    if (bt != nullptr && (bt == faceTex || (faceTex->getID().notNull() && bt->getID() == faceTex->getID())))
                                    {
                                        return true;
                                    }
                                }
                            }
                            return false;
                        }();
                        const bool isStep2bCoreSolidBomBodyTex = [&]() noexcept -> bool {
                            if (!isStep2bBomBodyMaskTex || !faceTex) return false;
                            auto isCoreBakeUuid = [](const LLUUID& tid) noexcept -> bool {
                                if (!tid.notNull() ||
                                    !LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(tid))
                                {
                                    return false;
                                }
                                const auto bi =
                                    LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(tid);
                                return bi == LLAvatarAppearanceDefines::BAKED_HEAD ||
                                       bi == LLAvatarAppearanceDefines::BAKED_UPPER ||
                                       bi == LLAvatarAppearanceDefines::BAKED_LOWER ||
                                       bi == LLAvatarAppearanceDefines::BAKED_EYES ||
                                       bi == LLAvatarAppearanceDefines::BAKED_SKIRT ||
                                       bi == LLAvatarAppearanceDefines::BAKED_LEFT_ARM ||
                                       bi == LLAvatarAppearanceDefines::BAKED_LEFT_LEG;
                            };
                            if (isCoreBakeUuid(faceTex->getID()) || (te != nullptr && isCoreBakeUuid(te->getID())))
                            {
                                return true;
                            }
                            LLVOAvatar* bomAv = vovol ? vovol->getAvatar() : obj->getAvatar();
                            if (bomAv && !bomAv->isDead())
                            {
                                static constexpr LLAvatarAppearanceDefines::EBakedTextureIndex kCoreBodyBakes[] = {
                                    LLAvatarAppearanceDefines::BAKED_HEAD,
                                    LLAvatarAppearanceDefines::BAKED_UPPER,
                                    LLAvatarAppearanceDefines::BAKED_LOWER,
                                    LLAvatarAppearanceDefines::BAKED_EYES,
                                    LLAvatarAppearanceDefines::BAKED_SKIRT,
                                    LLAvatarAppearanceDefines::BAKED_LEFT_ARM,
                                    LLAvatarAppearanceDefines::BAKED_LEFT_LEG,
                                };
                                for (const auto bi : kCoreBodyBakes)
                                {
                                    const LLViewerTexture* bt = bomAv->getBakedTexture(static_cast<U8>(bi));
                                    if (bt != nullptr && (bt == faceTex || (faceTex->getID().notNull() && bt->getID() == faceTex->getID())))
                                    {
                                        return true;
                                    }
                                }
                            }
                            return false;
                        }();
                        const bool canPromoteStep2bBomBodyMask =
                            isStep2bBomBodyMaskTex &&
                            teGltfMat == nullptr &&
                            slice.baseColor[3] >= 0.99f &&
                            (teMat == nullptr ||
                             (teMat->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_NONE &&
                              teMat->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
                              teMat->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_BLEND));
                        const bool isMaskedSliceTex = texSlotIsMasked(slice.textureSlot);
                        if ((slice.pipelineKind == 0u || slice.pipelineKind == 2u) &&
                            canPromoteStep2bBomBodyMask &&
                            (isMaskedSliceTex ||
                             (isStep2bCoreSolidBomBodyTex &&
                              slice.textureSlot > 2u &&
                              !texSlotIsFullyTransparent(slice.textureSlot) &&
                              texSlotHasAlphaChannel(slice.textureSlot, faceTex))))
                        {
                            slice.pipelineKind = 1u;
                            slice.alphaCutoff = (teMat && teMat->getAlphaMaskCutoff() > 0u)
                                ? std::clamp(static_cast<float>(teMat->getAlphaMaskCutoff()) * (1.0f / 255.0f), 0.02f, 0.99f)
                                : 0.5f;
                        }
                        else if (slice.pipelineKind == 2u &&
                                 canPromoteStep2bBomBodyMask &&
                                 slice.textureSlot > 2u &&
                                 !texSlotIsFullyTransparent(slice.textureSlot) &&
                                 !texSlotHasAlphaChannel(slice.textureSlot, faceTex))
                        {
                            slice.pipelineKind = 0u;
                            slice.alphaCutoff = 0.0f;
                        }
                        else if (slice.pipelineKind == 0u)
                        {
                            if (isMaskedSliceTex)
                            {
                                if (canAutoPromoteSliceMask)
                                {
                                    slice.pipelineKind = 2u;
                                    slice.alphaCutoff = 0.01f;
                                }
                                else if (!isStep2bAvatarAtt &&
                                         allowSliceAutoMaskMode &&
                                         ((dFace && (dFace->getPoolType() == LLDrawPool::POOL_ALPHA_MASK ||
                                                     dFace->getPoolType() == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK ||
                                                     dFace->canRenderAsMask())) ||
                                          te == nullptr ||
                                          te->getShiny() == 0u))
                                {
                                    slice.pipelineKind = 1u;
                                    slice.alphaCutoff = 0.5f;
                                }
                            }
                            else if (canPromoteSliceBlinnAlpha &&
                                     texSlotHasAlphaChannel(slice.textureSlot, faceTex) &&
                                     (isStep2bAvatarAtt ||
                                      hasExplicitSliceBlinnBlend ||
                                      te == nullptr ||
                                      te->getShiny() == 0u ||
                                      dFace == nullptr ||
                                      dFace->getPoolType() == LLDrawPool::POOL_ALPHA ||
                                      dFace->isInAlphaPool()))
                            {
                                slice.pipelineKind = 2u;
                                slice.alphaCutoff = 0.01f;
                            }
                        }
                        else if (objSkinPalette == nullptr && !isRiggedVolume &&
                                 slice.baseColor[3] >= 0.995f &&
                                 (teGltfMat == nullptr || teGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK) &&
                                 alphaDrawIsSolid(slice.pipelineKind, slice.alphaCutoff, slice.textureSlot, faceTex))
                        {
                            slice.pipelineKind = 0u;
                            slice.alphaCutoff = 0.0f;
                        }
                        if (faceTex != nullptr && slice.textureSlot == 2u && objSkinPalette != nullptr &&
                            (slice.pipelineKind == 1u || slice.pipelineKind == 2u))
                        {
                            slice.textureSlot = 0u;
                            slice.pipelineKind = 0u;
                            slice.alphaCutoff = 0.0f;
                        }
                        if (slice.textureSlot == 2u && slice.pipelineKind == 1u)
                        {
                            slice.pipelineKind = 0u;
                            slice.alphaCutoff = 0.0f;
                        }
                        if (slice.pipelineKind == 2u && slice.textureSlot == 2u)
                        {
                            if (objSkinPalette == nullptr && faceTex != nullptr)
                            {
                                markAndBoostVisibleAlphaOrMaskTex(faceTex, 0u, slice.textureSlot);
                                continue;
                            }
                            slice.baseColor[3] = std::min(slice.baseColor[3], 0.35f);
                        }
                        if (needFallbackGeometryHarvest &&
                            slice.skinPalette != nullptr &&
                            slice.skinPaletteCount > 0u &&
                            slice.weights != nullptr &&
                            slice.numVertices > 0)
                        {
                            const U32 cpuFallbackRigVerts = static_cast<U32>(slice.numVertices);
                            totalRiggedVertsSkinned += cpuFallbackRigVerts;
                            if (LLVOAvatar* fallbackAv = vovol ? vovol->getAvatar() : nullptr)
                            {
                                sPerAvatarCpuRiggedVerts.add(fallbackAv, cpuFallbackRigVerts);
                            }
                        }
                        ci.volumeFaces[ci.volumeFaceCount++] = slice;
                    }
                    if (ci.volumeFaceCount == 0u && anyFaceAlreadyRendered)
                    {
                        ci.alreadyRendered = true;
                    }
                }
                if (ci.volumeFaceCount == 0u && !ci.alreadyRendered && isNearbyStaticMesh && !isMeshLodLoaded)
                {
                    const LLMatrix4* step2cModelMat =
                        (obj->mDrawable.notNull() && !obj->mDrawable->isDead())
                            ? (obj->mDrawable->isState(LLDrawable::ANIMATED_CHILD)
                                   ? &obj->mDrawable->getWorldMatrix()
                                   : ((obj->mDrawable->isActive() || obj->isAttachment())
                                          ? &obj->mDrawable->getRenderMatrix()
                                          : (obj->mDrawable->getRegion() ? &obj->mDrawable->getRegion()->mRenderMatrix : nullptr)))
                            : nullptr;
                    const LLUUID curObjUuid = obj->getID();
                    if (replayCachedObjectSlices(ci.drawId, ci.objKey64, step2cModelMat, nullptr, &curObjUuid, obj->isAttachment()))
                    {
                        ci.alreadyRendered = true;
                    }
                }
            }

            candidates.push_back(std::move(ci));
        }


        if (!candidates.empty())
        {
            if (!needFallbackGeometryHarvest)
            {
                objectBuckets.clear();
            }
            else
            {
                objectBuckets.resize(candidates.size());
                for (auto& b : objectBuckets)
                {
                    b.verts.clear();
                    b.indices.clear();
                    b.draws.clear();
                }
                const CandidateInput* const candidatesData = candidates.data();
                PerObjectHarvestBucket* const objectBucketsData = objectBuckets.data();
                sD3D12MultiCoreWorkerCount = FiredodoD3D12MultiCorePool::instance().workerCount();
                FiredodoD3D12MultiCorePool::instance().parallelFor(
                    candidates.size(),
                    [&](std::size_t idx) {
                        const auto& c = candidatesData[idx];
                        if (c.alreadyRendered)
                        {
                            return;
                        }

                        auto& bucket = objectBucketsData[idx];
                        if (c.isAvatar)
                        {
                            // Fallback 6-part articulated GPU-skinned humanoid mesh when no live LLPolyMesh / rigged mesh buffers exist
                            struct AvatarPartSpec
                            {
                                float center[3];
                                float halfExt[3];
                                std::uint8_t rgba[4];
                                float weights[4]; // x=Pelvis/Legs, y=Spine/Torso, z=Head/Neck, w=Arms/Shoulders
                            };
                            static constexpr AvatarPartSpec kAvatarParts[6] = {
                                {{ 0.0f,  0.0f, -0.52f}, {0.18f, 0.12f, 0.42f}, { 52u,  62u,  88u, 255u}, {0.90f, 0.10f, 0.00f, 0.00f}}, // Legs/Pelvis
                                {{ 0.0f,  0.0f,  0.14f}, {0.21f, 0.13f, 0.36f}, { 72u, 132u, 198u, 255u}, {0.15f, 0.85f, 0.00f, 0.00f}}, // Torso/Spine
                                {{ 0.0f,  0.0f,  0.74f}, {0.13f, 0.13f, 0.15f}, {224u, 184u, 158u, 255u}, {0.00f, 0.15f, 0.85f, 0.00f}}, // Head/Neck
                                {{-0.29f, 0.0f,  0.14f}, {0.07f, 0.08f, 0.32f}, { 72u, 132u, 198u, 255u}, {0.00f, 0.20f, 0.00f, 0.80f}}, // Left Arm
                                {{ 0.29f, 0.0f,  0.14f}, {0.07f, 0.08f, 0.32f}, { 72u, 132u, 198u, 255u}, {0.00f, 0.20f, 0.00f, 0.80f}}, // Right Arm
                                {{ 0.0f,  0.04f, 0.84f}, {0.14f, 0.14f, 0.08f}, { 58u,  44u,  34u, 255u}, {0.00f, 0.05f, 0.95f, 0.00f}}, // Hair Crown
                            };
                            static constexpr float kUnitBoxNormals[6][3] = {
                                { 0.0f, -1.0f,  0.0f}, { 0.0f,  1.0f,  0.0f},
                                {-1.0f,  0.0f,  0.0f}, { 1.0f,  0.0f,  0.0f},
                                { 0.0f,  0.0f,  1.0f}, { 0.0f,  0.0f, -1.0f}};
                            static constexpr float kUnitBoxCorners[6][4][3] = {
                                {{-1.0f, -1.0f, -1.0f}, { 1.0f, -1.0f, -1.0f}, { 1.0f, -1.0f,  1.0f}, {-1.0f, -1.0f,  1.0f}},
                                {{ 1.0f,  1.0f, -1.0f}, {-1.0f,  1.0f, -1.0f}, {-1.0f,  1.0f,  1.0f}, { 1.0f,  1.0f,  1.0f}},
                                {{-1.0f,  1.0f, -1.0f}, {-1.0f, -1.0f, -1.0f}, {-1.0f, -1.0f,  1.0f}, {-1.0f,  1.0f,  1.0f}},
                                {{ 1.0f, -1.0f, -1.0f}, { 1.0f,  1.0f, -1.0f}, { 1.0f,  1.0f,  1.0f}, { 1.0f, -1.0f,  1.0f}},
                                {{-1.0f, -1.0f,  1.0f}, { 1.0f, -1.0f,  1.0f}, { 1.0f,  1.0f,  1.0f}, {-1.0f,  1.0f,  1.0f}},
                                {{-1.0f,  1.0f, -1.0f}, { 1.0f,  1.0f, -1.0f}, { 1.0f, -1.0f, -1.0f}, {-1.0f, -1.0f, -1.0f}}};
                            static constexpr float kFaceUvs[4][2] = {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}};

                            const S32 avBaseVert = static_cast<S32>(bucket.verts.size());
                            const U32 avFirstIdx = static_cast<U32>(bucket.indices.size());
                            for (U32 pi = 0u; pi < 6u; ++pi)
                            {
                                const auto& part = kAvatarParts[pi];
                                for (U32 fi = 0u; fi < 6u; ++fi)
                                {
                                    const U32 fBase = static_cast<U32>(bucket.verts.size()) - static_cast<U32>(avBaseVert);
                                    for (U32 vi = 0u; vi < 4u; ++vi)
                                    {
                                        D3D12NativeSceneVertex sv{};
                                        sv.position[0] = part.center[0] + kUnitBoxCorners[fi][vi][0] * part.halfExt[0];
                                        sv.position[1] = part.center[1] + kUnitBoxCorners[fi][vi][1] * part.halfExt[1];
                                        sv.position[2] = part.center[2] + kUnitBoxCorners[fi][vi][2] * part.halfExt[2];
                                        sv.normal[0] = kUnitBoxNormals[fi][0];
                                        sv.normal[1] = kUnitBoxNormals[fi][1];
                                        sv.normal[2] = kUnitBoxNormals[fi][2];
                                        sv.uv[0] = kFaceUvs[vi][0];
                                        sv.uv[1] = kFaceUvs[vi][1];
                                        sv.color[0] = part.rgba[0];
                                        sv.color[1] = part.rgba[1];
                                        sv.color[2] = part.rgba[2];
                                        sv.color[3] = part.rgba[3];
                                        bucket.verts.push_back(sv);
                                    }
                                    bucket.indices.push_back(fBase + 0u);
                                    bucket.indices.push_back(fBase + 1u);
                                    bucket.indices.push_back(fBase + 2u);
                                    bucket.indices.push_back(fBase + 0u);
                                    bucket.indices.push_back(fBase + 2u);
                                    bucket.indices.push_back(fBase + 3u);
                                }
                            }

                            const std::array<float, 3> avUnitScale = {1.0f, 1.0f, 1.0f};
                            D3D12NativeMeshDrawItem avDraw{};
                            avDraw.drawId = c.drawId;
                            avDraw.firstIndex = avFirstIdx;
                            avDraw.indexCount = static_cast<U32>(bucket.indices.size()) - avFirstIdx;
                            avDraw.baseVertex = avBaseVert;
                            avDraw.textureSlot = c.primaryTextureSlot;
                            avDraw.pipelineKind = 0u;
                            avDraw.worldMatrixCamRel = buildCameraRelativeWorldMatrix4x4(c.pos, c.quat, avUnitScale, camOriginArr);
                            avDraw.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
                            avDraw.materialParams = {0.48f, 0.06f, 0.0f, 1.0f};
                            bucket.draws.push_back(avDraw);
                            return;
                        }

                        if (c.pcode == LLViewerObject::LL_VO_SURFACE_PATCH &&
                            c.terrainPosBase && c.terrainIdxBase &&
                            c.terrainGeomCount >= 3u && c.terrainIdxCount >= 3u)
                        {
                            const U32 baseVert = static_cast<U32>(bucket.verts.size());
                            const U32 firstIdx = static_cast<U32>(bucket.indices.size());
                            bucket.verts.reserve(bucket.verts.size() + c.terrainGeomCount);
                            for (U32 vi = 0u; vi < c.terrainGeomCount; ++vi)
                            {
                                const F32* p = c.terrainPosBase[c.terrainGeomStart + vi].getF32ptr();
                                const F32* n = c.terrainNormBase ? c.terrainNormBase[c.terrainGeomStart + vi].getF32ptr() : nullptr;
                                D3D12NativeSceneVertex tv{};
                                tv.position[0] = p[0] - camOriginArr[0];
                                tv.position[1] = p[1] - camOriginArr[1];
                                tv.position[2] = p[2] - camOriginArr[2];
                                tv.normal[0] = (n && std::isfinite(n[0])) ? n[0] : 0.0f;
                                tv.normal[1] = (n && std::isfinite(n[1])) ? n[1] : 0.0f;
                                tv.normal[2] = (n && std::isfinite(n[2])) ? n[2] : 1.0f;
                                if (c.terrainUvBase)
                                {
                                    tv.uv[0] = c.terrainUvBase[c.terrainGeomStart + vi].mV[0];
                                    tv.uv[1] = c.terrainUvBase[c.terrainGeomStart + vi].mV[1];
                                }
                                else
                                {
                                    tv.uv[0] = p[0] * 0.125f;
                                    tv.uv[1] = p[1] * 0.125f;
                                }
                                tv.color[0] = 112u;
                                tv.color[1] = 148u;
                                tv.color[2] = 92u;
                                tv.color[3] = 255u;
                                bucket.verts.push_back(tv);
                            }
                            for (U32 ii = 0u; ii + 2u < c.terrainIdxCount; ii += 3u)
                            {
                                const U32 raw0 = c.terrainIdxBase[c.terrainIdxStart + ii];
                                const U32 raw1 = c.terrainIdxBase[c.terrainIdxStart + ii + 1u];
                                const U32 raw2 = c.terrainIdxBase[c.terrainIdxStart + ii + 2u];
                                const U32 i0 = (raw0 >= c.terrainGeomStart) ? (raw0 - c.terrainGeomStart) : raw0;
                                const U32 i1 = (raw1 >= c.terrainGeomStart) ? (raw1 - c.terrainGeomStart) : raw1;
                                const U32 i2 = (raw2 >= c.terrainGeomStart) ? (raw2 - c.terrainGeomStart) : raw2;
                                if (i0 < c.terrainGeomCount && i1 < c.terrainGeomCount && i2 < c.terrainGeomCount)
                                {
                                    bucket.indices.push_back(i0);
                                    bucket.indices.push_back(i1);
                                    bucket.indices.push_back(i2);
                                }
                            }
                            if (bucket.indices.size() >= firstIdx + 3u)
                            {
                                D3D12NativeMeshDrawItem tDraw{};
                                tDraw.drawId = c.drawId;
                                tDraw.firstIndex = firstIdx;
                                tDraw.indexCount = static_cast<U32>(bucket.indices.size()) - firstIdx;
                                tDraw.baseVertex = static_cast<S32>(baseVert);
                                tDraw.textureSlot = c.primaryTextureSlot;
                                tDraw.pipelineKind = 0u;
                                tDraw.worldMatrixCamRel = identityCamRelMatrix;
                                tDraw.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
                                tDraw.materialParams = {0.82f, 0.02f, 0.0f, 0.0f};
                                bucket.draws.push_back(tDraw);
                            }
                            return;
                        }

                        if (c.pcode == LL_PCODE_VOLUME)
                        {
                            const auto worldMatCamRel = buildCameraRelativeWorldMatrix4x4(c.pos, c.quat, c.scale, camOriginArr);
                            bool anyFaceAdded = false;
                            for (U32 fIdx = 0u; fIdx < c.volumeFaceCount; ++fIdx)
                            {
                                const auto& slice = c.volumeFaces[fIdx];
                                if (!slice.positions || !slice.indices || slice.numVertices <= 0 || slice.numIndices < 3)
                                {
                                    continue;
                                }

                                const bool isSkinnedSlice = (slice.skinPalette != nullptr && slice.skinPaletteCount > 0u && slice.weights != nullptr);
                                const U32 baseVert = static_cast<U32>(bucket.verts.size());
                                const U32 firstIdx = static_cast<U32>(bucket.indices.size());
                                bucket.verts.reserve(bucket.verts.size() + static_cast<std::size_t>(slice.numVertices));
                                bucket.indices.reserve(bucket.indices.size() + static_cast<std::size_t>(slice.numIndices));

                                const S32 maxJointIdx = isSkinnedSlice ? static_cast<S32>(slice.skinPaletteCount - 1u) : 0;
                                float minSkinVx = 1e30f, minSkinVy = 1e30f, minSkinVz = 1e30f;
                                float maxSkinVx = -1e30f, maxSkinVy = -1e30f, maxSkinVz = -1e30f;
                                for (S32 v = 0; v < slice.numVertices; ++v)
                                {
                                    const F32* posPtr = slice.positions[v].getF32ptr();
                                    const F32* normPtr = slice.normals ? slice.normals[v].getF32ptr() : nullptr;

                                    float vx = posPtr[0];
                                    float vy = posPtr[1];
                                    float vz = posPtr[2];
                                    float nx = normPtr ? normPtr[0] : 0.0f;
                                    float ny = normPtr ? normPtr[1] : 0.0f;
                                    float nz = normPtr ? normPtr[2] : 1.0f;

                                    if (!isSkinnedSlice && std::isfinite(vx) && std::isfinite(vy) && std::isfinite(vz))
                                    {
                                        minSkinVx = std::min(minSkinVx, vx);
                                        minSkinVy = std::min(minSkinVy, vy);
                                        minSkinVz = std::min(minSkinVz, vz);
                                        maxSkinVx = std::max(maxSkinVx, vx);
                                        maxSkinVy = std::max(maxSkinVy, vy);
                                        maxSkinVz = std::max(maxSkinVz, vz);
                                    }

                                    if (isSkinnedSlice)
                                    {
                                        const F32* w4 = slice.weights[v].getF32ptr();
                                        const S32 idx0 = llclamp(static_cast<S32>(w4[0]), 0, maxJointIdx);
                                        const S32 idx1 = llclamp(static_cast<S32>(w4[1]), 0, maxJointIdx);
                                        const S32 idx2 = llclamp(static_cast<S32>(w4[2]), 0, maxJointIdx);
                                        const S32 idx3 = llclamp(static_cast<S32>(w4[3]), 0, maxJointIdx);
                                        float f0 = std::max(0.0f, w4[0] - static_cast<float>(static_cast<S32>(w4[0])));
                                        float f1 = std::max(0.0f, w4[1] - static_cast<float>(static_cast<S32>(w4[1])));
                                        float f2 = std::max(0.0f, w4[2] - static_cast<float>(static_cast<S32>(w4[2])));
                                        float f3 = std::max(0.0f, w4[3] - static_cast<float>(static_cast<S32>(w4[3])));
                                        LLVector4a inPos;
                                        inPos.set(vx, vy, vz, 1.0f);
                                        LLVector4a outPos;
                                        LLVector4a inNorm;
                                        inNorm.set(nx, ny, nz, 0.0f);
                                        LLVector4a outNorm;
                                        if (f1 <= 1e-4f && f2 <= 1e-4f && f3 <= 1e-4f)
                                        {
                                            slice.skinPalette[idx0].affineTransform(inPos, outPos);
                                            slice.skinPalette[idx0].rotate(inNorm, outNorm);
                                        }
                                        else
                                        {
                                            const float wSum = f0 + f1 + f2 + f3;
                                            if (wSum > 1e-5f)
                                            {
                                                if (std::fabs(wSum - 1.0f) > 1e-3f)
                                                {
                                                    const float invSum = 1.0f / wSum;
                                                    f0 *= invSum;
                                                    f1 *= invSum;
                                                    f2 *= invSum;
                                                    f3 *= invSum;
                                                }
                                                LLMatrix4a skinMat;
                                                skinMat.setMul(slice.skinPalette[idx0], f0);
                                                if (f1 > 1e-4f)
                                                {
                                                    LLMatrix4a m1;
                                                    m1.setMul(slice.skinPalette[idx1], f1);
                                                    skinMat.add(m1);
                                                }
                                                if (f2 > 1e-4f)
                                                {
                                                    LLMatrix4a m2;
                                                    m2.setMul(slice.skinPalette[idx2], f2);
                                                    skinMat.add(m2);
                                                }
                                                if (f3 > 1e-4f)
                                                {
                                                    LLMatrix4a m3;
                                                    m3.setMul(slice.skinPalette[idx3], f3);
                                                    skinMat.add(m3);
                                                }
                                                skinMat.affineTransform(inPos, outPos);
                                                skinMat.rotate(inNorm, outNorm);
                                            }
                                            else
                                            {
                                                slice.skinPalette[idx0].affineTransform(inPos, outPos);
                                                slice.skinPalette[idx0].rotate(inNorm, outNorm);
                                            }
                                        }
                                        const F32* op = outPos.getF32ptr();
                                        if (std::isfinite(op[0]) && std::isfinite(op[1]) && std::isfinite(op[2]))
                                        {
                                            vx = op[0] - camOriginArr[0];
                                            vy = op[1] - camOriginArr[1];
                                            vz = op[2] - camOriginArr[2];
                                            if (std::isfinite(vx) && std::isfinite(vy) && std::isfinite(vz))
                                            {
                                                minSkinVx = std::min(minSkinVx, vx);
                                                minSkinVy = std::min(minSkinVy, vy);
                                                minSkinVz = std::min(minSkinVz, vz);
                                                maxSkinVx = std::max(maxSkinVx, vx);
                                                maxSkinVy = std::max(maxSkinVy, vy);
                                                maxSkinVz = std::max(maxSkinVz, vz);
                                            }
                                        }
                                        else
                                        {
                                            vx = 0.0f;
                                            vy = 0.0f;
                                            vz = 0.0f;
                                        }
                                        const F32* on = outNorm.getF32ptr();
                                        const float nLenSq = on[0] * on[0] + on[1] * on[1] + on[2] * on[2];
                                        if (nLenSq > 1e-10f && std::isfinite(nLenSq))
                                        {
                                            const float invNLen = 1.0f / std::sqrt(nLenSq);
                                            nx = on[0] * invNLen;
                                            ny = on[1] * invNLen;
                                            nz = on[2] * invNLen;
                                        }
                                    }

                                    const bool forceUnlitCleanNormal = (slice.materialFlags & kSceneMatFlagUnlitFullbright) != 0u;
                                    D3D12NativeSceneVertex sv{};
                                    sv.position[0] = vx;
                                    sv.position[1] = vy;
                                    sv.position[2] = vz;
                                    sv.normal[0] = forceUnlitCleanNormal ? 0.0f : nx;
                                    sv.normal[1] = forceUnlitCleanNormal ? 0.0f : ny;
                                    sv.normal[2] = forceUnlitCleanNormal ? 1.0f : nz;

                                    if (slice.texCoords)
                                    {
                                        sv.uv[0] = slice.texCoords[v].mV[0] * slice.scaleS + slice.offsetS;
                                        sv.uv[1] = slice.texCoords[v].mV[1] * slice.scaleT + slice.offsetT;
                                    }
                                    else
                                    {
                                        sv.uv[0] = (posPtr[0] + 0.5f) * slice.scaleS + slice.offsetS;
                                        sv.uv[1] = (posPtr[1] + 0.5f) * slice.scaleT + slice.offsetT;
                                    }
                                    sv.color[0] = slice.rgba[0];
                                    sv.color[1] = slice.rgba[1];
                                    sv.color[2] = slice.rgba[2];
                                    sv.color[3] = slice.rgba[3];
                                    bucket.verts.push_back(sv);
                                }

                                for (S32 k = 0; k < slice.numIndices; ++k)
                                {
                                    bucket.indices.push_back(static_cast<U32>(slice.indices[k]));
                                }

                                D3D12NativeMeshDrawItem draw{};
                                draw.drawId = c.drawId;
                                draw.firstIndex = firstIdx;
                                draw.indexCount = static_cast<U32>(slice.numIndices);
                                draw.baseVertex = static_cast<S32>(baseVert);
                                draw.textureSlot = slice.textureSlot;
                                draw.normalTextureSlot = slice.normalTextureSlot;
                                draw.ormTextureSlot = slice.ormTextureSlot;
                                draw.emissiveTextureSlot = slice.emissiveTextureSlot;
                                draw.materialFlags = slice.materialFlags;
                                draw.isAttachment = slice.isAttachment;
                                draw.pipelineKind = slice.pipelineKind;
                                draw.worldMatrixCamRel = isSkinnedSlice ? identityCamRelMatrix : worldMatCamRel;
                                draw.hideInMainCameraView = c.hideInMainCameraView;
                                draw.baseColor = slice.baseColor;
                                draw.materialParams = {slice.roughness, slice.metallic, slice.emissive, 0.0f};
                                draw.pbrEmissiveRgb = slice.pbrEmissiveRgb;
                                draw.texCoordScaleBias = {
                                    1.0f,
                                    1.0f,
                                    (slice.pipelineKind == 2u) ? 0.01f : slice.alphaCutoff,
                                    (slice.pipelineKind == 2u) ? 1.0f : 0.0f};
                                draw.texMatrix2x3 = slice.texMatrix2x3;
                                draw.hasTexMatrix2x3 = slice.hasTexMatrix2x3;
                                if (!isSkinnedSlice &&
                                    minSkinVx <= maxSkinVx && minSkinVy <= maxSkinVy && minSkinVz <= maxSkinVz &&
                                    std::isfinite(minSkinVx) && std::isfinite(minSkinVy) && std::isfinite(minSkinVz) &&
                                    std::isfinite(maxSkinVx) && std::isfinite(maxSkinVy) && std::isfinite(maxSkinVz))
                                {
                                    draw.hasLocalCenter = true;
                                    draw.localCenter = {
                                        0.5f * (minSkinVx + maxSkinVx),
                                        0.5f * (minSkinVy + maxSkinVy),
                                        0.5f * (minSkinVz + maxSkinVz)};
                                    const float hxL = 0.5f * (maxSkinVx - minSkinVx);
                                    const float hyL = 0.5f * (maxSkinVy - minSkinVy);
                                    const float hzL = 0.5f * (maxSkinVz - minSkinVz);
                                    const auto& wm = worldMatCamRel;
                                    draw.worldHalfExtents = {
                                        std::max(0.05f, std::fabs(wm[0]) * hxL + std::fabs(wm[1]) * hyL + std::fabs(wm[2]) * hzL),
                                        std::max(0.05f, std::fabs(wm[4]) * hxL + std::fabs(wm[5]) * hyL + std::fabs(wm[6]) * hzL),
                                        std::max(0.05f, std::fabs(wm[8]) * hxL + std::fabs(wm[9]) * hyL + std::fabs(wm[10]) * hzL)};
                                }
                                if (isSkinnedSlice)
                                {
                                    const bool finiteGeomBox =
                                        (minSkinVx <= maxSkinVx && minSkinVy <= maxSkinVy && minSkinVz <= maxSkinVz) &&
                                        std::isfinite(minSkinVx) && std::isfinite(minSkinVy) && std::isfinite(minSkinVz) &&
                                        std::isfinite(maxSkinVx) && std::isfinite(maxSkinVy) && std::isfinite(maxSkinVz);
                                    const float geomMaxExt = finiteGeomBox
                                        ? (0.5f * std::max({maxSkinVx - minSkinVx, maxSkinVy - minSkinVy, maxSkinVz - minSkinVz}))
                                        : 0.0f;
                                    if (finiteGeomBox && std::isfinite(geomMaxExt) && geomMaxExt > 1e-5f)
                                    {
                                        const float refCx = 0.5f * (minSkinVx + maxSkinVx);
                                        const float refCy = 0.5f * (minSkinVy + maxSkinVy);
                                        const float refCz = 0.5f * (minSkinVz + maxSkinVz);
                                        for (U32 bi = 0u; bi < slice.skinPaletteCount; ++bi)
                                        {
                                            const F32* pm = slice.skinPalette[bi].getF32ptr();
                                            unionRiggedEnvelopePoint(
                                                pm[12] - camOriginArr[0],
                                                pm[13] - camOriginArr[1],
                                                pm[14] - camOriginArr[2],
                                                refCx, refCy, refCz,
                                                8.0f * 8.0f, 0.0f, 0.0f,
                                                minSkinVx, minSkinVy, minSkinVz,
                                                maxSkinVx, maxSkinVy, maxSkinVz);
                                        }
                                        if (c.hasRiggedSortAnchor)
                                        {
                                            unionRiggedEnvelopePoint(
                                                c.riggedSortAnchorCamRel[0],
                                                c.riggedSortAnchorCamRel[1],
                                                c.riggedSortAnchorCamRel[2],
                                                refCx, refCy, refCz,
                                                12.0f * 12.0f, 0.20f, 0.25f,
                                                minSkinVx, minSkinVy, minSkinVz,
                                                maxSkinVx, maxSkinVy, maxSkinVz);
                                        }
                                        draw.hasLocalCenter = finalizeConservativeRiggedAabb(
                                            minSkinVx, minSkinVy, minSkinVz,
                                            maxSkinVx, maxSkinVy, maxSkinVz,
                                            draw.localCenter,
                                            draw.worldHalfExtents);
                                    }
                                }
                                if (isSkinnedSlice || (slice.materialFlags & 128u) != 0u)
                                {
                                    draw.riggedAvatarId = (c.riggedAvatarId != 0u) ? c.riggedAvatarId : c.drawId;
                                    if (c.hasRiggedSortAnchor)
                                    {
                                        draw.riggedSortAnchorCamRel[0] = c.riggedSortAnchorCamRel[0];
                                        draw.riggedSortAnchorCamRel[1] = c.riggedSortAnchorCamRel[1];
                                        draw.riggedSortAnchorCamRel[2] = c.riggedSortAnchorCamRel[2];
                                        draw.hasRiggedSortAnchor = true;
                                    }
                                }
                                bucket.draws.push_back(draw);
                                anyFaceAdded = true;
                            }

                            if (!anyFaceAdded && c.volumeHold.isNull())
                            {
                                D3D12PickableObjectRecord fallbackPickBox{};
                                fallbackPickBox.drawId = c.drawId;
                                fallbackPickBox.centerCamRel = {
                                    c.pos[0] - camOriginArr[0],
                                    c.pos[1] - camOriginArr[1],
                                    c.pos[2] - camOriginArr[2]};
                                fallbackPickBox.halfExtents = {
                                    std::max(0.05f, 0.5f * std::fabs(c.scale[0])),
                                    std::max(0.05f, 0.5f * std::fabs(c.scale[1])),
                                    std::max(0.05f, 0.5f * std::fabs(c.scale[2]))};
                                fallbackPickBox.radius = std::sqrt(
                                    fallbackPickBox.halfExtents[0] * fallbackPickBox.halfExtents[0] +
                                    fallbackPickBox.halfExtents[1] * fallbackPickBox.halfExtents[1] +
                                    fallbackPickBox.halfExtents[2] * fallbackPickBox.halfExtents[2]);
                                appendProceduralBoxMeshForPickable(fallbackPickBox, bucket.verts, bucket.indices, bucket.draws, &worldMatCamRel);
                            }
                        }
                    });
            }
        }
        else
        {
            if (objectBuckets.capacity() > 0u)
            {
                std::vector<PerObjectHarvestBucket>().swap(objectBuckets);
            }
        }
        candidates.clear();

    }
} // namespace firedodo_d3d12_scene
