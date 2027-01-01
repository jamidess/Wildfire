// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_texture_resolver.cpp
 * @brief World texture SRV slot resolution, upload budgeting, and alpha/mask classification (M4c).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_texture_resolver_internal.h"
#include "firedodo_d3d12_scene_material_and_trace_internal.h"
#include "firedodo_d3d12_scene_drawinfo_cache_internal.h"
#include "firedodo_d3d12_scene_impostor_tracker_internal.h"
#include "firedodo_d3d12_bc5_trials.h"
#include "firedodo_d3d12_texture_flow.h"
#include "firedodo_d3d12_texture_trace.h"
#include "firedodo_native_media_paint.h"
#include "llavatarappearancedefines.h"
#include "llface.h"
#include "llfetchedgltfmaterial.h"
#include "llframetimer.h"
#include "llimage.h"
#include "lltextureentry.h"
#include "llviewercontrol.h"
#include "llviewercamera.h"
#include "llviewermedia.h"
#include "llviewerobject.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include "indra_constants.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

extern bool gSnapshot;
extern bool gCubeSnapshot;
extern bool gHeadlessClient;
extern bool firedodoCopyNativeUiStagedTextureRGBA8(
    U32 texName,
    U32& outW,
    U32& outH,
    std::vector<std::uint8_t>& outRgba) noexcept;

namespace firedodo_d3d12_scene
{
    using namespace firedodo_d3d12_cutover;

    namespace
    {
        constexpr U32 kBaseOpaqueUploadsPerFrame = 48u; // Reserves >= 25% (16 uploads) for PASS_ALPHA_MASK / POOL_TREE / zoomed / particles
        constexpr U32 kBaseOpaquePollsPerFrame = 3072u; // Reserves >= 25% (1024 polls) for PASS_ALPHA_MASK / POOL_TREE / zoomed / particles
        constexpr U32 kMaxFastCachePreviewsPerFrame = 512u;
        constexpr U64 kSoftParticleFallbackTexKey = 0xF18D0D050F75A0CEULL;

        thread_local double sWorldHarvestStartElapsedSec = -1.0;
        thread_local std::array<float, 3> sLastTexBudgetCamOrigin{0.0f, 0.0f, 0.0f};
        thread_local std::array<float, 3> sLastTexBudgetCamAt{0.0f, 1.0f, 0.0f};
        thread_local float sLastTexBudgetCamZoom = 1.0f;
        thread_local float sLastTexBudgetProj5 = 1.0f;
        thread_local U32 sTexBudgetCamMotionTailFrames = 0u;
        thread_local bool sHasLastTexBudgetCamOrigin = false;
        U32 sSoftParticleFallbackSlot = 0u;

        struct FrameTextureResolution
        {
            U32 slot = 0u;
            U32 requestedGoalDim = 0u;
            bool allowZeroReuse = true;
        };
        thread_local FiredodoFlatStampMap<U64, FrameTextureResolution, 16384u> frameResolvedTextures;
        thread_local FiredodoFlatStampMap<const LLViewerTexture*, float, 8192u> sFrameMaxTexStatsVsize;
        thread_local FiredodoFlatStampMap<U64, std::uint8_t, 32768u> sFrameBc5RoleNoted;

        struct PersistentTexSlotEntry
        {
            U32 slotIdx = 0xFFFFFFFFu;
            U32 knownTargetExtent = 0u;
            U32 nextPollFrame = 0u;
            U32 failCommitSerial = 0u;
            U32 requestedGoalDim = 0u;
            bool wasNormalRole = false;
            bool deferredByBudget = false;
        };
        thread_local std::unordered_map<U64, PersistentTexSlotEntry> sPersistentTexKeyToSlotIdx;

        LLUUID sSelectedBc5TrialTexture;
        thread_local std::unordered_map<U64, U64> sLastBc5UpgradeReqByKey;
        thread_local U64 sRawReloadReqFrame = 0u;
        thread_local U32 sRawReloadReqCount = 0u;
        thread_local std::unordered_map<U64, U64> sLastRawReloadReqByKey;
    } // namespace

    double SceneWorldTexResolver::worldHarvestStartElapsedSec() noexcept
    {
        return sWorldHarvestStartElapsedSec;
    }

    void SceneWorldTexResolver::resetPersistentTexCacheAndWarmup(double elapsedSec) noexcept
    {
        decltype(sPersistentTexKeyToSlotIdx)().swap(sPersistentTexKeyToSlotIdx);
        sPersistentTexKeyToSlotIdx.reserve(4096u);
        sWorldHarvestStartElapsedSec = elapsedSec;
    }

