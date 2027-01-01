// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_texture_resolver_internal.h
 * @brief World texture SRV slot resolution, upload budgeting, and alpha/mask classification (M4c).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_scene_pass_common_internal.h"
#include "firedodo_step2a_raw_admission_profile.h"
#include "lluuid.h"

#include <array>
#include <cstdint>

class LLViewerTexture;

namespace firedodo_d3d12_scene
{
    struct SceneWorldTexResolverInit
    {
        std::array<float, 3> camOriginArr{};
        float camZoomFactor = 1.0f;
        U32 viewportHeight = 1u;
        float projMat5 = 1.0f;
        U32 frameNum = 0u;
        bool isZoomOrOrbitInspect = false;
        U32 maxTextureUploadsPerFrame = 64u;
        U32 maxTexturePollsPerFrame = 4096u;
        firedodo_d3d12_cutover::D3D12SceneTextureKeyPacket* harvestedTextureKeys = nullptr;
        U32* frameVisibleAlphaMaskMarkedCount = nullptr;
        U32* frameNeighborAlphaBoostedCount = nullptr;
        firedodo_d3d12_cutover::D3D12Step2aResolutionProfile** activeStep2aProfilePtr = nullptr;
        firedodo_step2a_raw::Work* rawAdmissionWork = nullptr;
    };

    class SceneWorldTexResolver
    {
    public:
        explicit SceneWorldTexResolver(const SceneWorldTexResolverInit& init);

        double curSceneElapsedSec = 0.0;
        bool inInitialWarmupWindow = false;
        bool isCameraMovingForBudget = false;
        bool sceneBc5Trial = false;
        bool earlyBc5Roles = false;
        bool traceWorldTextureDemand = false;
        LLUUID selectedWorldMedia;
        U32 activeDrawScreenGoalDim = 0u;
        std::uint8_t activeDrawOwnerBit = firedodo_d3d12_cutover::kWorldTexOwnerBitWorld;
        bool activeDrawIsAlphaMaskOrFoliage = false;
        bool activeDrawIsParticle = false;
        U32 newTextureUploadsThisFrame = 0u;
        U32 texturePollsThisFrame = 0u;
        U32 fastCachePreviewsThisFrame = 0u;
        U32 warmBcnRequestsThisFrame = 0u;
        U64 rawAsyncBytesQueuedThisFrame = 0u;
        U32 bc5Rgba8UpgradesThisFrame = 0u;
        double movingTexColdResolveMs = 0.0;
        double frameTexResolveWallMs = 0.0;
        U64 triedWorldMediaOwner = 0u;
        U32 harvestedWorldMediaSlot = 0u;
        U64 harvestedWorldMediaKey = 0u;
        float screenProjPixelsPerMeterAt1m = 1.0f;

