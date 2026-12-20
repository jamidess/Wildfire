// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_crowd_prepass_internal.h
 * @brief Pre-Step-2a crowd impostor evaluation, attachment owner hash table, and parallel pose prep (M4d).
 */

#pragma once

#include "firedodo_d3d12_scene_pass_common_internal.h"
#include "firedodo_d3d12_scene_drawinfo_cache_internal.h"
#include "firedodo_d3d12_scene_texture_resolver_internal.h"
#include "firedodo_avatar_rez_threshold_probe.h"
#include "firedodo_attachment_owner_probe.h"
#include "firedodo_rigged_bind_diagnostics.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

class LLViewerCamera;
class LLVOAvatar;

namespace firedodo_d3d12_scene
{
    // Round 49: compact per-prim single-VBO vertex span summary cached per avatar slot in
    // lockstep with sOwnerAvatarCaches so Step 2bAv rigged maps can mark already-rendered
    // attachment prims (markObjKey64Rendered) in O(1) without chasing LLFace/LLTextureEntry.
    struct AvatarAttPrimVbSummary
    {
        LLViewerObject* obj = nullptr;
        const LLDrawable* drawable = nullptr;
        std::uint64_t objKey64 = 0u;
        U64 faceBindingStamp = 0u;
        const LLVertexBuffer* singleVb = nullptr;
        U32 minVStart = 0u;
        U32 maxVEnd = 0u;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
    };

    struct SceneCrowdPrepassTlsState
    {
        std::unordered_map<const LLViewerObject*, AttachmentBranch> attachmentBranches;
        std::size_t attachmentBranchNodes = 0u;
        std::vector<AvatarAttachmentRange> frameAvatarAttachmentRanges;
        std::vector<LLViewerJointAttachment*> frameActiveAvatarAttachmentPoints;
        std::vector<std::vector<AvatarAttPrimVbSummary>> ownerAvatarPrimVbSummaries;
        std::vector<std::uint8_t> ownerAvatarPrimSummaryComplete;
        std::uint64_t ownerTableGeneration = 1u;
    };

    SceneCrowdPrepassTlsState& sceneCrowdPrepassTlsState() noexcept;

    struct SceneCrowdPrepassContext
    {
        LLViewerCamera* cam = nullptr;
        LLVector3 orig;
        LLVector3 up;
        float zFar = 0.0f;
        std::array<float, 3> camOriginArr{};
        std::array<float, 3> camFwdArr{};
        std::array<float, 3> camUpArr{};
        U32 frameNum = 0u;
        firedodo_rigged_bind_diagnostics::Observer* riggedBindProbe = nullptr;
        bool profileClubScene = false;
        bool useOwnerFaceBindingStamp = false;
        firedodo_attachment_owner::FaceBindingProbe* ownerFaceBindingProbe = nullptr;
        bool profileStep2aAvatars = false;
        bool sample2bAvClock = false;
        bool profileStep2aSubPhases = false;
        bool frameCameraTeleportCut32m = false;
        bool asyncRiggedPackAllowedForRemote = false;
        bool planarMirrorActive = false;
        bool sunShadowSweepActive = false;
        std::array<float, 3> sunShadowToLight{0.0f, 0.0f, 1.0f};
        double curSceneElapsedSec = 0.0;
        bool inInitialWarmupWindow = false;
        FiredodoAvatarRezThresholdProbe* rezThresholdProbe = nullptr;
        SceneWorldTexResolver* texResolver = nullptr;
        std::optional<Step2aAvatarSample>* step2aAvatarSample = nullptr;
        U32* active3DCrowdCountThisFrame = nullptr;
        U32* frameWorldMutSkipped = nullptr;
        U32* frameAvatarWakesDeferred = nullptr;
        U32* frameOwnerHierarchyMode = nullptr;
        ClubClock::time_point* tSubBeforeRoster = nullptr;
        ClubClock::time_point* tSubBeforeOwner = nullptr;
        ClubClock::time_point* tOwnerHierarchy = nullptr;
        ClubClock::time_point* tOwnerObjectList = nullptr;
        ClubClock::time_point* tOwnerBridge = nullptr;
        ClubAttachmentOwnerProfile* clubAttachmentOwners = nullptr;
        ClubOwnerFaceValidationProfile* clubOwnerFaceValidation = nullptr;
        std::unordered_map<std::uint64_t, D3D12CachedRiggedSlice>* riggedSliceCache = nullptr;
        std::unordered_map<U32, std::vector<std::uint64_t>>* riggedOwnerSliceKeys = nullptr;
        U32* riggedArrivalBurstFrames = nullptr;
        std::uint64_t* riggedBindArenaGeneration = nullptr;
        FiredodoFlatStampSet<U32, 256u>* frameAdmittedUploadAvatarIds = nullptr;
        std::function<bool(const LLVOAvatar*, U32, U32, U32, U32, U64)> canAdmitRiggedBatchCommit;
    };

    U32 countAvatarReadyTexturesForCrowd(
        LLVOAvatar* avp,
        SceneWorldTexResolver& texResolver,
        std::unordered_map<const LLViewerObject*, AttachmentBranch>& attachmentBranches,
        Step2aAvatarSample* profile = nullptr) noexcept;

    void runSceneCrowdAndOwnerPrepass(SceneCrowdPrepassContext& ctx);

    // Round 29: unrigged attachments of avatars that re-skin every few frames keep the world matrix
    // of the avatar's last refresh frame while the frame is recorded, as their rigged parts keep
    // that pose (firedodo_d3d12_avatar_skin_cadence::holdsAttachmentPose). Step 2a holds them right
    // after the crowd prepass; record() puts the live matrices back after the mirrors and outlines.
    void holdUnriggedAttachmentPoses(U32 frameNum, const std::vector<AvatarAttachmentRange>& ranges,
                                     const std::vector<LLViewerJointAttachment*>& points) noexcept;
    void restoreUnriggedAttachmentPoses() noexcept;
} // namespace firedodo_d3d12_scene