    bool SceneWorldTexResolver::isPersistTexKeyGoalBelow(U64 texKey, U32 goalDim) noexcept
    {
        if (texKey == 0u || goalDim == 0u) return false;
        const auto itP = sPersistentTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(texKey));
        return itP != sPersistentTexKeyToSlotIdx.end() &&
               itP->second.deferredByBudget &&
               itP->second.requestedGoalDim < goalDim;
    }

    bool SceneWorldTexResolver::shouldSkipCrowdPrewarmTexKey(
        U64 texKey,
        bool isNormalRole,
        bool isSelfAvatar,
        U32 cloudGoalDim,
        U32 prewarmWorldTexCommitSerial) const noexcept
    {
        if (texKey == 0u) return false;
        const auto itPersist = sPersistentTexKeyToSlotIdx.find(texKey);
        if (itPersist == sPersistentTexKeyToSlotIdx.end()) return false;
        const auto& persist = itPersist->second;
        const U32 wi = persist.slotIdx;
        if (wi == 0xFFFFFFFFu &&
            !isSelfAvatar &&
            persist.wasNormalRole == isNormalRole &&
            mFrameNum < persist.nextPollFrame &&
            persist.failCommitSerial == prewarmWorldTexCommitSerial)
        {
            return true;
        }
        auto& prewarmCutoverSt = nativeCutoverState();
        if (wi < kDirectNativeWorldTexSlotCount &&
            prewarmCutoverSt.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == texKey)
        {
            const U32 residentExtent =
                prewarmCutoverSt.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
            if (residentExtent >= cloudGoalDim ||
                (persist.knownTargetExtent > 0u && residentExtent >= persist.knownTargetExtent) ||
                (!isSelfAvatar &&
                 mFrameNum < persist.nextPollFrame &&
                 persist.failCommitSerial == prewarmWorldTexCommitSerial))
            {
                return true;
            }
        }
        return false;
    }

    SceneWorldTexResolver::SceneWorldTexResolver(const SceneWorldTexResolverInit& init)
        : mCamOriginArr(init.camOriginArr)
        , mCamZoomFactor(init.camZoomFactor)
        , mFrameNum(init.frameNum)
        , mIsZoomOrOrbitInspect(init.isZoomOrOrbitInspect)
        , mMaxTextureUploadsPerFrame(init.maxTextureUploadsPerFrame)
        , mMaxTexturePollsPerFrame(init.maxTexturePollsPerFrame)
        , mHarvestedTextureKeys(init.harvestedTextureKeys)
        , mFrameVisibleAlphaMaskMarkedCount(init.frameVisibleAlphaMaskMarkedCount)
        , mFrameNeighborAlphaBoostedCount(init.frameNeighborAlphaBoostedCount)
        , mActiveStep2aProfilePtr(init.activeStep2aProfilePtr)
        , mRawAdmissionWork(init.rawAdmissionWork)
    {
        curSceneElapsedSec = static_cast<double>(LLFrameTimer::getElapsedSeconds());
        if (sWorldHarvestStartElapsedSec < 0.0 || curSceneElapsedSec < sWorldHarvestStartElapsedSec)
        {
            sWorldHarvestStartElapsedSec = curSceneElapsedSec;
        }
        inInitialWarmupWindow = (curSceneElapsedSec - sWorldHarvestStartElapsedSec) < 60.0;
        const float texCamDx = sHasLastTexBudgetCamOrigin ? (mCamOriginArr[0] - sLastTexBudgetCamOrigin[0]) : 0.0f;
        const float texCamDy = sHasLastTexBudgetCamOrigin ? (mCamOriginArr[1] - sLastTexBudgetCamOrigin[1]) : 0.0f;
        const float texCamDz = sHasLastTexBudgetCamOrigin ? (mCamOriginArr[2] - sLastTexBudgetCamOrigin[2]) : 0.0f;
        const float texCamMoveSq = texCamDx * texCamDx + texCamDy * texCamDy + texCamDz * texCamDz;
        bool texCamMovedNow =
            sHasLastTexBudgetCamOrigin &&
            std::isfinite(texCamMoveSq) &&
            (texCamMoveSq > (0.04f * 0.04f));
        const float curProj5 = std::isfinite(init.projMat5) ? init.projMat5 : 1.0f;
        if (sHasLastTexBudgetCamOrigin)
        {
            const float zoomDelta = std::fabs(mCamZoomFactor - sLastTexBudgetCamZoom);
            const float proj5Delta = std::fabs(curProj5 - sLastTexBudgetProj5);
            if ((std::isfinite(zoomDelta) && zoomDelta > 0.015f) ||
                (std::isfinite(proj5Delta) && proj5Delta > 0.01f * std::max(std::fabs(sLastTexBudgetProj5), 0.25f)))
            {
                texCamMovedNow = true;
            }
        }
        if (LLViewerCamera* texCam = LLViewerCamera::getInstance())
        {
            const LLVector3 curAt = texCam->getAtAxis();
            if (curAt.isFinite())
            {
                if (sHasLastTexBudgetCamOrigin)
                {
                    const float atDot =
                        curAt.mV[0] * sLastTexBudgetCamAt[0] +
                        curAt.mV[1] * sLastTexBudgetCamAt[1] +
                        curAt.mV[2] * sLastTexBudgetCamAt[2];
                    if (std::isfinite(atDot) && atDot < 0.9994f)
                    {
                        texCamMovedNow = true;
                    }
                }
                sLastTexBudgetCamAt = {curAt.mV[0], curAt.mV[1], curAt.mV[2]};
            }
        }
        if (texCamMovedNow)
        {
            sTexBudgetCamMotionTailFrames = 6u;
        }
        else if (sTexBudgetCamMotionTailFrames > 0u)
        {
            --sTexBudgetCamMotionTailFrames;
        }
        isCameraMovingForBudget = texCamMovedNow || (sTexBudgetCamMotionTailFrames > 0u);
        sLastTexBudgetCamOrigin = mCamOriginArr;
        sLastTexBudgetCamZoom = mCamZoomFactor;
        sLastTexBudgetProj5 = curProj5;
        sHasLastTexBudgetCamOrigin = true;
        screenProjPixelsPerMeterAt1m =
            0.5f * static_cast<float>(std::max<U32>(1u, init.viewportHeight)) * std::max(0.25f, std::fabs(init.projMat5));

        frameResolvedTextures.clear();
        sFrameMaxTexStatsVsize.clear();
        sFrameBc5RoleNoted.clear();
        if (sPersistentTexKeyToSlotIdx.size() > 16384u)
        {
            for (auto itP = sPersistentTexKeyToSlotIdx.begin(); itP != sPersistentTexKeyToSlotIdx.end();)
            {
                const U32 wi = itP->second.slotIdx;
                if (wi >= kDirectNativeWorldTexSlotCount ||
                    nativeCutoverState().directPresentWorldTexKeyAtomic[wi].load(std::memory_order_relaxed) != itP->first)
                {
                    itP = sPersistentTexKeyToSlotIdx.erase(itP);
                }
                else
                {
                    ++itP;
                }
            }
            if (sPersistentTexKeyToSlotIdx.size() > 16384u)
            {
                sPersistentTexKeyToSlotIdx.clear();
            }
        }

        const bool selectBc5TrialTexture = firedodoWorldBc5TrialUsesSelection();
        sceneBc5Trial = firedodoWorldBc5TrialUsesScene();
        earlyBc5Roles = firedodoWorldBc5TrialUsesEarlyRawRoles();
        if (selectBc5TrialTexture && !gSnapshot && sSelectedBc5TrialTexture.isNull())
        {
            const auto* face = getSelectedWorldTraceFace();
            const auto* entry = face ? face->getTextureEntry() : nullptr;
            const auto* material = entry ? dynamic_cast<const LLFetchedGLTFMaterial*>(entry->getGLTFRenderMaterial()) : nullptr;
            const auto* normal = material ? material->mNormalTexture.get() : nullptr;
            if (normal && normal->getID().notNull() && normal->getNativeCopyTextureResource() != 0u &&
                normal->getID() == material->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL])
            {
                sSelectedBc5TrialTexture = normal->getID();
                const U64 key = normal->getNativeCopyTextureResource();
                firedodoNoteWorldBc5TrialUse(key, true);
                firedodoTraceWorldTextureSelection(sSelectedBc5TrialTexture, key,
                    static_cast<U32>(face->getViewerObject()->getLocalID()), face->getTEOffset());
                LL_INFOS("Firedodo") << "D3D12WorldBc5Trial stage=selectedNormal asset=" << sSelectedBc5TrialTexture
                    << " key=" << key << LL_ENDL;
            }
        }
        mBc5TrialTexture = selectBc5TrialTexture ? sSelectedBc5TrialTexture : firedodoWorldBc5TrialTexture();
        auto requestBc5TrialRaw = [](LLViewerFetchedTexture* tex) -> bool {
            if (!tex || tex->getDiscardLevel() < 0 || tex->getComponents() < 3 ||
                tex->isFetching() || tex->needsToSaveRawImage() || tex->isMissingAsset()) return false;

            const U64 key = tex->getNativeCopyTextureResource();
            const U32 requiredExtent = firedodoWorldBc5TrialRawExtent(key);
            if (requiredExtent == 0u) return false;

            S32 discard = tex->getDiscardLevel();
            const U32 fullExtent = static_cast<U32>(std::max(tex->getFullWidth(), tex->getFullHeight()));
            while (discard > 0 && (fullExtent >> discard) < requiredExtent) --discard;
            tex->forceToSaveRawImage(discard, 2.0f);
            firedodoTraceWorldTextureFetch(tex->getID(), "bc5RawRequested", discard, static_cast<S32>(requiredExtent), key);
            return true;
        };
        if (!gSnapshot && (sceneBc5Trial || mBc5TrialTexture.notNull()))
        {
            static LLTimer nextBc5Recovery;
            if (sceneBc5Trial && nextBc5Recovery.checkExpirationAndReset(1.0f))
            {
                const auto& sceneBc5TrialTextures = sceneBc5RecoveryTextures();
                static std::size_t nextCandidate = 0u;
                const std::size_t scanLimit = std::min<std::size_t>(sceneBc5TrialTextures.size(), 512u);
                for (std::size_t i = 0u; i < scanLimit; ++i)
                {
                    const auto& candidate = sceneBc5TrialTextures[nextCandidate];
                    nextCandidate = (nextCandidate + 1u) % sceneBc5TrialTextures.size();
                    if (requestBc5TrialRaw(static_cast<LLViewerFetchedTexture*>(candidate.handle.get()))) break;
                }
            }
            else if (!sceneBc5Trial && nextBc5Recovery.hasExpired() &&
                     requestBc5TrialRaw(gTextureList.findImage(mBc5TrialTexture, TEX_LIST_STANDARD)))
            {
                nextBc5Recovery.setTimerExpirySec(1.0f);
            }
        }
        if (!gSnapshot && !selectBc5TrialTexture && firedodoShouldTraceWorldTextureSelection())
        {
            const auto* face = getSelectedWorldTraceFace();
            const auto* texture = face ? getWorldTraceBaseTexture(*face) : nullptr;
            const U64 key = worldTextureKeyForTex(texture);
            if (texture && key != 0u && texture->getID().notNull())
            {
                firedodoTraceWorldTextureSelection(texture->getID(), key,
                    static_cast<U32>(face->getViewerObject()->getLocalID()), face->getTEOffset());
            }
            else
            {
                firedodoTraceWorldTextureSelection(LLUUID::null, 0u, 0u, -1);
            }
        }
        traceWorldTextureDemand = !gSnapshot && firedodoHasWorldTextureTrace();
        selectedWorldMedia = firedodoSelectedD3D12WorldMedia();
        if (sLastBc5UpgradeReqByKey.size() > 16384u)
        {
            sLastBc5UpgradeReqByKey.clear();
        }
        (void)earlyBc5Roles;
    }

    U32 SceneWorldTexResolver::ensureSoftParticleFallbackSlot() noexcept
    {
            auto& stSoft = nativeCutoverState();
            if (firedodoIsWorldTexSrvSlot(sSoftParticleFallbackSlot))
            {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(sSoftParticleFallbackSlot);
                if (wi < kDirectNativeWorldTexSlotCount &&
                    stSoft.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == kSoftParticleFallbackTexKey &&
                    stSoft.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire) >= 64u)
                {
                    mHarvestedTextureKeys->note(sSoftParticleFallbackSlot, kSoftParticleFallbackTexKey);
                    stSoft.directPresentWorldTexLastUsedFrame[wi] = mFrameNum;
                    return sSoftParticleFallbackSlot;
                }
            }
            static std::array<std::uint8_t, 64u * 64u * 4u> sRadialSmokeRgba{};
            static bool sRadialSmokeBuilt = false;
            if (!sRadialSmokeBuilt)
            {
                for (U32 py = 0u; py < 64u; ++py)
                {
                    const float dy = ((static_cast<float>(py) + 0.5f) / 32.0f) - 1.0f;
                    for (U32 px = 0u; px < 64u; ++px)
                    {
                        const float dx = ((static_cast<float>(px) + 0.5f) / 32.0f) - 1.0f;
                        const float rSq = std::min(1.0f, dx * dx + dy * dy);
                        const float falloff = (1.0f - rSq);
                        const float smoothA = falloff * falloff * (0.85f + 0.15f * falloff);
                        const std::size_t off = (static_cast<std::size_t>(py) * 64u + px) * 4u;
                        sRadialSmokeRgba[off + 0u] = 255u;
                        sRadialSmokeRgba[off + 1u] = 255u;
                        sRadialSmokeRgba[off + 2u] = 255u;
                        sRadialSmokeRgba[off + 3u] = static_cast<std::uint8_t>(std::clamp(std::lround(smoothA * 255.0f), 0L, 255L));
                    }
                }
                sRadialSmokeBuilt = true;
            }
            U32 uploadedSlot = 0u;
            if (firedodoUploadNativeD3D12WorldTextureRGBA8(
                    kSoftParticleFallbackTexKey,
                    64u,
                    64u,
                    sRadialSmokeRgba.data(),
                    uploadedSlot,
                    false,
                    4u,
                    false) &&
                firedodoIsWorldTexSrvSlot(uploadedSlot))
            {
                sSoftParticleFallbackSlot = uploadedSlot;
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(uploadedSlot);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    stSoft.directPresentWorldTexLastUsedFrame[wi] = mFrameNum;
                }
                mHarvestedTextureKeys->note(uploadedSlot, kSoftParticleFallbackTexKey);
                return uploadedSlot;
            }
            return 1u;
    }

    U32 SceneWorldTexResolver::applyGpuMipFeedbackGoalAdjustment(
        U32 baseGoalDim,
        U32 maxCapDim,
        U32 worldTexPoolIdx,
        U32 residentExtent,
        bool allowAdjust) noexcept
    {
            const U32 clampedBase = std::clamp<U32>(baseGoalDim, 64u, kDirectNativeWorldTexDim);
            if (!allowAdjust ||
                residentExtent < 64u ||
                worldTexPoolIdx >= kDirectNativeWorldTexSlotCount)
            {
                return clampedBase;
            }
            const std::uint8_t gpuMinMip = firedodoQueryWorldTexPoolGpuMipFeedback(worldTexPoolIdx);
            if (gpuMinMip >= 16u)
            {
                // 0xFF sentinel or disabled: preserve pure fallback goal.
                return clampedBase;
            }
            const U32 clampedMax = std::clamp<U32>(maxCapDim, 64u, kDirectNativeWorldTexDim);
            if (gpuMinMip == 0u)
            {
                const U32 boostedDim = std::min<U32>(clampedMax, std::max<U32>(clampedBase, residentExtent * 2u));
                return std::clamp<U32>(boostedDim, 64u, clampedMax);
            }
            if (gpuMinMip >= 2u)
            {
                const U32 neededDim = std::max<U32>(64u, residentExtent >> (gpuMinMip - 1u));
                return std::clamp<U32>(std::min<U32>(clampedBase, neededDim), 64u, clampedMax);
            }
            return clampedBase;
    }

    U32 SceneWorldTexResolver::computeScreenCoverageGoalDim(
        float distSq,
        float worldRadius,
        U32 maxCapDim,
        bool isMaskOrFoliage,
        bool useActiveFlag,
        U32 knownPoolIdx,
        U32 residentExtent) const noexcept
    {
            const U32 clampedMax = std::clamp<U32>(maxCapDim, 64u, kDirectNativeWorldTexDim);
            if (clampedMax <= 64u)
            {
                return 64u;
            }
            const bool foliageOrMaskFloor =
                (isMaskOrFoliage || (useActiveFlag && activeDrawIsAlphaMaskOrFoliage)) &&
                std::isfinite(distSq) && distSq >= 0.0f && distSq <= 1600.0f;
            const U32 foliageMinDim = foliageOrMaskFloor ? std::min<U32>(clampedMax, 512u) : 64u;
            if (!std::isfinite(distSq) || distSq < 0.0f || !std::isfinite(worldRadius) || worldRadius <= 0.0f)
            {
                return applyGpuMipFeedbackGoalAdjustment(
                    clampedMax, clampedMax, knownPoolIdx, residentExtent, !foliageOrMaskFloor);
            }
            const float dist = std::sqrt(distSq);
            const float surfaceDist = std::max(0.25f, dist - worldRadius * 0.35f);
            const float projDiameterPx =
                (2.0f * std::max(0.15f, worldRadius) / surfaceDist) * screenProjPixelsPerMeterAt1m * 1.85f;
            if (!std::isfinite(projDiameterPx) || projDiameterPx >= 1025.0f)
            {
                return applyGpuMipFeedbackGoalAdjustment(
                    clampedMax, clampedMax, knownPoolIdx, residentExtent, !foliageOrMaskFloor);
            }
            U32 pow2Dim = foliageMinDim;
            while (pow2Dim < clampedMax && static_cast<float>(pow2Dim) < projDiameterPx)
            {
                pow2Dim <<= 1u;
            }
            return applyGpuMipFeedbackGoalAdjustment(
                std::min<U32>(pow2Dim, clampedMax), clampedMax, knownPoolIdx, residentExtent, !foliageOrMaskFloor);
    }

    U32 SceneWorldTexResolver::computeProgressiveStepGoalDim(
        U32 desiredGoalDim,
        U32 residentExtent,
        bool isPriorityOrClose) noexcept
    {
            const U32 clampedDesired = std::clamp<U32>(desiredGoalDim, 64u, kDirectNativeWorldTexDim);
            if (residentExtent <= 32u)
            {
                const U32 bootstrapDim = isPriorityOrClose ? 256u : 128u;
                return std::min<U32>(clampedDesired, bootstrapDim);
            }
            if (residentExtent < 128u)
            {
                return std::min<U32>(clampedDesired, 256u);
            }
            if (residentExtent < 512u)
            {
                return std::min<U32>(clampedDesired, 512u);
            }
            if (residentExtent < 1024u)
            {
                return std::min<U32>(clampedDesired, 1024u);
            }
            return clampedDesired;
    }

    U32 SceneWorldTexResolver::nativePbrTextureGoalDim(bool highDetail) noexcept
    {
        return highDetail ? kDirectNativeWorldTexDim : 1024u;
    }

    U32 SceneWorldTexResolver::nativePbrTextureEffectiveGoalDim(LLViewerTexture* tex, U32 baseGoalDim) noexcept
    {
            U32 goalDim = baseGoalDim;
            if (!tex || (tex->getType() != LLViewerTexture::FETCHED_TEXTURE &&
                         tex->getType() != LLViewerTexture::LOD_TEXTURE)) return goalDim;
            auto* fetched = static_cast<LLViewerFetchedTexture*>(tex);
            if (fetched->getBoostLevel() == LLGLTexture::BOOST_TERRAIN) goalDim = kDirectNativeWorldTexDim;
            return std::clamp<U32>(goalDim, 64u, kDirectNativeWorldTexDim);
    }

    bool SceneWorldTexResolver::isSelectedWorldMedia(const LLViewerTexture* tex) const noexcept
    {
        return selectedWorldMedia.notNull() && tex && tex->isViewerMediaTexture() && tex->getID() == selectedWorldMedia;
    }

    bool SceneWorldTexResolver::cachedWorldTextureSlotMatchesKey(U32 slot, U64 expectedKey, bool isNormalRole) const noexcept
    {
            // Fallback slots are independent of the world texture table.
            if (slot < kDirectNativeWorldTexBaseSlot) return true;
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
            if (wi >= kDirectNativeWorldTexSlotCount || expectedKey == 0u) return false;
            auto& stMatch = nativeCutoverState();
            if (stMatch.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey) return false;
            (void)stMatch.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire);
            if (!isNormalRole &&
                stMatch.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
            {
                return false;
            }
            mHarvestedTextureKeys->note(slot, expectedKey);
            return true;
    }

    U32 SceneWorldTexResolver::lookupKnownResidentTexExtent(const LLViewerTexture* tex, U32 knownSlot, bool isNormalRole) const noexcept
    {
            if (!tex) return 0u;
            auto& stExt = nativeCutoverState();
            if (firedodoIsWorldTexSrvSlot(knownSlot))
            {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(knownSlot);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    (void)stExt.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire);
                    if (!isNormalRole &&
                        stExt.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
                    {
                        return 0u;
                    }
                    return stExt.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
                }
            }
            const U64 texKey = worldTextureKeyForTex(tex);
            if (texKey == 0u) return 0u;
            auto itPersist = sPersistentTexKeyToSlotIdx.find(texKey);
            if (itPersist != sPersistentTexKeyToSlotIdx.end())
            {
                const U32 wi = itPersist->second.slotIdx;
                if (wi < kDirectNativeWorldTexSlotCount &&
                    stExt.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == texKey)
                {
                    (void)stExt.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire);
                    if (!isNormalRole &&
                        stExt.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
                    {
                        return 0u;
                    }
                    return stExt.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
                }
            }
            return 0u;
    }

    U32 SceneWorldTexResolver::computeSecondaryGoalDimFromPrimaryFeedback(
        const LLViewerTexture* primaryTex,
        U32 knownPrimarySlot,
        U32 baseGoalDim,
        bool allowFeedback) const noexcept
    {
            const U32 clampedBase = std::clamp<U32>(baseGoalDim, 64u, kDirectNativeWorldTexDim);
            if (!allowFeedback || (!primaryTex && !firedodoIsWorldTexSrvSlot(knownPrimarySlot)))
            {
                return clampedBase;
            }
            auto& stExt = nativeCutoverState();
            U32 primaryPoolIdx = kDirectNativeWorldTexSlotCount;
            if (firedodoIsWorldTexSrvSlot(knownPrimarySlot))
            {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(knownPrimarySlot);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    primaryPoolIdx = wi;
                }
            }
            else if (primaryTex)
            {
                const U64 texKey = worldTextureKeyForTex(primaryTex);
                if (texKey != 0u)
                {
                    auto itPersist = sPersistentTexKeyToSlotIdx.find(texKey);
                    if (itPersist != sPersistentTexKeyToSlotIdx.end())
                    {
                        const U32 wi = itPersist->second.slotIdx;
                        if (wi < kDirectNativeWorldTexSlotCount &&
                            stExt.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == texKey)
                        {
                            primaryPoolIdx = wi;
                        }
                    }
                }
            }
            if (primaryPoolIdx >= kDirectNativeWorldTexSlotCount)
            {
                return clampedBase;
            }
            const U32 residentExt =
                stExt.directPresentWorldTexSrcExtentAtomic[primaryPoolIdx].load(std::memory_order_relaxed);
            if (residentExt < 64u)
            {
                return clampedBase;
            }
            // Cap maxCapDim to clampedBase so secondary maps follow primary feedback downward
            // (preserving +1 mip margin) without inflating above the surface's screen goal.
            return applyGpuMipFeedbackGoalAdjustment(
                clampedBase, clampedBase, primaryPoolIdx, residentExt, true);
    }

    void SceneWorldTexResolver::refreshWorldTextureStats(LLViewerTexture* tex, float minDesiredVsize, U32 knownSlot, bool isNormalRole) noexcept
    {
            if (!tex || minDesiredVsize <= 0.0f) return;
            if (firedodoIsWorldTexSrvSlot(knownSlot))
            {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(knownSlot);
                const bool isTerrain =
                    (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                     tex->getType() == LLViewerTexture::LOD_TEXTURE) &&
                    static_cast<LLViewerFetchedTexture*>(tex)->getBoostLevel() == LLGLTexture::BOOST_TERRAIN;
                const std::uint8_t winOwner = isTerrain
                    ? kWorldTexOwnerBitTerrain
                    : (activeDrawOwnerBit != 0u ? activeDrawOwnerBit : kWorldTexOwnerBitWorld);
                U32 winGoal = isTerrain
                    ? kDirectNativeWorldTexDim
                    : static_cast<U32>(std::clamp(
                          std::sqrt(minDesiredVsize), 64.0f, static_cast<float>(kDirectNativeWorldTexDim)));
                if (!isTerrain && activeDrawScreenGoalDim != 0u)
                {
                    winGoal = std::min<U32>(winGoal, activeDrawScreenGoalDim);
                }
                if (!isTerrain &&
                    winOwner != kWorldTexOwnerBitSelfAvatar &&
                    winOwner != kWorldTexOwnerBitOtherAvatar &&
                    wi < kDirectNativeWorldTexSlotCount)
                {
                    const U32 resExt =
                        nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
                    winGoal = applyGpuMipFeedbackGoalAdjustment(
                        winGoal, kDirectNativeWorldTexDim, wi, resExt, !activeDrawIsAlphaMaskOrFoliage);
                }
                noteWorldTexWindowDemand(nativeCutoverState(), wi, winOwner, winGoal);
            }
            if (const float* prevMax = sFrameMaxTexStatsVsize.findPtr(tex))
            {
                if (*prevMax >= minDesiredVsize) return;
            }
            sFrameMaxTexStatsVsize.set(tex, minDesiredVsize);
            if (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                tex->getType() == LLViewerTexture::LOD_TEXTURE)
            {
                auto* fetchedTex = static_cast<LLViewerFetchedTexture*>(tex);
                U32 desiredDim = static_cast<U32>(
                    std::clamp(std::sqrt(minDesiredVsize), 64.0f, static_cast<float>(kDirectNativeWorldTexDim)));
                if (fetchedTex->getBoostLevel() == LLGLTexture::BOOST_TERRAIN)
                {
                    desiredDim = kDirectNativeWorldTexDim;
                }
                else if (activeDrawScreenGoalDim != 0u)
                {
                    desiredDim = std::min<U32>(desiredDim, activeDrawScreenGoalDim);
                }
                const U32 residentExt = lookupKnownResidentTexExtent(tex, knownSlot, isNormalRole);
                const U32 feedbackPoolIdx = firedodoIsWorldTexSrvSlot(knownSlot)
                    ? firedodoWorldTexSrvSlotToPoolIdx(knownSlot)
                    : kDirectNativeWorldTexSlotCount;
                const std::uint8_t gpuMinMip = (feedbackPoolIdx < kDirectNativeWorldTexSlotCount)
                    ? firedodoQueryWorldTexPoolGpuMipFeedback(feedbackPoolIdx)
                    : 0xFFu;
                const S32 texBoost = fetchedTex->getBoostLevel();
                const bool isAvatarQualityTex =
                    activeDrawOwnerBit == kWorldTexOwnerBitSelfAvatar ||
                    activeDrawOwnerBit == kWorldTexOwnerBitOtherAvatar ||
                    texBoost == LLGLTexture::BOOST_AVATAR ||
                    texBoost == LLGLTexture::BOOST_AVATAR_SELF ||
                    texBoost == LLGLTexture::BOOST_AVATAR_BAKED ||
                    texBoost == LLGLTexture::BOOST_AVATAR_BAKED_SELF;
                if (texBoost != LLGLTexture::BOOST_TERRAIN &&
                    residentExt >= 64u &&
                    gpuMinMip < 16u)
                {
                    const U32 clampedBase = std::clamp<U32>(desiredDim, 64u, kDirectNativeWorldTexDim);
                    if (gpuMinMip == 0u)
                    {
                        desiredDim = std::clamp<U32>(
                            std::min<U32>(kDirectNativeWorldTexDim, std::max<U32>(clampedBase, residentExt * 2u)),
                            64u,
                            kDirectNativeWorldTexDim);
                    }
                    else if (gpuMinMip >= 2u && !isAvatarQualityTex)
                    {
                        const U32 neededDim = std::max<U32>(64u, residentExt >> (gpuMinMip - 1u));
                        desiredDim = std::clamp<U32>(
                            std::min<U32>(clampedBase, neededDim),
                            64u,
                            kDirectNativeWorldTexDim);
                    }
                    else
                    {
                        desiredDim = clampedBase;
                    }
                }
                const U32 stepDim = computeProgressiveStepGoalDim(
                    desiredDim,
                    residentExt,
                    desiredDim >= kDirectNativeWorldTexDim || gpuMinMip == 0u);
                const float stepVsize = static_cast<float>(stepDim) * static_cast<float>(stepDim);
                if (fetchedTex->getMaxVirtualSize() < stepVsize)
                {
                    fetchedTex->addTextureStats(stepVsize);
                }
            }
    }

    void SceneWorldTexResolver::refreshReplayedWorldTextureStats(
        LLViewerTexture* tex,
        float minDesiredVsize,
        U32 knownSlot,
        bool isNormalRole) noexcept
    {
            if (!tex || minDesiredVsize <= 0.0f) return;
            if (firedodoIsWorldTexSrvSlot(knownSlot))
            {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(knownSlot);
                const bool isTerrain =
                    (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                     tex->getType() == LLViewerTexture::LOD_TEXTURE) &&
                    static_cast<LLViewerFetchedTexture*>(tex)->getBoostLevel() == LLGLTexture::BOOST_TERRAIN;
                const std::uint8_t winOwner = isTerrain
                    ? kWorldTexOwnerBitTerrain
                    : (activeDrawOwnerBit != 0u ? activeDrawOwnerBit : kWorldTexOwnerBitWorld);
                U32 winGoal = isTerrain
                    ? kDirectNativeWorldTexDim
                    : static_cast<U32>(std::clamp(
                          std::sqrt(minDesiredVsize), 64.0f, static_cast<float>(kDirectNativeWorldTexDim)));
                if (!isTerrain && activeDrawScreenGoalDim != 0u)
                {
                    winGoal = std::min<U32>(winGoal, activeDrawScreenGoalDim);
                }
                if (!isTerrain &&
                    winOwner != kWorldTexOwnerBitSelfAvatar &&
                    winOwner != kWorldTexOwnerBitOtherAvatar &&
                    wi < kDirectNativeWorldTexSlotCount)
                {
                    const U32 resExt =
                        nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
                    winGoal = applyGpuMipFeedbackGoalAdjustment(
                        winGoal, kDirectNativeWorldTexDim, wi, resExt, !activeDrawIsAlphaMaskOrFoliage);
                }
                noteWorldTexWindowDemand(nativeCutoverState(), wi, winOwner, winGoal);
            }
            if (firedodoIsWorldTexSrvSlot(knownSlot) && (((mFrameNum + knownSlot) & 15u) != 0u))
            {
                const U32 residentExt = lookupKnownResidentTexExtent(tex, knownSlot, isNormalRole);
                if (residentExt > 0u)
                {
                    U32 effectiveGoalDim = kDirectNativeWorldTexDim;
                    if (activeDrawScreenGoalDim != 0u)
                    {
                        effectiveGoalDim = std::min<U32>(effectiveGoalDim, activeDrawScreenGoalDim);
                    }
                    const float residentSq = static_cast<float>(residentExt) * static_cast<float>(residentExt);
                    if (residentExt >= effectiveGoalDim &&
                        (residentExt >= kDirectNativeWorldTexDim || minDesiredVsize <= residentSq))
                    {
                        return;
                    }
                }
            }
            refreshWorldTextureStats(tex, minDesiredVsize, knownSlot, isNormalRole);
    }

    void SceneWorldTexResolver::markAndBoostVisibleAlphaOrMaskTex(LLViewerTexture* tex, U64 explicitKey, U32 knownSlot) noexcept
    {
            const U64 resolvedKey = (explicitKey != 0u) ? explicitKey : (tex ? worldTextureKeyForTex(tex) : 0u);
            const U32 newlyMarked = markDualKeyVisibleAlphaOrMask(tex, resolvedKey, mFrameNum);
            if (mFrameVisibleAlphaMaskMarkedCount) *mFrameVisibleAlphaMaskMarkedCount += newlyMarked;
            if (tex && (knownSlot == 0u || knownSlot == 2u))
            {
                const float boostVsize = std::max(tex->getMaxVirtualSize(), 256.0f * 256.0f);
                tex->addTextureStats(boostVsize);
                if (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                    tex->getType() == LLViewerTexture::LOD_TEXTURE)
                {
                    auto* ft = static_cast<LLViewerFetchedTexture*>(tex);
                    if (ft->getBoostLevel() == LLGLTexture::BOOST_NONE)
                    {
                        ft->setBoostLevel(LLGLTexture::BOOST_HIGH);
                    }
                }
                if (newlyMarked > 0u)
                {
                    if (mFrameNeighborAlphaBoostedCount) ++(*mFrameNeighborAlphaBoostedCount);
                }
            }
    }

    U32 SceneWorldTexResolver::resolveWorldTextureSrvSlotImpl(
        LLViewerTexture* tex,
        U32 fallbackSlot,
        bool isPriorityAvatarTex,
        U32 qualityGoalDim,
        bool requiresAlphaChannel,
        bool isNormalRole)
    {
        auto* const activeStep2aProfile = mActiveStep2aProfilePtr ? *mActiveStep2aProfilePtr : nullptr;
        auto touchWorldTextureSlotForKey = [](U32 wi, U64 expectedKey) noexcept {
            (void)wi;
            (void)expectedKey;
        };
        const bool isCloseOrPriorityGoalDummy = false;
        (void)isCloseOrPriorityGoalDummy;
            if (!tex || tex->getID() == IMG_DEFAULT_AVATAR) return fallbackSlot;
            const U64 texKey = worldTextureKeyForTex(tex);
            if (texKey == 0u) return fallbackSlot;
            LLViewerFetchedTexture* fetchedTex =
                (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                 tex->getType() == LLViewerTexture::LOD_TEXTURE)
                    ? static_cast<LLViewerFetchedTexture*>(tex)
                    : nullptr;
            const bool isTerrainBoost = fetchedTex && fetchedTex->getBoostLevel() == LLGLTexture::BOOST_TERRAIN;
            const U32 defaultMaxGoalDim = (isPriorityAvatarTex || isTerrainBoost)
                ? kDirectNativeWorldTexDim
                : (qualityGoalDim != 0u ? nativePbrTextureEffectiveGoalDim(tex, qualityGoalDim) : 1024u);
            const U32 baseRequestedGoalDim =
                (!isPriorityAvatarTex && !isTerrainBoost && activeDrawScreenGoalDim != 0u)
                    ? std::clamp<U32>(activeDrawScreenGoalDim, 64u, kDirectNativeWorldTexDim)
                    : std::clamp<U32>(defaultMaxGoalDim, 64u, kDirectNativeWorldTexDim);
            U32 requestedGoalDim = baseRequestedGoalDim;
            auto filterSlotForCaller = [&](U32 candidateSlot) noexcept -> U32 {
                if (candidateSlot < kDirectNativeWorldTexBaseSlot)
                {
                    return (candidateSlot != 0u) ? candidateSlot : fallbackSlot;
                }
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(candidateSlot);
                if (wi >= kDirectNativeWorldTexSlotCount)
                {
                    return fallbackSlot;
                }
                return candidateSlot;
            };
            const U64 frameCacheKey = texKey ^ (isNormalRole ? 0x9E3779B97F4A7C15ULL : 0ULL);
            auto cacheFrameTexture = [&](U32 slot, bool allowZeroReuse = true) {
                const U32 memoGoalDim = std::max<U32>(baseRequestedGoalDim, requestedGoalDim);
                frameResolvedTextures.set(frameCacheKey, FrameTextureResolution{slot, memoGoalDim, allowZeroReuse});
            };

            if (const auto* resolvedPtr = frameResolvedTextures.findPtr(frameCacheKey))
            {
                // A partial result still memoizes its requested goal, not its loaded extent.
                if (requestedGoalDim <= resolvedPtr->requestedGoalDim &&
                    (!firedodoIsWorldTexSrvSlot(resolvedPtr->slot) ||
                     cachedWorldTextureSlotMatchesKey(resolvedPtr->slot, texKey, isNormalRole)) &&
                    (resolvedPtr->slot != 0u || requiresAlphaChannel || resolvedPtr->allowZeroReuse || isPriorityAvatarTex))
                {
                    if (isPriorityAvatarTex && firedodoIsWorldTexSrvSlot(resolvedPtr->slot))
                    {
                        noteWorldTexSrvSlotDemand(
                            nativeCutoverState(),
                            resolvedPtr->slot,
                            activeDrawOwnerBit != 0u ? activeDrawOwnerBit : kWorldTexOwnerBitOtherAvatar,
                            requestedGoalDim);
                    }
                    return filterSlotForCaller(resolvedPtr->slot);
                }
            }

            auto& st = nativeCutoverState();
            const U32 curWorldTexCommitSerial = st.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
            U32 cachedSlot = 0u;
            U32 cachedExtent = 0u;
            bool persistFastReturnHit = false;
            bool persistMissBackoffHit = false;
            bool bc5RoleConflictDetected = false;
            auto itPersist = sPersistentTexKeyToSlotIdx.find(texKey);
            const U32 prevPersistGoalDim = (itPersist != sPersistentTexKeyToSlotIdx.end())
                ? itPersist->second.requestedGoalDim
                : 0u;
            if (itPersist != sPersistentTexKeyToSlotIdx.end())
            {
                const bool qualityGoalEscalated = requestedGoalDim > itPersist->second.requestedGoalDim;
                const U32 wi = itPersist->second.slotIdx;
                if (wi < kDirectNativeWorldTexSlotCount &&
                    st.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == texKey)
                {
                    (void)st.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire);
                    const bool bc5Mismatch =
                        !isNormalRole &&
                        (st.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM));
                    if (bc5Mismatch)
                    {
                        bc5RoleConflictDetected = true;
                    }
                    else
                    {
                        touchWorldTextureSlotForKey(wi, texKey);
                        cachedSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                        cachedExtent = st.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
                        if (isPriorityAvatarTex)
                        {
                            // R124 (Granskning 3.4): Keep demand tracking aligned with <=4 m
                            // priority 2048 requests so coverage-only demand shrink cannot fight
                            // priority avatar surfaces in a shrink/re-upgrade loop.
                            noteWorldTexWindowDemand(
                                st, wi,
                                activeDrawOwnerBit != 0u ? activeDrawOwnerBit : kWorldTexOwnerBitOtherAvatar,
                                requestedGoalDim);
                        }
                        const bool mipFeedbackNeedsUpgrade =
                            (cachedExtent < baseRequestedGoalDim) &&
                            (firedodoQueryWorldTexPoolGpuMipFeedback(wi) == 0u);
                        if (!qualityGoalEscalated &&
                            !mipFeedbackNeedsUpgrade &&
                            ((itPersist->second.knownTargetExtent > 0u &&
                              cachedExtent >= itPersist->second.knownTargetExtent) ||
                             (mFrameNum < itPersist->second.nextPollFrame &&
                              !isPriorityAvatarTex &&
                              itPersist->second.failCommitSerial == curWorldTexCommitSerial)))
                        {
                            persistFastReturnHit = true;
                        }
                    }
                }
                else if (wi == 0xFFFFFFFFu && !qualityGoalEscalated &&
                         itPersist->second.wasNormalRole == isNormalRole &&
                         mFrameNum < itPersist->second.nextPollFrame &&
                         (!isPriorityAvatarTex ||
                          (fetchedTex != nullptr && fetchedTex->isMissingAsset()) ||
                          ((mFrameNum & 3u) != 0u)) &&
                         itPersist->second.failCommitSerial == curWorldTexCommitSerial)
                {
                    persistMissBackoffHit = true;
                }
            }
            // Teleports restart the warmup clock. Pace streaming as soon as a live
            // camera moves, while retaining the arrival budget at rest.
            const bool interactiveMotion = isCameraMovingForBudget && !gSnapshot && !gCubeSnapshot && !gHeadlessClient;
            const bool allowWarmupBurst = inInitialWarmupWindow && !interactiveMotion;
            const bool postTeleportArrivalBoost = inInitialWarmupWindow && interactiveMotion;
            const bool steadyInteractiveTexBudget = !allowWarmupBurst && !gSnapshot && !gHeadlessClient;
            const bool enforceMovingTexColdBudget = isCameraMovingForBudget && steadyInteractiveTexBudget && !postTeleportArrivalBoost;
            // Give all avatar & animesh draws (including >4m animesh that keep distance-scaled goal
            // dims) the avatar admission/wall-time lane so static world scenery earlier in Step 2a
            // cannot exhaust coldMissWallLimitMs or warmBcnRequestsThisFrame before rigged models run.
            const bool isAvatarPriorityAdmission =
                isPriorityAvatarTex ||
                (activeDrawOwnerBit == kWorldTexOwnerBitSelfAvatar) ||
                (activeDrawOwnerBit == kWorldTexOwnerBitOtherAvatar);
            const double upgradeWallLimitMs = postTeleportArrivalBoost
                ? (isAvatarPriorityAdmission ? 3.5 : 2.5)
                : (enforceMovingTexColdBudget
                    ? (isAvatarPriorityAdmission ? 2.0 : 1.2)
                    : (isAvatarPriorityAdmission ? 3.2 : 2.4));
            const double coldMissWallLimitMs = postTeleportArrivalBoost
                ? (isAvatarPriorityAdmission ? 7.0 : 5.0)
                : (enforceMovingTexColdBudget
                    ? (isAvatarPriorityAdmission ? 4.0 : 2.5)
                    : (isAvatarPriorityAdmission ? 6.5 : 4.5));
            if (cachedSlot == 0u && !persistMissBackoffHit && !bc5RoleConflictDetected)
            {
                if (steadyInteractiveTexBudget && frameTexResolveWallMs >= coldMissWallLimitMs)
                {
                    sPersistentTexKeyToSlotIdx[texKey] = {
                        0xFFFFFFFFu,
                        0u,
                        mFrameNum + 2u + static_cast<U32>(texKey & 3u),
                        curWorldTexCommitSerial,
                        std::max<U32>(baseRequestedGoalDim, requestedGoalDim),
                        isNormalRole,
                        true};
                    cacheFrameTexture(0u, true);
                    return fallbackSlot;
                }
                const auto tMutexLookup0 = steadyInteractiveTexBudget
                    ? std::chrono::steady_clock::now()
                    : std::chrono::steady_clock::time_point{};
                {
                    std::unique_lock<std::mutex> lock(st.mutex, std::defer_lock);
                    if (interactiveMotion && !isAvatarPriorityAdmission && !requiresAlphaChannel && !activeDrawIsAlphaMaskOrFoliage)
                    {
                        if (!lock.try_lock())
                        {
                            // The worker may be replacing this slot. Leave the miss
                            // uncached so the next request can retry with its own priority.
                            return fallbackSlot;
                        }
                    }
                    else
                    {
                        lock.lock();
                    }
                    auto itMap = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(texKey));
                    if (itMap != st.directPresentWorldTexKeyToSlotIdx.end())
                    {
                        const U32 wi = itMap->second;
                        if (wi < kDirectNativeWorldTexSlotCount && st.directPresentWorldTexKey[wi] == texKey)
                        {
                            const bool bc5Mismatch =
                                !isNormalRole &&
                                (st.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM));
                            if (bc5Mismatch)
                            {
                                bc5RoleConflictDetected = true;
                            }
                            else
                            {
                                st.directPresentWorldTexKeyAtomic[wi].store(texKey, std::memory_order_release);
                                st.directPresentWorldTexLru[wi] = ++st.directPresentWorldTexLruClock;
                                cachedSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                                cachedExtent = st.directPresentWorldTexSrcExtent[wi];
                                sPersistentTexKeyToSlotIdx[texKey] = {
                                    wi, 0u, 0u, curWorldTexCommitSerial, requestedGoalDim, isNormalRole};
                            }
                        }
                    }
                    if (cachedSlot == 0u)
                    {
                        if (st.directPresentWantedTexKeyLastFrame.size() > 32768u)
                        {
                            for (auto itWanted = st.directPresentWantedTexKeyLastFrame.begin();
                                 itWanted != st.directPresentWantedTexKeyLastFrame.end();)
                            {
                                if (mFrameNum > 1800u && itWanted->second + 1800u < mFrameNum)
                                {
                                    itWanted = st.directPresentWantedTexKeyLastFrame.erase(itWanted);
                                }
                                else
                                {
                                    ++itWanted;
                                }
                            }
                            if (st.directPresentWantedTexKeyLastFrame.size() > 32768u)
                            {
                                st.directPresentWantedTexKeyLastFrame.clear();
                            }
                        }
                        st.directPresentWantedTexKeyLastFrame[static_cast<std::uintptr_t>(texKey)] = mFrameNum;
                    }
                }
                if (steadyInteractiveTexBudget)
                {
                    frameTexResolveWallMs += std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tMutexLookup0).count();
                }
            }

            const U32 feedbackPoolIdx = (cachedSlot != 0u)
                ? firedodoWorldTexSrvSlotToPoolIdx(cachedSlot)
                : kDirectNativeWorldTexSlotCount;
            const std::uint8_t gpuMinMip = (feedbackPoolIdx < kDirectNativeWorldTexSlotCount)
                ? firedodoQueryWorldTexPoolGpuMipFeedback(feedbackPoolIdx)
                : 0xFFu;
            requestedGoalDim = applyGpuMipFeedbackGoalAdjustment(
                baseRequestedGoalDim,
                kDirectNativeWorldTexDim,
                feedbackPoolIdx,
                cachedExtent,
                !isPriorityAvatarTex && !isTerrainBoost);
            const bool isCloseOrPriorityGoal =
                isPriorityAvatarTex || isTerrainBoost || (requestedGoalDim >= kDirectNativeWorldTexDim) || (gpuMinMip == 0u);
            const U32 progressiveStepDim = computeProgressiveStepGoalDim(
                requestedGoalDim,
                cachedExtent,
                isCloseOrPriorityGoal);
            const float progressiveStepVsize =
                static_cast<float>(progressiveStepDim) * static_cast<float>(progressiveStepDim);
            if (fetchedTex && fetchedTex->getMaxVirtualSize() < progressiveStepVsize)
            {
                fetchedTex->addTextureStats(progressiveStepVsize);
            }

            if (persistFastReturnHit)
            {
                cacheFrameTexture(cachedSlot);
                return filterSlotForCaller(cachedSlot);
            }
            if (persistMissBackoffHit)
            {
                cacheFrameTexture(0u, !requiresAlphaChannel);
                return fallbackSlot;
            }

            const U32 fullHeaderExtent = static_cast<U32>(std::max<S32>(tex->getFullWidth(), tex->getFullHeight()));
            const LLGLuint glTexId = tex->getTexName();
            const U32 maxDesiredDim = requestedGoalDim;
            const U32 targetFullExtent = (fullHeaderExtent > 0u)
                ? std::min<U32>(maxDesiredDim, fullHeaderExtent)
                : maxDesiredDim;
            const U32 curLoadedGlExtent = std::min<U32>(
                kDirectNativeWorldTexDim,
                static_cast<U32>(std::max<S32>(0, std::max<S32>(tex->getWidth(), tex->getHeight()))));
            const bool fastWarmupRetry = allowWarmupBurst || cachedSlot == 0u || cachedExtent <= 64u;

            if (cachedSlot != 0u && cachedExtent >= targetFullExtent)
            {
                const U32 slotIdx = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
                if (fetchedTex && fetchedTex->hasSavedRawImage() && !fetchedTex->hasCallbacks())
                {
                    fetchedTex->destroySavedRawImage();
                }
                if (slotIdx < kDirectNativeWorldTexSlotCount)
                {
                    sPersistentTexKeyToSlotIdx[texKey] = {
                        slotIdx, targetFullExtent, mFrameNum + 60u + static_cast<U32>(texKey & 63u), curWorldTexCommitSerial, std::max<U32>(baseRequestedGoalDim, requestedGoalDim), isNormalRole, false};
                }
                cacheFrameTexture(cachedSlot);
                return filterSlotForCaller(cachedSlot);
            }

            const bool hitUpgradeWallCap = (cachedSlot != 0u && frameTexResolveWallMs >= upgradeWallLimitMs);
            const bool hitColdMissWallCap = (cachedSlot == 0u && frameTexResolveWallMs >= coldMissWallLimitMs);
            if (steadyInteractiveTexBudget && (hitUpgradeWallCap || hitColdMissWallCap))
            {
                const U32 deferWi = (cachedSlot != 0u)
                    ? firedodoWorldTexSrvSlotToPoolIdx(cachedSlot)
                    : kDirectNativeWorldTexSlotCount;
                const U32 persistIdx = (deferWi < kDirectNativeWorldTexSlotCount) ? deferWi : 0xFFFFFFFFu;
                const U32 deferredGoalDim = (cachedSlot != 0u)
                    ? prevPersistGoalDim
                    : std::max<U32>(baseRequestedGoalDim, requestedGoalDim);
                sPersistentTexKeyToSlotIdx[texKey] = {
                    persistIdx,
                    0u,
                    mFrameNum + 2u + static_cast<U32>(texKey & 3u),
                    curWorldTexCommitSerial,
                    deferredGoalDim,
                    isNormalRole,
                    true};
                cacheFrameTexture(cachedSlot, true);
                return (cachedSlot != 0u) ? filterSlotForCaller(cachedSlot) : fallbackSlot;
            }
            struct FrameTexResolveWallScope
            {
                double* accumMs = nullptr;
                std::chrono::steady_clock::time_point start{};
                FrameTexResolveWallScope(bool track, double* outMs) noexcept
                    : accumMs(track ? outMs : nullptr)
                    , start(track ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{})
                {
                }
                ~FrameTexResolveWallScope()
                {
                    if (accumMs)
                    {
                        *accumMs += std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - start).count();
                    }
                }
            } frameTexResolveWallScope(steadyInteractiveTexBudget, &frameTexResolveWallMs);

            // Fast-Path A (#117 Section 4): Request warm pre-encoded disk BCn load for immutable grid assets
            // when resident slot extent < requestedGoalDim, bypassing JPEG2000 decode & CPU BCn encode.
            bool warmBcnLoadRequested = false;
            bool pressureCappedWarmSkip = false;
            const U32 baseMaxWarmBcnReqs = (allowWarmupBurst || gSnapshot || gHeadlessClient)
                ? 0xFFFFFFFFu
                : (postTeleportArrivalBoost
                    ? (isAvatarPriorityAdmission ? 64u : 32u)
                    : (enforceMovingTexColdBudget
                        ? (isAvatarPriorityAdmission ? 16u : 12u)
                        : (isAvatarPriorityAdmission ? 48u : 32u)));
            // Reserve dedicated headroom for completely missing slots (cachedSlot == 0, e.g. evicted
            // animesh/avatar/world textures) so resident mip-upgrade requests can never starve them.
            const U32 maxWarmBcnReqs =
                (baseMaxWarmBcnReqs == 0xFFFFFFFFu || cachedSlot != 0u)
                    ? baseMaxWarmBcnReqs
                    : (baseMaxWarmBcnReqs + (enforceMovingTexColdBudget ? 16u : 32u));
            const U32 activePressureMaxDim = firedodoGetD3D12WorldTexPressureMaxDim();
            if (!gSnapshot &&
                fetchedTex != nullptr &&
                cachedExtent < requestedGoalDim &&
                fetchedTex->getFTType() == FTT_DEFAULT &&
                !fetchedTex->needsToSaveRawImage() &&
                !fetchedTex->forSculpt() &&
                fetchedTex->getID().notNull() &&
                !LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(fetchedTex->getID()))
            {
                if (cachedSlot != 0u &&
                    activePressureMaxDim < kDirectNativeWorldTexDim &&
                    cachedExtent >= std::max<U32>(256u, activePressureMaxDim))
                {
                    // Already resident at or above the active VRAM pressure cap: skip no-op warm
                    // disk-cache calls and avoid burning warm-read budget or re-downloading J2C.
                    warmBcnLoadRequested = true;
                    pressureCappedWarmSkip = true;
                }
                else if (warmBcnRequestsThisFrame < maxWarmBcnReqs)
                {
                    bool enqueuedNewWarmRead = false;
                    warmBcnLoadRequested = firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(
                        fetchedTex->getID().mData,
                        texKey,
                        fetchedTex,
                        static_cast<S32>(requestedGoalDim),
                        isNormalRole,
                        &enqueuedNewWarmRead);
                    // Only charge actually newly enqueued disk reads against the per-frame budget;
                    // already-satisfied or already-in-flight warm holds must never starve missing slots.
                    if (enqueuedNewWarmRead) ++warmBcnRequestsThisFrame;
                }
                else
                {
                    // Its turn comes in a later frame. Left out, it would be downloaded and decoded although it is
                    // there ready-made.
                    warmBcnLoadRequested = firedodoMayHaveD3D12WorldBcnDiskCacheFile(
                        fetchedTex->getID().mData, texKey, isNormalRole);
                }
            }

            const bool usesReservedMaskParticleZoomQuota =
                isAvatarPriorityAdmission ||
                requiresAlphaChannel ||
                activeDrawIsAlphaMaskOrFoliage ||
                activeDrawIsParticle ||
                ((cachedSlot == 0u) && (requiresAlphaChannel || activeDrawIsAlphaMaskOrFoliage)) ||
                (!enforceMovingTexColdBudget &&
                 ((mIsZoomOrOrbitInspect && requestedGoalDim >= 256u) ||
                  (mCamZoomFactor > 1.15f && requestedGoalDim >= 512u)));
            if (enforceMovingTexColdBudget &&
                ((!isAvatarPriorityAdmission && movingTexColdResolveMs >= 2.0) ||
                 (isAvatarPriorityAdmission && cachedSlot != 0u && movingTexColdResolveMs >= 2.5)))
            {
                const U32 deferWi = (cachedSlot != 0u) ? firedodoWorldTexSrvSlotToPoolIdx(cachedSlot) : 0xFFFFFFFFu;
                const U32 persistIdx = (deferWi < kDirectNativeWorldTexSlotCount) ? deferWi : 0xFFFFFFFFu;
                sPersistentTexKeyToSlotIdx[texKey] = {
                    persistIdx,
                    0u,
                    mFrameNum + 2u + static_cast<U32>(texKey & 3u),
                    curWorldTexCommitSerial,
                    prevPersistGoalDim,
                    isNormalRole,
                    true};
                cacheFrameTexture(cachedSlot);
                return (cachedSlot != 0u) ? filterSlotForCaller(cachedSlot) : fallbackSlot;
            }
            struct MovingTexColdScope
            {
                double* accumMs = nullptr;
                std::chrono::steady_clock::time_point start{};
                MovingTexColdScope(bool track, double* outMs) noexcept
                    : accumMs(track ? outMs : nullptr)
                    , start(track ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{})
                {
                }
                ~MovingTexColdScope()
                {
                    if (accumMs)
                    {
                        *accumMs += std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - start).count();
                    }
                }
            } movingTexColdScope(enforceMovingTexColdBudget, &movingTexColdResolveMs);
            const U32 maxUploadsAllowed = postTeleportArrivalBoost
                ? (isAvatarPriorityAdmission ? 48u : 32u)
                : (enforceMovingTexColdBudget
                    ? (isAvatarPriorityAdmission ? 24u : 16u)
                    : (steadyInteractiveTexBudget
                        ? (isAvatarPriorityAdmission ? 32u : (usesReservedMaskParticleZoomQuota ? 28u : 24u))
                        : (isAvatarPriorityAdmission
                            ? (mMaxTextureUploadsPerFrame + 16u)
                            : (usesReservedMaskParticleZoomQuota ? mMaxTextureUploadsPerFrame : kBaseOpaqueUploadsPerFrame))));
            const U32 maxPollsAllowed = enforceMovingTexColdBudget
                ? (isAvatarPriorityAdmission ? 1536u : 512u)
                : (isAvatarPriorityAdmission
                    ? (mMaxTexturePollsPerFrame + 512u)
                    : (usesReservedMaskParticleZoomQuota ? mMaxTexturePollsPerFrame : kBaseOpaquePollsPerFrame));
            const bool isAlphaOnlyFormat = (tex->getPrimaryFormat() == GL_ALPHA);

            if (activeDrawIsParticle && cachedSlot != 0u)
            {
                const U32 pWi = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
                if (pWi < kDirectNativeWorldTexSlotCount)
                {
                    st.directPresentWorldTexLastUsedFrame[pWi] = mFrameNum;
                }
            }

            if (cachedSlot != 0u)
            {
                const U32 slotIdx = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
                const U32 persistIdx = (slotIdx < kDirectNativeWorldTexSlotCount) ? slotIdx : 0xFFFFFFFFu;
                const U32 minPollInterval = (cachedExtent <= 128u)
                    ? (allowWarmupBurst ? 1u : 2u)
                    : (allowWarmupBurst ? 3u : 8u);
                if (newTextureUploadsThisFrame >= maxUploadsAllowed ||
                    texturePollsThisFrame >= maxPollsAllowed)
                {
                    // RC-2A: Preserve prevPersistGoalDim when deferred by budget so qualityGoalEscalated stays true next frame!
                    sPersistentTexKeyToSlotIdx[texKey] = {
                        persistIdx, 0u, mFrameNum + 1u + (allowWarmupBurst ? 0u : static_cast<U32>(texKey & 3u)), curWorldTexCommitSerial, prevPersistGoalDim, isNormalRole, true};
                    cacheFrameTexture(cachedSlot);
                    return filterSlotForCaller(cachedSlot);
                }
                sPersistentTexKeyToSlotIdx[texKey] = {
                    persistIdx, 0u, mFrameNum + minPollInterval + (allowWarmupBurst ? 0u : static_cast<U32>(texKey & 7u)), curWorldTexCommitSerial, std::max<U32>(baseRequestedGoalDim, requestedGoalDim), isNormalRole, false};
            }
            else
            {
                const bool hasReadyRawCpuImg =
                    fetchedTex != nullptr &&
                    ((fetchedTex->getSavedRawImage() != nullptr &&
                      fetchedTex->getSavedRawImage()->getData() != nullptr &&
                      fetchedTex->getSavedRawImage()->getWidth() > 0) ||
                     (fetchedTex->getRawImage() != nullptr &&
                      fetchedTex->getRawImage()->getData() != nullptr &&
                      fetchedTex->getRawImage()->getWidth() > 0));
                const U64 steadyRawAsyncByteCap = (isPriorityAvatarTex || cachedSlot == 0u)
                    ? (6ull * 1024ull * 1024ull)
                    : (4ull * 1024ull * 1024ull);
                const bool allowRawReadyBypass =
                    hasReadyRawCpuImg &&
                    (allowWarmupBurst || gSnapshot || gHeadlessClient ||
                     (!enforceMovingTexColdBudget &&
                      rawAsyncBytesQueuedThisFrame < steadyRawAsyncByteCap &&
                      newTextureUploadsThisFrame < (maxUploadsAllowed + ((isPriorityAvatarTex || cachedSlot == 0u) ? 8u : 0u))));
                const U32 effFastCachePreviewCap = enforceMovingTexColdBudget ? 32u : kMaxFastCachePreviewsPerFrame;
                if (!allowRawReadyBypass &&
                    (newTextureUploadsThisFrame >= maxUploadsAllowed ||
                     texturePollsThisFrame >= maxPollsAllowed))
                {
                    if (!isAlphaOnlyFormat &&
                        fetchedTex != nullptr &&
                        !fetchedTex->isMissingAsset() &&
                        fastCachePreviewsThisFrame < effFastCachePreviewCap)
                    {
                        U32 previewSlot = 0u;
                        if (firedodoStageD3D12FastCachePreview(fetchedTex->getNativeCopyTextureResource(), previewSlot) &&
                            previewSlot != 0u)
                        {
                            ++fastCachePreviewsThisFrame;
                            const U32 previewWi = firedodoWorldTexSrvSlotToPoolIdx(previewSlot);
                            sPersistentTexKeyToSlotIdx[texKey] = {
                                (previewWi < kDirectNativeWorldTexSlotCount) ? previewWi : 0xFFFFFFFFu,
                                0u,
                                mFrameNum + 1u,
                                curWorldTexCommitSerial,
                                prevPersistGoalDim,
                                isNormalRole,
                                true};
                            cacheFrameTexture(previewSlot);
                            return filterSlotForCaller(previewSlot);
                        }
                    }
                    // RC-2A: Preserve prevPersistGoalDim when deferred by budget!
                    sPersistentTexKeyToSlotIdx[texKey] = {
                        0xFFFFFFFFu,
                        0u,
                        mFrameNum + (fastWarmupRetry ? 1u : (4u + static_cast<U32>(texKey & 3u))),
                        curWorldTexCommitSerial,
                        prevPersistGoalDim,
                        isNormalRole,
                        true};
                    cacheFrameTexture(0u);
                    return fallbackSlot;
                }
            }

            ++texturePollsThisFrame;

            const bool canTryNativeCpuTex = false;
            if (canTryNativeCpuTex)
            {
                firedodo_native::SkyTextureSnapshot texSnap{};
                const auto lookup = FiredodoRenderBridge::getInstance().requestNativeCpuTexture(tex, texSnap);
                if (lookup.reason == firedodo_native::TextureCopyMiss::Ready &&
                    texSnap.validate() == firedodo_native::SkyTextureCheck::Ready &&
                    !texSnap.mips.empty() &&
                    texSnap.format != firedodo_native::SkyTextureFormat::LinearRGBA32F &&
                    texSnap.mips[0].width > 0u &&
                    texSnap.mips[0].height > 0u)
                {
                    const std::size_t pixelCount =
                        static_cast<std::size_t>(texSnap.mips[0].width) * texSnap.mips[0].height;
                    const U32 snapComps = (pixelCount > 0u)
                        ? static_cast<U32>(texSnap.mips[0].bytes.size() / pixelCount)
                        : 0u;
                    const U32 snapExtent = std::min<U32>(
                        std::max<U32>(texSnap.mips[0].width, texSnap.mips[0].height),
                        kDirectNativeWorldTexDim);
                    if (snapComps >= 1u && snapComps <= 4u &&
                        texSnap.mips[0].bytes.size() >= pixelCount * snapComps &&
                        snapExtent > cachedExtent)
                    {
                        U32 uploadedSlot = fallbackSlot;
                        if (firedodoUploadNativeD3D12WorldTextureRGBA8(
                                texKey,
                                texSnap.mips[0].width,
                                texSnap.mips[0].height,
                                texSnap.mips[0].bytes.data(),
                                uploadedSlot,
                                false,
                                snapComps,
                                isAlphaOnlyFormat))
                        {
                            if (fetchedTex && fetchedTex->hasSavedRawImage() && !fetchedTex->hasCallbacks())
                            {
                                fetchedTex->destroySavedRawImage();
                            }
                            if (firedodoIsWorldTexSrvSlot(uploadedSlot))
                            {
                                sPersistentTexKeyToSlotIdx[texKey] = {
                                    firedodoWorldTexSrvSlotToPoolIdx(uploadedSlot),
                                    (snapExtent >= targetFullExtent) ? targetFullExtent : 0u,
                                    mFrameNum + ((snapExtent >= targetFullExtent) ? 60u : (fastWarmupRetry ? 2u : 8u)),
                                    st.worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                                    std::max<U32>(baseRequestedGoalDim, requestedGoalDim),
                                    isNormalRole,
                                    false};
                            }
                            ++newTextureUploadsThisFrame;
                            cacheFrameTexture(uploadedSlot);
                            return uploadedSlot;
                        }
                    }
                }
            }

            
            if (sRawReloadReqFrame != mFrameNum)
            {
                sRawReloadReqFrame = mFrameNum;
                sRawReloadReqCount = 0u;
                if (sLastRawReloadReqByKey.size() > 8192u)
                {
                    sLastRawReloadReqByKey.clear();
                }
            }

            // Fallback 1: read directly from decoded CPU LLImageRaw (saved raw, active raw, or aux raw image)
            LLImageRaw* rawImg = nullptr;
            bool rawImgFromSaved = false;
            if (fetchedTex)
            {
                rawImg = fetchedTex->getSavedRawImage();
                rawImgFromSaved = (rawImg != nullptr);
                if (!rawImg || !rawImg->getData() || rawImg->getWidth() <= 0 || rawImg->getHeight() <= 0)
                {
                    rawImg = fetchedTex->getRawImage();
                    rawImgFromSaved = false;
                }
                if ((!rawImg || !rawImg->getData() || rawImg->getWidth() <= 0 || rawImg->getHeight() <= 0) &&
                    glTexId == 0u &&
                    fetchedTex->getAuxRawImage() &&
                    fetchedTex->getAuxRawImage()->getComponents() >= 3)
                {
                    rawImg = const_cast<LLImageRaw*>(fetchedTex->getAuxRawImage());
                    rawImgFromSaved = false;
                }
            }

            if (rawImg)
            {
                bool uploadedFromRaw = false;
                bool queuedAsyncFromRaw = false;
                bool savedRawNoUpgrade = false;
                U32 uploadedRawExtent = 0u;
                U32 uploadedRawSlot = fallbackSlot;
                {
                    LLImageDataSharedLock rawLock(rawImg);
                    if (rawImg->getData() && rawImg->getWidth() > 0 && rawImg->getHeight() > 0)
                    {
                        const U32 rawW = static_cast<U32>(rawImg->getWidth());
                        const U32 rawH = static_cast<U32>(rawImg->getHeight());
                        const U32 rawExtent = std::min<U32>(std::max<U32>(rawW, rawH), kDirectNativeWorldTexDim);
                        const S8 comps = rawImg->getComponents();
                        const U8* rawData = rawImg->getData();
                        const std::size_t expectedRawBytes = static_cast<std::size_t>(rawW) * rawH * static_cast<std::size_t>(std::max<S8>(1, comps));
                        if (rawExtent > cachedExtent &&
                            comps >= 1 && comps <= 4 &&
                            static_cast<std::size_t>(rawImg->getDataSize()) >= expectedRawBytes)
                        {
                            if (activeStep2aProfile)
                            {
                                ++activeStep2aProfile->rawAdmissionAttempts;
                                activeStep2aProfile->rawInputBytesOffered += expectedRawBytes;
                            }
                            const Step2aCpuScope rawAdmission(activeStep2aProfile ? &activeStep2aProfile->rawAdmissionMs : nullptr);
                            const firedodo_step2a_raw::ScopedOffer rawWork(
                                activeStep2aProfile && mRawAdmissionWork ? &*mRawAdmissionWork : nullptr);
                            if (!gSnapshot &&
                                fetchedTex != nullptr &&
                                static_cast<std::size_t>(rawW) * static_cast<std::size_t>(rawH) >= 64u * 64u)
                            {
                                if (firedodoNotifyWorldTextureRawCreated(
                                        texKey,
                                        rawW,
                                        rawH,
                                        rawData,
                                        static_cast<U32>(comps),
                                        isAlphaOnlyFormat,
                                        isPriorityAvatarTex))
                                {
                                    ++newTextureUploadsThisFrame;
                                    rawAsyncBytesQueuedThisFrame += expectedRawBytes;
                                    queuedAsyncFromRaw = true;
                                    uploadedRawExtent = rawExtent;
                                }
                            }
                            else if (firedodoUploadNativeD3D12WorldTextureRGBA8(
                                         texKey,
                                         rawW,
                                         rawH,
                                         rawData,
                                         uploadedRawSlot,
                                         false,
                                         static_cast<U32>(comps),
                                         isAlphaOnlyFormat))
                            {
                                uploadedFromRaw = true;
                                uploadedRawExtent = rawExtent;
                            }
                        }
                        else if (cachedSlot != 0u && rawImgFromSaved && rawExtent <= cachedExtent)
                        {
                            savedRawNoUpgrade = true;
                        }
                    }
                }
                if (queuedAsyncFromRaw)
                {
                    if (fetchedTex && fetchedTex->hasSavedRawImage() && !fetchedTex->hasCallbacks() &&
                        uploadedRawExtent >= targetFullExtent)
                    {
                        fetchedTex->destroySavedRawImage();
                    }
                    sLastRawReloadReqByKey[texKey] = mFrameNum;
                    if (cachedSlot == 0u &&
                        !isAlphaOnlyFormat &&
                        fetchedTex &&
                        !fetchedTex->isMissingAsset() &&
                        fastCachePreviewsThisFrame < kMaxFastCachePreviewsPerFrame)
                    {
                        U32 previewSlot = 0u;
                        if (firedodoStageD3D12FastCachePreview(fetchedTex->getNativeCopyTextureResource(), previewSlot))
                        {
                            ++fastCachePreviewsThisFrame;
                            cachedSlot = previewSlot;
                        }
                    }
                    const U32 queuedPoolIdx = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
                    sPersistentTexKeyToSlotIdx[texKey] = {
                        (queuedPoolIdx < kDirectNativeWorldTexSlotCount) ? queuedPoolIdx : 0xFFFFFFFFu,
                        0u,
                        mFrameNum + (fastWarmupRetry ? 2u : 6u),
                        st.worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                        std::max<U32>(baseRequestedGoalDim, requestedGoalDim),
                        isNormalRole,
                        false};
                    cacheFrameTexture(cachedSlot, true);
                    return filterSlotForCaller(cachedSlot);
                }
                if (uploadedFromRaw)
                {
                    if (fetchedTex && fetchedTex->hasSavedRawImage() && !fetchedTex->hasCallbacks() &&
                        uploadedRawExtent >= targetFullExtent)
                    {
                        fetchedTex->destroySavedRawImage();
                    }
                    if (firedodoIsWorldTexSrvSlot(uploadedRawSlot))
                    {
                        sPersistentTexKeyToSlotIdx[texKey] = {
                            firedodoWorldTexSrvSlotToPoolIdx(uploadedRawSlot),
                            (uploadedRawExtent >= targetFullExtent) ? targetFullExtent : 0u,
                            mFrameNum + ((uploadedRawExtent >= targetFullExtent) ? 60u : (fastWarmupRetry ? 2u : 8u)),
                            st.worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                            std::max<U32>(baseRequestedGoalDim, requestedGoalDim),
                            isNormalRole,
                            false};
                    }
                    ++newTextureUploadsThisFrame;
                    cacheFrameTexture(uploadedRawSlot);
                    return uploadedRawSlot;
                }
                if (savedRawNoUpgrade && fetchedTex && fetchedTex->hasSavedRawImage() && !fetchedTex->hasCallbacks() &&
                    cachedExtent >= targetFullExtent)
                {
                    fetchedTex->destroySavedRawImage();
                }
            }

            if (!warmBcnLoadRequested &&
                fetchedTex &&
                (fetchedTex->getDiscardLevel() >= 0 ||
                 (cachedSlot == 0u && !fetchedTex->isMissingAsset() &&
                  fetchedTex->getFullWidth() > 0 && fetchedTex->getFullHeight() > 0)) &&
                (cachedSlot == 0u || (curLoadedGlExtent > cachedExtent && cachedExtent < targetFullExtent)) &&
                !fetchedTex->isFetching() &&
                !fetchedTex->needsToSaveRawImage())
            {
                // Round 9.1: Exponential per-key reload cooldown so textures that stay at cachedSlot == 0
                // (e.g. coarse preview / already-staged no-op) do not trigger a stationary CPU reload &
                // disk-cache miss storm every 24 frames.
                static thread_local std::unordered_map<U64, U32> sRawReloadAttemptsByKey;
                if (sLastRawReloadReqByKey.empty() && !sRawReloadAttemptsByKey.empty())
                {
                    sRawReloadAttemptsByKey.clear();
                }
                else if (sRawReloadAttemptsByKey.size() > 8192u)
                {
                    sRawReloadAttemptsByKey.clear();
                }
                const U32 maxRawReloadsPerFrame = allowWarmupBurst ? 512u : 256u;
                const U64 baseReloadCooldownFrames = (allowWarmupBurst || cachedExtent <= 256u) ? 24u : 120u;
                if (sRawReloadReqCount < maxRawReloadsPerFrame)
                {
                    const auto itAtt = sRawReloadAttemptsByKey.find(texKey);
                    const U32 prevAttempts = (itAtt != sRawReloadAttemptsByKey.end()) ? itAtt->second : 0u;
                    const U64 backoffShift = (allowWarmupBurst || cachedSlot != 0u)
                        ? 0u
                        : std::min<U64>(prevAttempts, 5u);
                    const U64 rawReloadCooldownFrames = baseReloadCooldownFrames << backoffShift;
                    auto itReq = sLastRawReloadReqByKey.find(texKey);
                    if (itReq == sLastRawReloadReqByKey.end() || mFrameNum > itReq->second + rawReloadCooldownFrames)
                    {
                        sLastRawReloadReqByKey[texKey] = mFrameNum;
                        if (cachedSlot == 0u && !allowWarmupBurst && prevAttempts < 32u)
                        {
                            sRawReloadAttemptsByKey[texKey] = prevAttempts + 1u;
                        }
                        else if (cachedSlot != 0u && itAtt != sRawReloadAttemptsByKey.end())
                        {
                            sRawReloadAttemptsByKey.erase(itAtt);
                        }
                        ++sRawReloadReqCount;
                        const U32 stepTargetDim = std::max<U32>(progressiveStepDim, std::min<U32>(curLoadedGlExtent, targetFullExtent));
                        S32 desiredRawDiscard = std::max<S32>(0, fetchedTex->getDiscardLevel());
                        const S32 fw = fetchedTex->getFullWidth();
                        const S32 fh = fetchedTex->getFullHeight();
                        while (desiredRawDiscard < MAX_DISCARD_LEVEL &&
                               ((fw >> desiredRawDiscard) > static_cast<S32>(stepTargetDim) ||
                                (fh >> desiredRawDiscard) > static_cast<S32>(stepTargetDim)))
                        {
                            ++desiredRawDiscard;
                        }
                        fetchedTex->forceToSaveRawImage(desiredRawDiscard, 2.0f);
                    }
                }
            }

            // Stage a 4-channel RGBA FastCache preview while async fetch, warm BCn load, or raw recovery is in flight.
            if (fetchedTex && cachedSlot == 0u && !isAlphaOnlyFormat &&
                !fetchedTex->isMissingAsset() &&
                fastCachePreviewsThisFrame < kMaxFastCachePreviewsPerFrame &&
                (warmBcnLoadRequested || fetchedTex->getDiscardLevel() < 0 || fetchedTex->isFetching() || fetchedTex->needsToSaveRawImage()))
            {
                U32 previewSlot = 0u;
                if (firedodoStageD3D12FastCachePreview(fetchedTex->getNativeCopyTextureResource(), previewSlot))
                {
                    const U32 prevPoolIdx = firedodoWorldTexSrvSlotToPoolIdx(previewSlot);
                    sPersistentTexKeyToSlotIdx[texKey] = {
                        (prevPoolIdx < kDirectNativeWorldTexSlotCount) ? prevPoolIdx : 0xFFFFFFFFu,
                        0u,
                        mFrameNum + 2u,
                        st.worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                        std::max<U32>(baseRequestedGoalDim, requestedGoalDim),
                        isNormalRole,
                        false};
                    ++fastCachePreviewsThisFrame;
                    cacheFrameTexture(previewSlot);
                    return previewSlot;
                }
            }

            if (warmBcnLoadRequested)
            {
                const U32 warmPoolIdx = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
                const U32 warmRetryDelay = pressureCappedWarmSkip
                    ? (30u + static_cast<U32>(texKey & 15u))
                    : (fastWarmupRetry ? 2u : 4u);
                sPersistentTexKeyToSlotIdx[texKey] = {
                    (warmPoolIdx < kDirectNativeWorldTexSlotCount) ? warmPoolIdx : 0xFFFFFFFFu,
                    0u,
                    mFrameNum + warmRetryDelay,
                    st.worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                    std::max<U32>(baseRequestedGoalDim, requestedGoalDim),
                    isNormalRole,
                    false};
                cacheFrameTexture(cachedSlot, true);
                return filterSlotForCaller(cachedSlot);
            }

            // Fallback 2: for non-fetched procedural/dynamic/local textures (fetchedTex == nullptr),
            // consume staged RGBA8 bytes from NativeD3D12UiEngine (pure D3D12 CPU staging / GPU readback).
            if (fetchedTex == nullptr &&
                glTexId != 0u &&
                (cachedSlot == 0u || curLoadedGlExtent > cachedExtent) &&
                kDirectNativeWorldTexDim > cachedExtent)
            {
                static thread_local std::vector<std::uint8_t> sStagedUiTexReadBuf;
                U32 stagedW = 0u;
                U32 stagedH = 0u;
                firedodo_native_media::WorldBackingRead mediaRead;
                const LLImageGL* mediaBacking = !gSnapshot && !gCubeSnapshot &&
                    tex->isViewerMediaTexture() && !isSelectedWorldMedia(tex)
                    ? tex->getGLTexture() : nullptr;
                const bool copiedMedia = mediaBacking &&
                    firedodo_native_media::copyWorldBacking(*mediaBacking, mediaRead, sStagedUiTexReadBuf);
                if (copiedMedia)
                {
                    stagedW = mediaRead.width;
                    stagedH = mediaRead.height;
                }
                if ((copiedMedia || firedodoCopyNativeUiStagedTextureRGBA8(glTexId, stagedW, stagedH, sStagedUiTexReadBuf)) &&
                    stagedW > 0u && stagedH > 0u && stagedW <= 4096u && stagedH <= 4096u)
                {
                    const U32 stagedExtent = std::min<U32>(std::max<U32>(stagedW, stagedH), kDirectNativeWorldTexDim);
                    if (stagedExtent > cachedExtent)
                    {
                        U32 uploadedSlot = fallbackSlot;
                        const bool uploadedOk = firedodoUploadNativeD3D12WorldTextureRGBA8(
                            texKey,
                            stagedW,
                            stagedH,
                            sStagedUiTexReadBuf.data(),
                            uploadedSlot,
                            false,
                            4u,
                            isAlphaOnlyFormat);
                        if (sStagedUiTexReadBuf.capacity() > 1024u * 1024u)
                        {
                            std::vector<std::uint8_t>().swap(sStagedUiTexReadBuf);
                        }
                        if (uploadedOk)
                        {
                            if (copiedMedia)
                                firedodo_native_media::bindWorldBacking(*mediaBacking, mediaRead, texKey, uploadedSlot);
                            if (firedodoIsWorldTexSrvSlot(uploadedSlot))
                            {
                                sPersistentTexKeyToSlotIdx[texKey] = {
                                    firedodoWorldTexSrvSlotToPoolIdx(uploadedSlot),
                                    (stagedExtent >= targetFullExtent) ? targetFullExtent : 0u,
                                    mFrameNum + ((stagedExtent >= targetFullExtent) ? 60u : (fastWarmupRetry ? 2u : 8u)),
                                    st.worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                                    std::max<U32>(baseRequestedGoalDim, requestedGoalDim),
                                    isNormalRole,
                                    false};
                            }
                            ++newTextureUploadsThisFrame;
                            cacheFrameTexture(uploadedSlot);
                            return uploadedSlot;
                        }
                    }
                }
            }

            if (cachedSlot != 0u)
            {
                cacheFrameTexture(cachedSlot);
                return filterSlotForCaller(cachedSlot);
            }
            sPersistentTexKeyToSlotIdx[texKey] = {
                0xFFFFFFFFu,
                0u,
                mFrameNum + (fastWarmupRetry ? 2u : 12u),
                st.worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                std::max<U32>(baseRequestedGoalDim, requestedGoalDim),
                isNormalRole,
                false};
            cacheFrameTexture(0u, !requiresAlphaChannel);
            return fallbackSlot;
    }

    U32 SceneWorldTexResolver::resolveWorldTextureSrvSlot(
        LLViewerTexture* tex,
        U32 fallbackSlot,
        bool isPriorityAvatarTex,
        U32 qualityGoalDim,
        bool isGltfNormal,
        bool requiresAlphaChannel)
    {
        auto* const activeStep2aProfile = mActiveStep2aProfilePtr ? *mActiveStep2aProfilePtr : nullptr;
            if (activeStep2aProfile) ++activeStep2aProfile->textureResolves;
            const Step2aCpuScope textureResolution(activeStep2aProfile ? &activeStep2aProfile->textureResolveMs : nullptr);
            if (isSelectedWorldMedia(tex))
            {
                const U64 owner = tex->getNativeCopyTextureResource();
                if (owner && owner != triedWorldMediaOwner)
                {
                    triedWorldMediaOwner = owner;
                    harvestedWorldMediaSlot = 0u;
                    const auto* media = LLViewerMedia::getInstance()->getMediaImplFromTextureID(tex->getID());
                    if (const auto* frame = media ? media->getNativeWorldFrame(owner) : nullptr)
                        stageWorldMediaFrame(owner, frame->epoch, frame->revision, frame->width, frame->height,
                            frame->bgra, harvestedWorldMediaSlot, harvestedWorldMediaKey);
                }
                if (harvestedWorldMediaSlot && owner == triedWorldMediaOwner)
                {
                    mHarvestedTextureKeys->note(harvestedWorldMediaSlot, harvestedWorldMediaKey);
                    return harvestedWorldMediaSlot;
                }
            }
            const U64 expectedKey = worldTextureKeyForTex(tex);
            bool pureNormalRole = false;
            if (sceneBc5Trial && !gSnapshot && tex)
            {
                const U64 key = tex->getNativeCopyTextureResource();
                const auto role = (earlyBc5Roles && isGltfNormal)
                    ? firedodoClassifyWorldBc5FaceUse(*tex)
                    : firedodo_d3d12_bc5::RawRole::Unknown;
                pureNormalRole = isGltfNormal && (role != firedodo_d3d12_bc5::RawRole::FullChannels);
                if (key != 0u)
                {
                    const std::uint8_t roleBit = pureNormalRole ? 2u : 1u;
                    std::uint8_t& notedBits = sFrameBc5RoleNoted[key];
                    if ((notedBits & roleBit) == 0u)
                    {
                        notedBits |= roleBit;
                        if (!pureNormalRole)
                        {
                            firedodoNoteWorldBc5TrialUse(key, false, true);
                        }
                        else if (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                                 tex->getType() == LLViewerTexture::LOD_TEXTURE)
                        {
                            const S32 fullExtent = std::max(tex->getFullWidth(), tex->getFullHeight());
                            if (fullExtent == 0 || fullExtent >= 64)
                            {
                                const U32 trial = firedodoNoteWorldBc5TrialUse(key, true, true);
                                firedodoRememberWorldBc5TrialTexture(trial, tex);
                            }
                        }
                        else
                        {
                            firedodoNoteWorldBc5TrialUse(key, true, true);
                        }
                    }
                }
            }
            else if (mBc5TrialTexture.notNull() && tex && tex->getID() == mBc5TrialTexture)
            {
                firedodoNoteWorldBc5TrialUse(tex->getNativeCopyTextureResource(), isGltfNormal);
            }
            const bool traceLookup = traceWorldTextureDemand && tex && expectedKey != 0u;
            if (traceLookup)
                firedodoTraceWorldTextureDemand(tex->getID(), expectedKey, UINT32_MAX);
            const U32 slot = resolveWorldTextureSrvSlotImpl(
                tex, fallbackSlot, isPriorityAvatarTex, qualityGoalDim, requiresAlphaChannel, pureNormalRole || isGltfNormal);
            if (firedodoIsWorldTexSrvSlot(slot))
            {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
                const bool isTerrain =
                    tex &&
                    (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                     tex->getType() == LLViewerTexture::LOD_TEXTURE) &&
                    static_cast<LLViewerFetchedTexture*>(tex)->getBoostLevel() == LLGLTexture::BOOST_TERRAIN;
                const std::uint8_t winOwner = isTerrain
                    ? kWorldTexOwnerBitTerrain
                    : (activeDrawOwnerBit != 0u
                           ? activeDrawOwnerBit
                           : (isPriorityAvatarTex ? kWorldTexOwnerBitOtherAvatar : kWorldTexOwnerBitWorld));
                U32 winGoal = (winOwner == kWorldTexOwnerBitSelfAvatar || isTerrain)
                    ? kDirectNativeWorldTexDim
                    : (activeDrawScreenGoalDim != 0u
                           ? std::clamp<U32>(activeDrawScreenGoalDim, 64u, kDirectNativeWorldTexDim)
                           : (qualityGoalDim != 0u
                                  ? std::clamp<U32>(qualityGoalDim, 64u, kDirectNativeWorldTexDim)
                                  : 1024u));
                if (!isTerrain &&
                    winOwner != kWorldTexOwnerBitSelfAvatar &&
                    winOwner != kWorldTexOwnerBitOtherAvatar &&
                    wi < kDirectNativeWorldTexSlotCount)
                {
                    const U32 resExt =
                        nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
                    winGoal = applyGpuMipFeedbackGoalAdjustment(
                        winGoal, kDirectNativeWorldTexDim, wi, resExt, !activeDrawIsAlphaMaskOrFoliage);
                }
                noteWorldTexWindowDemand(nativeCutoverState(), wi, winOwner, winGoal);
            }
            // Throttled (<= 16/frame) RGBA8 -> BC5 upgrade for pure normal-map slots staged before normal role was seen.
            if (sceneBc5Trial &&
                !gSnapshot &&
                pureNormalRole &&
                bc5Rgba8UpgradesThisFrame < 16u &&
                firedodoIsWorldTexSrvSlot(slot) &&
                tex &&
                (tex->getType() == LLViewerTexture::FETCHED_TEXTURE || tex->getType() == LLViewerTexture::LOD_TEXTURE))
            {
                auto* fetchedNorm = static_cast<LLViewerFetchedTexture*>(tex);
                const U64 normKey = fetchedNorm->getNativeCopyTextureResource();
                if (normKey != 0u &&
                    fetchedNorm->getDiscardLevel() >= 0 &&
                    !fetchedNorm->isFetching() &&
                    !fetchedNorm->needsToSaveRawImage() &&
                    !fetchedNorm->isMissingAsset())
                {
                    auto itUp = sLastBc5UpgradeReqByKey.find(normKey);
                    if (itUp == sLastBc5UpgradeReqByKey.end() || mFrameNum > itUp->second + 180u)
                    {
                        bool slotIsRgba8 = false;
                        U32 slotSrcExt = 0u;
                        {
                            auto& stNorm = nativeCutoverState();
                            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
                            std::unique_lock<std::mutex> lock(stNorm.mutex, std::try_to_lock);
                            if (lock.owns_lock())
                            {
                                slotIsRgba8 = wi < kDirectNativeWorldTexSlotCount &&
                                    stNorm.directPresentWorldTexKey[wi] == normKey &&
                                    stNorm.directPresentWorldTexFormat[wi] == DXGI_FORMAT_R8G8B8A8_UNORM &&
                                    stNorm.directPresentWorldTexWidth[wi] >= 64u &&
                                    stNorm.directPresentWorldTexHeight[wi] >= 64u;
                                if (slotIsRgba8)
                                {
                                    slotSrcExt = stNorm.directPresentWorldTexSrcExtent[wi];
                                }
                                sLastBc5UpgradeReqByKey[normKey] = mFrameNum;
                            }
                        }
                        if (slotIsRgba8)
                        {
                            S32 discard = std::max<S32>(0, fetchedNorm->getDiscardLevel());
                            const U32 fullExt = static_cast<U32>(std::max<S32>(0, std::max(fetchedNorm->getFullWidth(), fetchedNorm->getFullHeight())));
                            const U32 wantExt = std::max<U32>(64u, slotSrcExt);
                            while (discard > 0 && fullExt > 0u && (fullExt >> discard) < wantExt)
                            {
                                --discard;
                            }
                            fetchedNorm->forceToSaveRawImage(discard, 2.0f);
                            ++bc5Rgba8UpgradesThisFrame;
                        }
                    }
                }
            }
            // This API has no intended key for a world-slot fallback.
            const bool unknownWorldFallback = slot == fallbackSlot && firedodoIsWorldTexSrvSlot(fallbackSlot);
            mHarvestedTextureKeys->note(slot, unknownWorldFallback ? 0u : expectedKey);
            if (traceLookup)
            {
                firedodoTraceWorldTextureDemand(tex->getID(), expectedKey, unknownWorldFallback ? 0u : slot);
            }
            return slot;
    }

    bool SceneWorldTexResolver::texSlotIsMaskedByKey(U32 srvSlot, U64 expectedKey) noexcept
    {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount)
            {
                return false;
            }
            auto& stMask = nativeCutoverState();
            const U64 curKey = stMask.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
            if (curKey == 0u || (expectedKey != 0u && curKey != expectedKey))
            {
                return false;
            }
            const bool flag = stMask.directPresentWorldTexHasAlphaAtomic[wi].load(std::memory_order_acquire) != 0u;
            return flag && stMask.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == curKey;
    }

    bool SceneWorldTexResolver::texSlotIsFullyTransparentByKey(U32 srvSlot, U64 expectedKey) noexcept
    {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount)
            {
                return false;
            }
            auto& stTransp = nativeCutoverState();
            const U64 curKey = stTransp.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
            if (curKey == 0u || (expectedKey != 0u && curKey != expectedKey))
            {
                return false;
            }
            if (stTransp.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire) < 128u)
            {
                return false;
            }
            const bool flag = stTransp.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire);
            return flag && stTransp.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == curKey;
    }

    bool SceneWorldTexResolver::texSlotHasAlphaChannelByKey(U32 srvSlot, U64 expectedKey, const LLViewerTexture* optTex) noexcept
    {
            if (srvSlot <= 2u)
            {
                return false;
            }
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount)
            {
                return false;
            }
            auto& stAlpha = nativeCutoverState();
            const U64 curKey = stAlpha.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
            if (curKey == 0u || (expectedKey != 0u && curKey != expectedKey))
            {
                return false;
            }
            // Reject unsubmitted slots and 16x16 FastCache preview slots (whose SrcExtentAtomic == 0).
            if (stAlpha.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire) == 0u)
            {
                return false;
            }
            const std::uint16_t fmt = stAlpha.directPresentWorldTexFormat[wi];
            bool hasAlphaFmt = false;
            if (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_BC3_UNORM) ||
                fmt == static_cast<std::uint16_t>(DXGI_FORMAT_BC3_UNORM_SRGB))
            {
                hasAlphaFmt = true;
            }
            else if (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_BC7_UNORM) ||
                     fmt == static_cast<std::uint16_t>(DXGI_FORMAT_BC7_UNORM_SRGB))
            {
                hasAlphaFmt =
                    firedodoWorldTexPoolHasSemiAlpha(wi) ||
                    stAlpha.directPresentWorldTexHasAlphaAtomic[wi].load(std::memory_order_acquire) != 0u ||
                    stAlpha.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire) != 0u;
            }
            else if (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_R8G8B8A8_UNORM) ||
                     fmt == static_cast<std::uint16_t>(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB))
            {
                if ((stAlpha.hasWorldMediaSlots && stAlpha.worldMediaSlots.test(wi)) ||
                    (optTex && (optTex->isViewerMediaTexture() || optTex->getComponents() == 3)))
                {
                    return false;
                }
                hasAlphaFmt =
                    firedodoWorldTexPoolHasSemiAlpha(wi) ||
                    stAlpha.directPresentWorldTexHasAlphaAtomic[wi].load(std::memory_order_acquire) != 0u ||
                    stAlpha.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire) != 0u;
            }
            return hasAlphaFmt && stAlpha.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == curKey;
    }

    bool SceneWorldTexResolver::texSlotIsVerifiedOpaqueBc1ByKey(
        U32 srvSlot, U64 expectedKey, const LLViewerTexture* optTex, bool versionInUseIsEnough) noexcept
    {
            if (srvSlot <= 2u)
            {
                return false;
            }
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount)
            {
                return false;
            }
            auto& stAlpha = nativeCutoverState();
            const U64 curKey = stAlpha.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
            if (curKey == 0u || (expectedKey != 0u && curKey != expectedKey))
            {
                return false;
            }
            if (!versionInUseIsEnough)
            {
                const U32 srcExt = stAlpha.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
                if (srcExt == 0u)
                {
                    return false;
                }
                const U32 fullExt = optTex
                    ? static_cast<U32>(std::max<S32>(optTex->getFullWidth(), optTex->getFullHeight()))
                    : 0u;
                if (srcExt < 128u && (fullExt == 0u || srcExt < fullExt))
                {
                    return false;
                }
            }
            const std::uint16_t fmt = stAlpha.directPresentWorldTexFormat[wi];
            const bool isOpaqueCapableFmt =
                (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_BC1_UNORM)) ||
                (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_BC1_UNORM_SRGB)) ||
                (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_BC7_UNORM)) ||
                (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_BC7_UNORM_SRGB)) ||
                (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_R8G8B8A8_UNORM)) ||
                (fmt == static_cast<std::uint16_t>(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB));
            if (!isOpaqueCapableFmt)
            {
                return false;
            }
            if (firedodoWorldTexPoolHasSemiAlpha(wi) ||
                stAlpha.directPresentWorldTexHasAlphaAtomic[wi].load(std::memory_order_acquire) != 0u ||
                stAlpha.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire) != 0u)
            {
                return false;
            }
            return stAlpha.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == curKey;
    }

    bool SceneWorldTexResolver::alphaDrawIsSolidByKey(
        U32 kind, float cutoff, U32 srvSlot, U64 expectedKey, const LLViewerTexture* tex) noexcept
    {
            if (tex == nullptr || isBuiltInInvisibleTexture(tex))
            {
                return false;
            }
            if (kind == 2u)
            {
                return texSlotIsVerifiedOpaqueBc1ByKey(srvSlot, expectedKey, tex);
            }
            // The least a texel without a hole can come to: 252/255 from the texture, 0.995 from the face and
            // 254/255 from the vertices. A material may ask for more, even for more than 1, and cut everything.
            constexpr float kLeastSolidAlpha = 0.979f;
            // The alpha test reads the version in the slot, so that version decides, also while it is still small.
            // The surface then does not change its light when the full version arrives.
            return kind == 1u && cutoff <= kLeastSolidAlpha &&
                texSlotIsVerifiedOpaqueBc1ByKey(srvSlot, expectedKey, tex, true);
    }

    bool SceneWorldTexResolver::worldTextureIsSolid(const LLViewerTexture* tex) noexcept
    {
            const U64 texKey = worldTextureKeyForTex(tex);
            if (texKey == 0u || isBuiltInInvisibleTexture(tex))
            {
                return false;
            }
            const auto known = sPersistentTexKeyToSlotIdx.find(texKey);
            return known != sPersistentTexKeyToSlotIdx.end() &&
                known->second.slotIdx < kDirectNativeWorldTexSlotCount &&
                texSlotIsVerifiedOpaqueBc1ByKey(
                    firedodoWorldTexPoolIdxToSrvSlot(known->second.slotIdx), texKey, tex, true);
    }

    bool SceneWorldTexResolver::texSlotIsMasked(U32 srvSlot) const noexcept
    {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount)
            {
                return false;
            }
            auto& stMask = nativeCutoverState();
            if (!mHarvestedTextureKeys ||
                !mHarvestedTextureKeys->matchesWorldSlotKey(srvSlot,
                    stMask.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire)))
            {
                return false;
            }
            const bool flag = stMask.directPresentWorldTexHasAlphaAtomic[wi].load(std::memory_order_acquire) != 0u;
            return mHarvestedTextureKeys->matchesWorldSlotKey(srvSlot,
                stMask.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire)) && flag;
    }

    bool SceneWorldTexResolver::texSlotIsFullyTransparent(U32 srvSlot) const noexcept
    {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount)
            {
                return false;
            }
            auto& stTransp = nativeCutoverState();
            if (!mHarvestedTextureKeys ||
                !mHarvestedTextureKeys->matchesWorldSlotKey(srvSlot,
                    stTransp.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire)))
            {
                return false;
            }
            // Never cull any rigged or unrigged surface from a FastCache preview (0) or coarse mip (< 128).
            if (stTransp.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire) < 128u)
            {
                return false;
            }
            const bool flag = stTransp.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire);
            return mHarvestedTextureKeys->matchesWorldSlotKey(srvSlot,
                stTransp.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire)) && flag;
    }

    bool SceneWorldTexResolver::texSlotHasAlphaChannel(U32 srvSlot, const LLViewerTexture* optTex) const noexcept
    {
            if (srvSlot <= 2u)
            {
                return false;
            }
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount)
            {
                return false;
            }
            auto& stAlpha = nativeCutoverState();
            const U64 curKey = stAlpha.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
            if (!mHarvestedTextureKeys || !mHarvestedTextureKeys->matchesWorldSlotKey(srvSlot, curKey))
            {
                return false;
            }
            return texSlotHasAlphaChannelByKey(srvSlot, curKey, optTex);
    }

    bool SceneWorldTexResolver::alphaDrawIsSolid(
        U32 kind, float cutoff, U32 srvSlot, const LLViewerTexture* tex) const noexcept
    {
            if (srvSlot <= 2u)
            {
                return false;
            }
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount)
            {
                return false;
            }
            auto& stAlpha = nativeCutoverState();
            const U64 curKey = stAlpha.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
            if (!mHarvestedTextureKeys || !mHarvestedTextureKeys->matchesWorldSlotKey(srvSlot, curKey))
            {
                return false;
            }
            return alphaDrawIsSolidByKey(kind, cutoff, srvSlot, curKey, tex);
    }

    bool SceneWorldTexResolver::isBuiltInInvisibleTexture(const LLViewerTexture* tex) noexcept
    {
        return tex != nullptr && isBuiltInInvisibleTexId(tex->getID());
    }
} // namespace firedodo_d3d12_scene