        U32 ensureSoftParticleFallbackSlot() noexcept;
        static U32 applyGpuMipFeedbackGoalAdjustment(
            U32 baseGoalDim,
            U32 maxCapDim,
            U32 worldTexPoolIdx,
            U32 residentExtent,
            bool allowAdjust = true) noexcept;
        U32 computeScreenCoverageGoalDim(
            float distSq,
            float worldRadius,
            U32 maxCapDim,
            bool isMaskOrFoliage = false,
            bool useActiveFlag = true,
            U32 knownPoolIdx = firedodo_d3d12_cutover::kDirectNativeWorldTexSlotCount,
            U32 residentExtent = 0u) const noexcept;
        static U32 computeProgressiveStepGoalDim(
            U32 desiredGoalDim,
            U32 residentExtent,
            bool isPriorityOrClose) noexcept;
        static U32 nativePbrTextureGoalDim(bool highDetail) noexcept;
        static U32 nativePbrTextureEffectiveGoalDim(LLViewerTexture* tex, U32 baseGoalDim) noexcept;
        bool isSelectedWorldMedia(const LLViewerTexture* tex) const noexcept;
        bool cachedWorldTextureSlotMatchesKey(
            U32 slot,
            U64 expectedKey,
            bool isNormalRole = false) const noexcept;
        U32 lookupKnownResidentTexExtent(
            const LLViewerTexture* tex,
            U32 knownSlot = 0u,
            bool isNormalRole = false) const noexcept;
        // R115 (Punkt 5): Sync normal/ORM/emissive goal dim with the primary color texture's GPU mip feedback.
        U32 computeSecondaryGoalDimFromPrimaryFeedback(
            const LLViewerTexture* primaryTex,
            U32 knownPrimarySlot,
            U32 baseGoalDim,
            bool allowFeedback = true) const noexcept;
        void refreshWorldTextureStats(
            LLViewerTexture* tex,
            float minDesiredVsize,
            U32 knownSlot = 0u,
            bool isNormalRole = false) noexcept;
        void refreshReplayedWorldTextureStats(
            LLViewerTexture* tex,
            float minDesiredVsize,
            U32 knownSlot = 0u,
            bool isNormalRole = false) noexcept;
        void markAndBoostVisibleAlphaOrMaskTex(
            LLViewerTexture* tex,
            U64 explicitKey = 0u,
            U32 knownSlot = 0u) noexcept;
        U32 resolveWorldTextureSrvSlot(
            LLViewerTexture* tex,
            U32 fallbackSlot,
            bool isPriorityAvatarTex = false,
            U32 qualityGoalDim = 0u,
            bool isGltfNormal = false,
            bool requiresAlphaChannel = false);
        static bool texSlotIsMaskedByKey(U32 srvSlot, U64 expectedKey) noexcept;
        static bool texSlotIsFullyTransparentByKey(U32 srvSlot, U64 expectedKey) noexcept;
        static bool texSlotHasAlphaChannelByKey(
            U32 srvSlot,
            U64 expectedKey,
            const LLViewerTexture* optTex = nullptr) noexcept;
        // versionInUseIsEnough: the answer is about the texels in the slot now, however small that version is.
        static bool texSlotIsVerifiedOpaqueBc1ByKey(
            U32 srvSlot,
            U64 expectedKey,
            const LLViewerTexture* optTex = nullptr,
            bool versionInUseIsEnough = false) noexcept;
        // A texture with an alpha channel but no holes leaves nothing to cut away or to blend, so the draw is an
        // ordinary solid one. The viewer files such a face as a cut-out when the texture has just been downloaded.
        // Lit as a leaf, a wall then lets the sun through, and it costs an alpha test in every pass. kind and cutoff
        // are the draw's own, from before its texture was looked at.
        static bool alphaDrawIsSolidByKey(
            U32 kind,
            float cutoff,
            U32 srvSlot,
            U64 expectedKey,
            const LLViewerTexture* tex) noexcept;
        // The same question for a texture alone; false while it has no slot.
        static bool worldTextureIsSolid(const LLViewerTexture* tex) noexcept;
        bool texSlotIsMasked(U32 srvSlot) const noexcept;
        bool texSlotIsFullyTransparent(U32 srvSlot) const noexcept;
        bool texSlotHasAlphaChannel(
            U32 srvSlot,
            const LLViewerTexture* optTex = nullptr) const noexcept;
        bool alphaDrawIsSolid(
            U32 kind,
            float cutoff,
            U32 srvSlot,
            const LLViewerTexture* tex) const noexcept;
        static bool isBuiltInInvisibleTexture(const LLViewerTexture* tex) noexcept;
        static double worldHarvestStartElapsedSec() noexcept;
        static void resetPersistentTexCacheAndWarmup(double elapsedSec) noexcept;
        static bool isPersistTexKeyGoalBelow(U64 texKey, U32 goalDim) noexcept;
        bool shouldSkipCrowdPrewarmTexKey(
            U64 texKey,
            bool isNormalRole,
            bool isSelfAvatar,
            U32 cloudGoalDim,
            U32 prewarmWorldTexCommitSerial) const noexcept;

    private:
        U32 resolveWorldTextureSrvSlotImpl(
            LLViewerTexture* tex,
            U32 fallbackSlot,
            bool isPriorityAvatarTex,
            U32 qualityGoalDim,
            bool requiresAlphaChannel,
            bool isNormalRole);

        std::array<float, 3> mCamOriginArr{};
        float mCamZoomFactor = 1.0f;
        U32 mFrameNum = 0u;
        bool mIsZoomOrOrbitInspect = false;
        U32 mMaxTextureUploadsPerFrame = 64u;
        U32 mMaxTexturePollsPerFrame = 4096u;
        firedodo_d3d12_cutover::D3D12SceneTextureKeyPacket* mHarvestedTextureKeys = nullptr;
        U32* mFrameVisibleAlphaMaskMarkedCount = nullptr;
        U32* mFrameNeighborAlphaBoostedCount = nullptr;
        firedodo_d3d12_cutover::D3D12Step2aResolutionProfile** mActiveStep2aProfilePtr = nullptr;
        firedodo_step2a_raw::Work* mRawAdmissionWork = nullptr;
        LLUUID mBc5TrialTexture;
    };
} // namespace firedodo_d3d12_scene
