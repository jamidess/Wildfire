// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_crowd_prepass.cpp
 * @brief Pre-Step-2a crowd impostor evaluation, attachment owner hash table, and parallel pose prep (M4d).
 */

#include "llviewerprecompiledheaders.h"

#include <bit>
#include <string_view>
#include "llviewermedia.h"
#include "firedodo_native_media_paint.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_crowd_budget_policy_internal.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"
#include "firedodo_d3d12_animated_avatar_proxy_manager.h"
#include "firedodo_d3d12_split_crowd_regulator_internal.h"
#include "firedodo_d3d12_cpu_c6_opt_internal.h"
#include "firedodo_world_light_input.h"
#include "firedodo_world_draw_input_probe.h"
#include "firedodo_world_group_pass_probe.h"
#include "firedodo_world_hidden_highlight_probe.h"
#include "firedodo_rigged_alpha_highlight_proof.h"
#include "firedodo_world_beacon_face_probe.h"
#include "firedodo_failed_gltf_groups_probe.h"
#include "firedodo_avatar_rez_threshold_probe.h"
#include "firedodo_final_world_groups.h"
#include "firedodo_step2a_raw_admission_profile.h"
#include "firedodo_step2b_visibility.h"
#include "firedodo_d3d12_bc5_trials.h"
#include "firedodo_d3d12_texture_flow.h"
#include "firedodo_d3d12_texture_trace.h"
#include "llgl.h"
#include "llglheaders.h"
#include "llstartup.h"
#include "llagentcamera.h"
#include "lldrawpool.h"
#include "firedodo_native_copy_texture_cache.h"
#include "llcubemap.h"
#include "llsky.h"
#include "llvosky.h"
#include "llviewershadermgr.h"
#include "llviewercontrol.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "llviewerstats.h"
#include "pipeline.h"
#include "llselectmgr.h"
#include "indra_constants.h"
#include "llmaniptranslate.h"
#include "llmaniprotate.h"
#include "llmanipscale.h"
#include "lltoolcomp.h"
#include "lltoolmgr.h"
#include "llvovolume.h"
#include "llvolume.h"
#include "llvolumemgr.h"
#include "firedodo_d3d12_gpu_scene_internal.h"
#include "lltextureentry.h"
#include "llmaterial.h"
#include "llviewertexture.h"
#include "llimage.h"
#include "llimagegl.h"
#include "llagent.h"
#include "llviewercamera.h"
#include "llvoavatarself.h"
#include "llcontrolavatar.h"
#include "llagentwearables.h"
#include "llwearabledata.h"
#include "llviewerregion.h"
#include "llvocache.h"
#include "llsurface.h"
#include "llviewerobjectlist.h"
#include "firedodo_manual_probe_index.h"
#include "llenvironment.h"
#include "firedodo_display_environment_profile.h"
#include "firedodo_eep_sky_textures.h"
#include "firedodo_world_eep_lighting.h"
#include "llsettingssky.h"
#include "llsettingswater.h"
#include "llworld.h"
#include "lldrawable.h"
#include "llface.h"
#include "llreflectionmap.h"
#include "llskinningutil.h"
#include "llviewerjointmesh.h"
#include "llpolymesh.h"
#include "llviewertexlayer.h"
#include "llfetchedgltfmaterial.h"
#include "llgltfmateriallist.h"
#include "llviewertexturelist.h"
#include "llviewertextureanim.h"
#include "llvlcomposition.h"
#include "llappviewer.h"
#include "llfloatertools.h"
#include "lldrawpoolalpha.h"
#include "llviewermediafocus.h"
#include "llcriticaldamp.h"
#include "firedodo_native_display_policy.h"
#include "firedodo_native_exposure_capture.h"
#include <atomic>
#include <cstdint>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <mutex>
#include <optional>
#include <new>
#include <sstream>
#include <type_traits>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>

#include "firedodo_d3d12_cutover_probe_scene.h"
#include "firedodo_dxr_arena_lifetime_probe.h"
#include "firedodo_rigged_impostor_probe.h"
#include "firedodo_attachment_owner_probe.h"
#include "firedodo_d3d12_step2a_cache_internal.h"
#include "firedodo_d3d12_static_vbo_eviction_internal.h"
#include "firedodo_rigged_bind_diagnostics.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"
#include "firedodo_d3d12_avatar_census_policy_internal.h"
#include "firedodo_d3d12_avatar_generated_lod_internal.h"
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include "firedodo_d3d12_scene_material_and_trace_internal.h"
#include "firedodo_d3d12_scene_rigged_helpers_internal.h"
#include "firedodo_d3d12_scene_drawinfo_cache_internal.h"
#include "firedodo_d3d12_scene_impostor_tracker_internal.h"
#include "firedodo_d3d12_scene_eep_and_sky_internal.h"
#include "firedodo_d3d12_scene_pass_common_internal.h"
#include "firedodo_d3d12_scene_terrain_internal.h"
#include "firedodo_d3d12_scene_water_and_lights_internal.h"
#include "firedodo_d3d12_scene_local_probes_internal.h"
#include "firedodo_d3d12_scene_texture_resolver_internal.h"
using namespace firedodo_d3d12_scene;
#include "firedodo_d3d12_scene_crowd_prepass_internal.h"

extern bool gHeadlessClient;
extern bool firedodoIsNativeRtxBudgetSuppressed() noexcept;
extern bool firedodoHasDirectNativeDxrInitFailed() noexcept;
extern void firedodoQueryVertexBufferSerialAndEpoch(
    const LLVertexBuffer* vb,
    uint64_t& outSerial,
    uint32_t& outEpoch) noexcept;

using namespace firedodo_d3d12_cutover;

namespace firedodo_d3d12_cutover
{
    bool impostorTileNeedsSurfaceDetail(U32 slot, U32 epoch) noexcept;
}

namespace firedodo_d3d12_avatar_skin_cadence
{
    bool fullRateSkinningRequested() noexcept
    {
        static const bool sFromEnvironment = []() {
            const char* value = std::getenv("FIREDODO_AVATAR_FULL_RATE_SKINNING");
            return value && std::strcmp(value, "1") == 0;
        }();
        if (sFromEnvironment)
        {
            return true;
        }
        try
        {
            static LLCachedControl<bool> sSetting(gSavedSettings, "FiredodoAvatarFullRateSkinning", false);
            return sSetting();
        }
        catch (...)
        {
            return false;
        }
    }

    bool attachmentPoseHoldRequested() noexcept
    {
        static const bool sOffFromEnvironment = []() {
            const char* value = std::getenv("FIREDODO_AVATAR_HOLD_ATTACHMENT_POSES");
            return value && std::strcmp(value, "0") == 0;
        }();
        if (sOffFromEnvironment)
        {
            return false;
        }
        try
        {
            static LLCachedControl<bool> sSetting(gSavedSettings, "FiredodoAvatarHoldAttachmentPoses", true);
            return sSetting();
        }
        catch (...)
        {
            return true;
        }
    }
} // namespace firedodo_d3d12_avatar_skin_cadence

extern void firedodoQueryLastFrameGpuAndHarvestMs(double& outGpuMs, double& outHarvestMs) noexcept;
extern double firedodoQueryLastFrameAvatarHarvestMs() noexcept;
extern double firedodoQueryLastFrameGpuRasterMs() noexcept;
extern bool firedodoIsNativePtVramSoftPressure() noexcept;
extern U32 firedodoQueryUnifiedVramGovernorLevel() noexcept;

namespace firedodo_d3d12_scene
{
    bool hasPreviousMainAvatarMesh(const FrameAvatarDecisionEntry& dec, U32 frame);
    bool hadMainAvatarDrawsLastFrame(const FrameAvatarDecisionEntry& dec, U32 frame); // mirrors_outlines.cpp
    bool isColdAvatarRiggedArenaNearFull() noexcept;
    void noteColdBakeUploadDemand(U32 frame, bool pending) noexcept;
    bool hasUnboundPendingWorldAttachment(const LLVOAvatar& avatar);
    bool wasMainAvatarPartDrawn(const FrameAvatarDecisionEntry& dec, U32 frame, U32 localPart);
    void noteIncompleteMainAvatar(U32 owner, U32 frame);
    void noteAvatarRepresentationReason(U32 decisionIndex, U32 frame, const char* reason);
    void clearFirstBakeStagedPacket(U64 uuidLo, U64 uuidHi) noexcept;
    bool isAttachmentFaceIntentionallyHidden(const LLViewerObject* obj, const LLFace* face, S32 faceIndex) noexcept; // avatar_harvest.cpp
    void runAvatarMeshCensus(U32 frameNum, const LLViewerCamera* cam) noexcept; // avatar_census.cpp
    extern std::atomic<std::uint64_t> sP23ThrottledPaletteUpdatesSkippedTotal; // cutover_scene.cpp

    namespace
    {
        // Round 28c/29: the [D3D12SkinCadence] window. The crowd prepass counts cadences and logs
        // it every 300 frames; holdUnriggedAttachmentPoses and restoreUnriggedAttachmentPoses count
        // the unrigged attachment poses.
        firedodo_d3d12_avatar_skin_cadence::Window sSkinCadenceWindow;
    }

    // Round 25: near repair wake. The repair check of an owner in 3D within 18 m (every 45
    // frames) woke the owner whenever an attachment mesh was at LOD 0, had no skin info yet or
    // lacked geometry, and the wake rebuilt such meshes (REBUILD_ALL). A state the rebuild did
    // not change was found again 45 frames later: in the R24 live run one owner 0.7-7.8 m from
    // the camera lost the same 5 draws for 3 frames 358 times, 316 of them exactly 45 frames
    // apart (the hair flicker). The owner is now woken once for each flagged part. A part
    // without geometry (no mesh asset, no face with geometry, or a face without a vertex buffer)
    // that a wake did not repair is retried at a doubling interval up to
    // kMaxNearRepairWakeIntervalFrames. A part at LOD 0 or waiting for skin info is not retried
    // (the mesh repository rebuilds it when the skin info arrives). The state starts over once
    // the owner had no flagged part for kNearRepairCleanResetFrames. The parts are identified by
    // object and kind, not by the attachment signature, which changes with every rebuild.
    constexpr U32 kNearRepairWakeIntervalFrames = 45u;
    constexpr U32 kMaxNearRepairWakeIntervalFrames = 1800u;
    constexpr U32 kMaxNearRepairBackoffLevel = 6u; // 45 << 6 = 2880, capped at 1800
    constexpr U32 kNearRepairCleanResetFrames = 600u;
    constexpr U32 kMaxNearRepairTrackedParts = 64u;

    enum class NearRepairKind : U32
    {
        None = 0u,
        NoMesh,         // mesh asset not loaded
        NoFaces,        // no face with geometry
        NoVertexBuffer, // a face with geometry but without a vertex buffer
        Lod0,
        SkinPending,    // no skin info yet
    };

    constexpr bool isMissingGeometryNearRepairKind(NearRepairKind kind) noexcept
    {
        return kind == NearRepairKind::NoMesh || kind == NearRepairKind::NoFaces ||
            kind == NearRepairKind::NoVertexBuffer;
    }

    // The flagged parts found by one repair check (the first kMaxNearRepairTrackedParts by key).
    struct NearRepairFlags
    {
        std::array<std::uint64_t, kMaxNearRepairTrackedParts> parts{};
        U32 partCount = 0u;
        U32 missingParts = 0u; // isMissingGeometryNearRepairKind
        U32 softParts = 0u;    // LOD 0 or skin info pending
    };

    // Per owner: the parts it was already woken for and the retry level of missing geometry.
    struct NearRepairState
    {
        std::array<std::uint64_t, kMaxNearRepairTrackedParts> wokenParts{};
        U32 wokenCount = 0u;
        U32 wokenNext = 0u;
        U32 backoffLevel = 0u;
        U32 lastFlaggedFrame = 0u;
    };

    std::uint64_t nearRepairPartKey(U32 localId, NearRepairKind kind) noexcept
    {
        std::uint64_t x = (static_cast<std::uint64_t>(localId) << 3u) | static_cast<std::uint64_t>(kind);
        x += 0x9e3779b97f4a7c15ULL;
        x = (x ^ (x >> 30u)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27u)) * 0x94d049bb133111ebULL;
        return x ^ (x >> 31u);
    }

    void addNearRepairPart(NearRepairFlags& flags, U32 localId, NearRepairKind kind) noexcept
    {
        ++(isMissingGeometryNearRepairKind(kind) ? flags.missingParts : flags.softParts);
        if (flags.partCount < kMaxNearRepairTrackedParts)
        {
            flags.parts[flags.partCount++] = nearRepairPartKey(localId, kind);
        }
    }

    U32 nearRepairWakeIntervalFrames(U32 backoffLevel) noexcept
    {
        return std::min(kNearRepairWakeIntervalFrames << std::min(backoffLevel, kMaxNearRepairBackoffLevel),
                        kMaxNearRepairWakeIntervalFrames);
    }

    bool hasUnwokenNearRepairPart(const NearRepairFlags& flags, const NearRepairState& state) noexcept
    {
        const auto wokenEnd = state.wokenParts.begin() + state.wokenCount;
        for (U32 i = 0u; i < flags.partCount; ++i)
        {
            if (std::find(state.wokenParts.begin(), wokenEnd, flags.parts[i]) == wokenEnd) return true;
        }
        return false;
    }

    // Every check: an owner without flagged parts for kNearRepairCleanResetFrames starts over.
    void noteNearRepairCheck(NearRepairState& state, const NearRepairFlags& flags, U32 frame) noexcept
    {
        if (flags.missingParts + flags.softParts > 0u)
        {
            state.lastFlaggedFrame = frame;
        }
        else if (state.lastFlaggedFrame != 0u &&
                 (frame < state.lastFlaggedFrame || frame - state.lastFlaggedFrame >= kNearRepairCleanResetFrames))
        {
            state = NearRepairState{};
        }
    }

    // framesSinceWake: frames since the owner's last repair wake (0xFFFFFFFF = none).
    bool nearRepairWakeDue(const NearRepairFlags& flags, const NearRepairState& state, U32 framesSinceWake) noexcept
    {
        if (hasUnwokenNearRepairPart(flags, state))
        {
            const U32 newPartInterval = (state.backoffLevel == 0u)
                ? kNearRepairWakeIntervalFrames
                : nearRepairWakeIntervalFrames(std::min(state.backoffLevel, 2u));
            return framesSinceWake >= newPartInterval;
        }
        return flags.missingParts > 0u && framesSinceWake >= nearRepairWakeIntervalFrames(state.backoffLevel);
    }

    // A wake ran for these flags: remember the parts, and retry missing geometry later each time
    // a wake found nothing new to repair.
    void noteNearRepairWake(NearRepairState& state, const NearRepairFlags& flags) noexcept
    {
        if (!hasUnwokenNearRepairPart(flags, state) && flags.missingParts > 0u)
        {
            state.backoffLevel = std::min(state.backoffLevel + 1u, kMaxNearRepairBackoffLevel);
        }
        for (U32 i = 0u; i < flags.partCount; ++i)
        {
            const auto wokenEnd = state.wokenParts.begin() + state.wokenCount;
            if (std::find(state.wokenParts.begin(), wokenEnd, flags.parts[i]) != wokenEnd) continue;
            if (state.wokenCount < kMaxNearRepairTrackedParts)
            {
                state.wokenParts[state.wokenCount++] = flags.parts[i];
            }
            else
            {
                state.wokenParts[state.wokenNext] = flags.parts[i];
                state.wokenNext = (state.wokenNext + 1u) % kMaxNearRepairTrackedParts;
            }
        }
    }

    // Round 26: the faces of one attachment mesh seen by a near repair check. rebuildGeom gives a
    // face that is fully transparent without glow (or uses the invisible texture) no vertex
    // buffer on purpose, so such a face is counted as hidden, not as missing geometry. In the
    // R25 live run these faces (alpha cuts of mesh bodies, transparent outfit layers) flagged
    // most nearby owners as "no-vertex-buffer" for as long as they stayed near: every wake
    // rebuilt the whole linkset, re-uploaded its rigged slices and filled the rigged bind arena
    // until a hard compaction stalled the frame. A part whose faces without a vertex buffer are
    // all hidden is not flagged; one whose every face is hidden needs no LOD or skin repair.
    struct NearRepairFaceCounts
    {
        U32 withGeometry = 0u; // faces with geometry
        U32 withoutVb = 0u;    // visible faces with geometry but without a vertex buffer
        U32 hidden = 0u;       // intentionally hidden faces with geometry but without a vertex buffer
    };

    NearRepairKind classifyNearRepairPart(bool meshLoaded, const NearRepairFaceCounts& faces, S32 lod,
                                          bool skinPending) noexcept
    {
        if (!meshLoaded) return NearRepairKind::NoMesh;
        if (faces.withGeometry == 0u) return NearRepairKind::NoFaces;
        if (faces.withoutVb > 0u) return NearRepairKind::NoVertexBuffer;
        if (faces.hidden >= faces.withGeometry) return NearRepairKind::None;
        if (lod == 0) return NearRepairKind::Lod0;
        if (skinPending) return NearRepairKind::SkinPending;
        return NearRepairKind::None;
    }

    // Round 25: first flagged part of a near repair check (D3D12NearRepairWake), preferring
    // missing geometry.
    struct NearRepairPart
    {
        U32 localId = 0u;
        NearRepairKind kind = NearRepairKind::None;
        S32 attachmentPoint = 0;
        U32 facesWithoutVb = 0u;
        U32 facesWithGeometry = 0u;
        S32 lod = -1;
        U32 hiddenFaces = 0u; // Round 26: hidden faces without a vertex buffer (not repaired)
    };

    const char* nearRepairKindName(NearRepairKind kind) noexcept
    {
        switch (kind)
        {
        case NearRepairKind::NoMesh: return "no-mesh";
        case NearRepairKind::NoFaces: return "no-faces";
        case NearRepairKind::NoVertexBuffer: return "no-vertex-buffer";
        case NearRepairKind::Lod0: return "lod0";
        case NearRepairKind::SkinPending: return "skin-pending";
        default: return "none";
        }
    }

    // Round 25: near repair wakes and skipped checks since the last D3D12NearRepairSummary line.
    struct NearRepairStats
    {
        U32 wakes = 0u;
        U32 missingWakes = 0u;  // with a part missing geometry
        U32 retryWakes = 0u;    // nothing new to repair (backoff retries)
        U32 softSkips = 0u;     // checks whose soft parts were all woken for already
        U32 backoffSkips = 0u;  // checks with missing geometry inside a backoff interval
        // Round 26: parts whose only faces without a vertex buffer are intentionally hidden
        // (R25 flagged them as no-vertex-buffer), counted per check.
        U32 hiddenParts = 0u;
        U32 droppedWakeLogs = 0u;
        U32 lastLogFrame = 0u;
        // D3D12NearRepairWake lines in the current window of kNearRepairWakeLogWindowFrames.
        U32 wakeLogWindowFrame = 0u;
        U32 wakeLogLines = 0u;
    };
    static thread_local NearRepairStats sNearRepairStats;
    constexpr U32 kNearRepairWakeLogWindowFrames = 600u;
    constexpr U32 kMaxNearRepairWakeLogLinesPerWindow = 40u;

    struct AvatarPolicyStep2aSideState
    {
        std::uint64_t lastAttachmentBudgetSig = 0u;
        std::uint64_t lastBakedTexSig = 0u;
        std::uint64_t lastObservedAttDirtyEpoch = 0u;
        std::uint64_t cachedPoseHash = 0u;
        float lastPoseYawRad = 0.0f;
        U32 lastAppearanceRefreshFrame = 0u;
        U32 lastNearRepairCheckFrame = 0u;
        U32 lastNearRepairWakeFrame = 0u;
        // Round 25: near repair wake state, the flags this frame's check queued a wake for (with
        // its first flagged part) and the last D3D12NearRepairWake line of this owner.
        NearRepairState nearRepair{};
        NearRepairFlags nearRepairPending{};
        NearRepairPart nearRepairPendingPart{};
        U32 nearRepairPendingFrame = 0u;
        U32 nearRepairLogFrame = 0u;
        std::uint64_t nearRepairLogKey = 0u;
        U32 lastProtected3DFrame = 0u;
        U32 lastCoarseLodUpgradeFrame = 0u;
        bool pendingCoarseLodUpgrade = false;
        U32 nearPromotionSince = 0u;
        // Round 24: first frame of the current near 3D demotion hold (0 = none) and its scene time.
        U32 nearDemoteSince = 0u;
        double nearDemoteSinceSec = 0.0;
        // Round 52: first frame this owner entered hybridKeep3DUntilBaked (0 = none).
        U32 hybridKeep3DSinceFrame = 0u;
        U64 coldPrepOutfit = 0u;
        U64 coldPrepGeneration = 0u;
        U32 coldPrepCursor = 0u;
        U32 coldPrepFrame = 0u;
        U32 coldPrepLogFrame = 0u;
        // Round 23: frame at which the current staging lease began (0 = no lease).
        U32 coldPrepLeaseSince = 0u;
        bool coldPrepActive = false;
        bool coldPrepComplete = false;
        U32 firstBakeWaitingSince = 0u;
        U32 lastBakeGateFrame = 0u;
        U32 lastBakeGateObject = 0u;
        S32 lastBakeGateFace = -1;
        std::string_view lastBakeGate;
        U32 lastGpuReject = 0u;
        U32 lastGpuRejectFrame = 0u;
        // Round 22: world attachment objects seen by the last appearance refresh, and whether
        // the active tile was published while the avatar had none (a bare system body).
        U32 lastAttObjCount = 0u;
        bool lastAttObjCountKnown = false;
        bool activeTileBodyOnly = false;
        bool recheckMissingNearPart = false;
        U32 lastSeenFrame = 0u;
        bool hasLastPoseYaw = false;
        std::uint8_t proxyCrossfade3DCov = 255u;
        bool proxyCrossfadeInit = false;
    };
    struct AvatarPolicySideKeyHash
    {
        std::size_t operator()(const firedodo_step2a_cache::AvatarUuidKey& k) const noexcept
        {
            std::uint64_t h = k.lo ^ (k.hi * 0x9e3779b97f4a7c15ULL);
            h ^= h >> 33u;
            h *= 0xff51afd7ed558ccdULL;
            h ^= h >> 33u;
            return static_cast<std::size_t>(h);
        }
    };
    static thread_local std::unordered_map<
        firedodo_step2a_cache::AvatarUuidKey,
        AvatarPolicyStep2aSideState,
        AvatarPolicySideKeyHash> sAvatarPolicySideCache;

    void resetAvatarProxyCrossfadeState(U64 uuidLo, U64 uuidHi, std::uint8_t cov255) noexcept
    {
        auto& side = sAvatarPolicySideCache[firedodo_step2a_cache::AvatarUuidKey{uuidLo, uuidHi}];
        side.proxyCrossfade3DCov = cov255;
        side.proxyCrossfadeInit = true;
    }

    // Round 25: the wake loop ran resumeD3D12Avatar3D for an owner whose repair check queued a
    // near repair wake this frame. Remember the woken parts and log the first flagged part: once
    // per owner and part, again for each backoff retry, else at most every
    // kMaxNearRepairWakeIntervalFrames, and at most kMaxNearRepairWakeLogLinesPerWindow lines per
    // window.
    void commitNearRepairWake(AvatarPolicyStep2aSideState& side, const LLVOAvatar* avatarp, U32 avLocalId,
                              float distMeters, U32 frameNum)
    {
        if (frameNum == 0u || side.nearRepairPendingFrame != frameNum) return;
        side.nearRepairPendingFrame = 0u;
        const NearRepairFlags& flags = side.nearRepairPending;
        const bool repeat = !hasUnwokenNearRepairPart(flags, side.nearRepair);
        noteNearRepairWake(side.nearRepair, flags);
        side.lastNearRepairWakeFrame = frameNum;
        ++sNearRepairStats.wakes;
        if (flags.missingParts > 0u) ++sNearRepairStats.missingWakes;
        if (repeat) ++sNearRepairStats.retryWakes;

        const NearRepairPart& part = side.nearRepairPendingPart;
        const std::uint64_t logKey = part.localId == 0u ? 0u : nearRepairPartKey(part.localId, part.kind);
        const bool logDue = repeat || logKey != side.nearRepairLogKey || side.nearRepairLogFrame == 0u ||
            frameNum < side.nearRepairLogFrame ||
            frameNum - side.nearRepairLogFrame >= kMaxNearRepairWakeIntervalFrames;
        if (!logDue) return;
        if (sNearRepairStats.wakeLogWindowFrame == 0u || frameNum < sNearRepairStats.wakeLogWindowFrame ||
            frameNum - sNearRepairStats.wakeLogWindowFrame >= kNearRepairWakeLogWindowFrames)
        {
            sNearRepairStats.wakeLogWindowFrame = frameNum;
            sNearRepairStats.wakeLogLines = 0u;
        }
        if (sNearRepairStats.wakeLogLines >= kMaxNearRepairWakeLogLinesPerWindow)
        {
            ++sNearRepairStats.droppedWakeLogs;
            return;
        }
        ++sNearRepairStats.wakeLogLines;
        side.nearRepairLogFrame = frameNum;
        side.nearRepairLogKey = logKey;
        std::string pointName = "unknown";
        if (avatarp != nullptr)
        {
            const auto pointIt = avatarp->mAttachmentPoints.find(part.attachmentPoint);
            if (pointIt != avatarp->mAttachmentPoints.end() && pointIt->second != nullptr)
            {
                pointName = pointIt->second->getName();
            }
        }
        LL_INFOS("Firedodo") << "D3D12NearRepairWake frame=" << frameNum << " avatar=" << avLocalId
            << " distance=" << distMeters << " missingParts=" << flags.missingParts
            << " softParts=" << flags.softParts << " repeat=" << (repeat ? 1 : 0)
            << " backoffLevel=" << side.nearRepair.backoffLevel
            << " nextRetry=" << (flags.missingParts > 0u ? nearRepairWakeIntervalFrames(side.nearRepair.backoffLevel) : 0u)
            << " part=" << part.localId << " kind=" << nearRepairKindName(part.kind)
            << " point=" << part.attachmentPoint << ":" << pointName
            << " faces=" << part.facesWithoutVb << "/" << part.facesWithGeometry
            << " hidden=" << part.hiddenFaces << " lod=" << part.lod << LL_ENDL;
    }

    void releaseFirstBakeFocusAvatar(const LLUUID& id, U32 frame, const char* reason);

    // Round 22: scene-clock time from which a newly seen avatar counts as a late arrival in the
    // agent's current region (a resident teleporting in, whose body can arrive before its
    // attachment data). The first-bake attachment guard (avatar_harvest.cpp) only holds those.
    // Both wall time and frames must have passed since the agent entered the region: the first
    // frames after a region change can stall for many seconds (PSO compilation), and avatars
    // that were already there must not be mistaken for late arrivals. 0 = not reached yet.
    constexpr double kFirstBakeLateArrivalSec = 20.0;
    constexpr U32 kFirstBakeLateArrivalFrames = 900u;
    std::atomic<double> sFirstBakeLateArrivalSceneSec{0.0};

    void noteAgentRegionForFirstBake(U64 regionHandle, U32 frame, double nowSec) noexcept
    {
        static thread_local U64 sRegionHandle = 0u;
        static thread_local U32 sEnteredFrame = 0u;
        static thread_local double sEnteredSec = 0.0;
        if (regionHandle != sRegionHandle)
        {
            sRegionHandle = regionHandle;
            sEnteredFrame = frame;
            sEnteredSec = nowSec;
            sFirstBakeLateArrivalSceneSec.store(0.0, std::memory_order_relaxed);
            return;
        }
        if (regionHandle != 0u && sFirstBakeLateArrivalSceneSec.load(std::memory_order_relaxed) <= 0.0 &&
            frame - sEnteredFrame >= kFirstBakeLateArrivalFrames && nowSec - sEnteredSec >= kFirstBakeLateArrivalSec)
        {
            sFirstBakeLateArrivalSceneSec.store(nowSec, std::memory_order_relaxed);
        }
    }

    double firstBakeLateArrivalSceneSec() noexcept
    {
        return sFirstBakeLateArrivalSceneSec.load(std::memory_order_relaxed);
    }

    // Round 22: live check for a world attachment object. The appearance-refresh count can lag
    // (refreshes are capped per frame), so body-only tiles are marked and dropped on this.
    static bool avatarHasWorldAttachmentObject(const LLVOAvatar& avatar) noexcept
    {
        for (const auto& attPair : avatar.mAttachmentPoints)
        {
            if (!attPair.second || attPair.second->getIsHUDAttachment()) continue;
            for (const LLPointer<LLViewerObject>& attRoot : attPair.second->mAttachedObjects)
            {
                if (attRoot.notNull() && !attRoot->isDead() && !attRoot->isHUDAttachment()) return true;
            }
        }
        return false;
    }

    // Keep the scheduler's order when the shared CPU time budget shortens a
    // grant list. Only actual attempts spend the owner's first-coverage turn.
    static thread_local std::vector<std::uint16_t> sReservedImpostorBakeOrder;

    const std::vector<std::uint16_t>& reservedImpostorBakeOrder() noexcept
    {
        return sReservedImpostorBakeOrder;
    }

    void noteStartedImpostorBake(const FrameAvatarDecisionEntry& dec) noexcept
    {
        const auto side = sAvatarPolicySideCache.find({dec.uuidLo, dec.uuidHi});
        if (side != sAvatarPolicySideCache.end()) side->second.firstBakeWaitingSince = 0u;
    }

    U32 loadFirstBakeWork(const FrameAvatarDecisionEntry& dec, U32 frame, U64 outfit,
                          U64 generation, bool& preparing, bool& readyToGather)
    {
        auto& side = sAvatarPolicySideCache[{dec.uuidLo, dec.uuidHi}];
        if (side.coldPrepOutfit != outfit || side.coldPrepGeneration != generation ||
            frame - side.coldPrepFrame > 240u)
        {
            side.coldPrepCursor = 0u;
            side.coldPrepActive = false;
            side.coldPrepComplete = false;
            side.coldPrepLeaseSince = 0u;
        }
        side.coldPrepOutfit = outfit;
        side.coldPrepGeneration = generation;
        preparing = side.coldPrepActive;
        readyToGather = side.coldPrepComplete;
        return side.coldPrepCursor;
    }

    void saveFirstBakeWork(const FrameAvatarDecisionEntry& dec, U32 frame, U32 start,
                           U32 next, bool preparing, bool readyToGather, const char* phase, U32 worked)
    {
        auto& side = sAvatarPolicySideCache[{dec.uuidLo, dec.uuidHi}];
        const bool changedPhase = side.coldPrepActive != preparing || side.coldPrepComplete != readyToGather;
        const bool hadLease = (side.coldPrepActive || side.coldPrepComplete) && frame - side.coldPrepFrame <= 180u;
        if (!preparing && !readyToGather) side.coldPrepLeaseSince = 0u;
        else if (!hadLease || side.coldPrepLeaseSince == 0u) side.coldPrepLeaseSince = frame;
        side.coldPrepFrame = frame;
        side.coldPrepCursor = next;
        side.coldPrepActive = preparing;
        side.coldPrepComplete = readyToGather;
        if ((changedPhase || next > 0u) &&
            (side.coldPrepLogFrame == 0u || frame - side.coldPrepLogFrame >= 60u))
        {
            side.coldPrepLogFrame = frame;
            LL_INFOS("Firedodo") << "D3D12AvatarFirstBakeWork frame=" << frame << " avatar=" << dec.avLocalId
                << " phase=" << phase << " start=" << start << " next=" << next
                << " worked=" << worked << " readyToGather=" << readyToGather << LL_ENDL;
        }
    }

    bool hasFirstBakeWorkLease(const FrameAvatarDecisionEntry& dec, U32 frame) noexcept
    {
        const auto it = sAvatarPolicySideCache.find({dec.uuidLo, dec.uuidHi});
        return it != sAvatarPolicySideCache.end() && !dec.culledOffFrustum &&
            (it->second.coldPrepActive || it->second.coldPrepComplete) &&
            frame - it->second.coldPrepFrame <= 180u;
    }

    void noteFirstImpostorBakeGate(const FrameAvatarDecisionEntry& dec, U32 frame,
                                  const char* gate, U32 draws, U32 slot, U32 epoch,
                                  U32 blockedObject, S32 blockedFace, S32 drawableFaces, S32 authoredFaces,
                                  const char* detail = nullptr)
    {
        if (dec.isJellyDoll || dec.hasActiveCompleteImpostor) return;
        const auto it = sAvatarPolicySideCache.find({dec.uuidLo, dec.uuidHi});
        if (it == sAvatarPolicySideCache.end()) return;
        auto& side = it->second;
        if (side.lastBakeGate == gate && side.lastBakeGateObject == blockedObject &&
            side.lastBakeGateFace == blockedFace && frame - side.lastBakeGateFrame < 600u) return;
        side.lastBakeGateObject = blockedObject;
        side.lastBakeGateFace = blockedFace;
        side.lastBakeGateFrame = frame;
        side.lastBakeGate = gate;
        LL_INFOS("Firedodo") << "D3D12AvatarFirstBake frame=" << frame << " avatar=" << dec.avLocalId
            << " distance=" << dec.distMeters << " gate=" << gate << " draws=" << draws
            << " slot=" << slot << " epoch=" << epoch << " object=" << blockedObject << " face=" << blockedFace
            << " drawableFaces=" << drawableFaces << " authoredFaces=" << authoredFaces
            << " detail=" << (detail ? detail : "none") << LL_ENDL;
    }

    // Round 23: at most kMaxConcurrentStagedFirstBakes owners stage a main-scene-suppressed first
    // outfit at once. R22 Warehouse 21 kept up to 64 half-staged outfits; under arena pressure
    // their bind slices outgrew the 96-128 MB retention budget, so staged slices were evicted
    // (publish-rig-evicted, restage-evicted) and uploaded again in a loop. A work lease is the
    // seat: it ends when the outfit publishes, blocks on an external gate or expires. A lease
    // older than kMaxStagedFirstBakeSeatFrames stops counting, so one owner that keeps
    // re-staging cannot hold the queue indefinitely.
    constexpr U32 kMaxConcurrentStagedFirstBakes = 4u;
    constexpr U32 kMaxStagedFirstBakeSeatFrames = 1800u;

    static bool opensStagedFirstBake(const FrameAvatarDecisionEntry& dec) noexcept
    {
        return !dec.isSelf && !dec.isJellyDoll && !dec.hasActiveCompleteImpostor && dec.suppress3DInMainView;
    }

    bool holdsStagedFirstBakeSeat(const FrameAvatarDecisionEntry& dec, U32 frame) noexcept
    {
        const auto it = sAvatarPolicySideCache.find({dec.uuidLo, dec.uuidHi});
        return it != sAvatarPolicySideCache.end() && hasFirstBakeWorkLease(dec, frame) &&
            it->second.coldPrepLeaseSince != 0u && frame - it->second.coldPrepLeaseSince < kMaxStagedFirstBakeSeatFrames;
    }

    // Round 24: the bind slices of a staged first bake stay resident for the age of its seat,
    // also while the owner is out of view. The work lease pauses there (hasFirstBakeWorkLease),
    // but the staged work survives 240 frames (loadFirstBakeWork). In the R23 Warehouse 21 run
    // arena-pressure eviction skipped owners behind the camera, so staged slices were evicted
    // before publication 1458 times and one owner re-staged ~300 times.
    bool retainsStagedFirstBakeBinds(const FrameAvatarDecisionEntry& dec, U32 frame) noexcept
    {
        const auto it = sAvatarPolicySideCache.find({dec.uuidLo, dec.uuidHi});
        if (it == sAvatarPolicySideCache.end()) return false;
        const auto& work = it->second;
        return (work.coldPrepActive || work.coldPrepComplete) && frame - work.coldPrepFrame <= 240u &&
            work.coldPrepLeaseSince != 0u && frame - work.coldPrepLeaseSince < kMaxStagedFirstBakeSeatFrames;
    }

    extern bool firedodoTestSphereInFramePlanarMirrorPortal(const float posCamRel[3], float radius) noexcept;

    // Round 24: owners within this crowd rank (the 3D limit plus the near-hold and seat margin)
    // keep their rigged slices under arena pressure. 0 = no limit from the last policy pass.
    static thread_local U32 sCrowd3DRankLimit = 0u;

    bool isWithinCrowd3DRankLimit(const FrameAvatarDecisionEntry& dec) noexcept
    {
        return sCrowd3DRankLimit != 0u && dec.crowdRank < sCrowd3DRankLimit;
    }

    // Round 24: near 3D demotion hold. In the R23 Warehouse 21 run owners 6-7 m from the camera
    // left 3D for an impostor on a crowd-rank change while the camera moved and came back
    // 2-15 s later. The rank hysteresis allows that after 30 frames (< 2 s at 17 FPS) and
    // without a complete impostor. An owner drawn in 3D last frame within 12 m (camera or rank
    // distance) and at most 8 ranks past the limit now stays in 3D until it has a complete
    // impostor and has been past the limit for 3 s and 30 frames.
    constexpr float kNearDemoteHoldMeters = 12.0f;
    constexpr U32 kNearDemoteHoldExtraRanks = 8u;
    constexpr U32 kNearDemoteHoldFrames = 30u;
    constexpr double kNearDemoteHoldSec = 3.0;
    // Round 24: the R23 main 3D seat only applies to the nearest this many owners past the limit
    // (by crowd rank) drawn in 3D last frame, counting owners kept in 3D for other reasons too.
    // In the R23 run seats held 13-16 owners past the limit in the first minute (up to 40 in 3D
    // at once). A rank window (limit + 8) also denied the seat when ranks in between were not
    // drawn in 3D: in the staged-outfits fixture (quota 1) it unseated an owner at rank 13, whose
    // bake then pushed the later first bakes back a frame.
    constexpr U32 kMaxMain3DSeats = 8u;

    struct NearDemoteHoldInput
    {
        float nearMeters = 1.0e6f; // nearer of the camera and rank distance
        U32 crowdRank = 0u;
        U32 rankLimit = 0u;        // effectiveMaxNonImpostors
        bool drawn3DLastFrame = false;
        bool hasCompleteImpostor = false;
        U32 heldFrames = 0u;       // frames since the demotion was first wanted
        double heldSec = 0.0;
    };

    bool nearDemoteHoldKeeps3D(const NearDemoteHoldInput& in) noexcept
    {
        if (in.nearMeters > kNearDemoteHoldMeters || in.crowdRank >= in.rankLimit + kNearDemoteHoldExtraRanks ||
            !in.drawn3DLastFrame)
        {
            return false;
        }
        return !in.hasCompleteImpostor || in.heldFrames < kNearDemoteHoldFrames || in.heldSec < kNearDemoteHoldSec;
    }

    // Round 24: crowd rank from which the main 3D seat no longer applies this frame. Ranks are
    // scanned from the limit on; the result is the rank of the first owner drawn in 3D last
    // frame beyond the kMaxMain3DSeats nearest such owners, or 0xFFFFFFFF when there are fewer.
    template <typename DrawnLastFrameAtRank>
    U32 main3DSeatRankCutoff(U32 rankLimit, U32 rankedCount, DrawnLastFrameAtRank&& drawnLastFrameAtRank)
    {
        U32 drawnOwners = 0u;
        for (U32 rank = rankLimit; rank < rankedCount; ++rank)
        {
            if (drawnLastFrameAtRank(rank) && drawnOwners++ == kMaxMain3DSeats)
            {
                return rank;
            }
        }
        return 0xFFFFFFFFu;
    }

    SceneCrowdPrepassTlsState& sceneCrowdPrepassTlsState() noexcept
    {
        static thread_local SceneCrowdPrepassTlsState sTls;
        return sTls;
    }

    inline U32& lastAvatarReadyTexTotalCountTls() noexcept
    {
        static thread_local U32 sTotal = 0u;
        return sTotal;
    }

    U32 countAvatarReadyTexturesForCrowd(
        LLVOAvatar* avp,
        SceneWorldTexResolver& texResolver,
        std::unordered_map<const LLViewerObject*, AttachmentBranch>& attachmentBranches,
        Step2aAvatarSample* profile) noexcept
    {
        auto& sAttachmentBranches = attachmentBranches;
        if (!avp || avp->isDead())
        {
            lastAvatarReadyTexTotalCountTls() = 0u;
            return 0u;
        }
        U32 readyCnt = 0u;
        U32 totalCnt = 0u;
        auto isTexReady = [&](const LLViewerTexture* t, bool isNormalRole = false) noexcept -> bool {
            if (!t) return false;
            const LLUUID& id = t->getID();
            if (id.isNull() ||
                id == IMG_DEFAULT ||
                id == IMG_DEFAULT_AVATAR ||
                id == IMG_INVISIBLE ||
                id == IMG_WHITE)
            {
                return false;
            }
            ++totalCnt;
            const U32 residentExt = texResolver.lookupKnownResidentTexExtent(t, 0u, isNormalRole);
            const U32 fullExt = static_cast<U32>(std::max<S32>(
                0, std::max<S32>(t->getFullWidth(), t->getFullHeight())));
            return firedodo_d3d12_avatar_impostor::isD3D12TextureSrvResidentForBake(residentExt, fullExt);
        };
        for (U32 bi = 0u; bi < static_cast<U32>(LLAvatarAppearanceDefines::BAKED_NUM_INDICES); ++bi)
        {
            if (isTexReady(avp->getBakedTexture(static_cast<U8>(bi)), false)) ++readyCnt;
        }
        auto countObjReadyTex = [&](const LLViewerObject* obj) noexcept {
            if (!obj || obj->isDead() || obj->isHUDAttachment()) return;
            const U8 nTe = obj->getNumTEs();
            if (profile != nullptr)
            {
                ++profile->textureReadyObjects;
                profile->textureReadyTEs += nTe;
            }
            for (U8 ti = 0u; ti < nTe; ++ti)
            {
                const LLTextureEntry* te = obj->getTE(ti);
                if (!te) continue;
                const LLGLTFMaterial* rawGltfMat = te->getGLTFRenderMaterial();
                if (const auto* fgm = rawGltfMat ? dynamic_cast<const LLFetchedGLTFMaterial*>(rawGltfMat) : nullptr)
                {
                    auto resolveGltfRoleTex = [&](U32 roleIdx, const LLPointer<LLViewerFetchedTexture>& matSlot) noexcept -> const LLViewerTexture* {
                        if (matSlot.notNull())
                        {
                            return matSlot.get();
                        }
                        const LLUUID& roleId = fgm->mTextureId[roleIdx];
                        if (roleId.notNull() &&
                            LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(roleId))
                        {
                            return avp->getBakedTexture(
                                LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(roleId));
                        }
                        return nullptr;
                    };
                    if (isTexReady(resolveGltfRoleTex(LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR, fgm->mBaseColorTexture), false)) ++readyCnt;
                    if (isTexReady(resolveGltfRoleTex(LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, fgm->mNormalTexture), true)) ++readyCnt;
                    if (isTexReady(resolveGltfRoleTex(LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, fgm->mMetallicRoughnessTexture), false)) ++readyCnt;
                    if (isTexReady(resolveGltfRoleTex(LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, fgm->mEmissiveTexture), false)) ++readyCnt;
                }
                else if (isTexReady(obj->getTEImage(ti), false))
                {
                    ++readyCnt;
                }
            }
        };
        static thread_local std::vector<const LLViewerObject*> sAttReadyStack;
        for (const auto& attPair : avp->mAttachmentPoints)
        {
            if (!attPair.second || attPair.second->getIsHUDAttachment()) continue;
            for (const LLPointer<LLViewerObject>& attRoot : attPair.second->mAttachedObjects)
            {
                if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                if constexpr (kCacheAttachmentOwnerHierarchy)
                {
                    if (attRoot->getChildren().empty())
                    {
                        countObjReadyTex(attRoot.get());
                        continue;
                    }
                    auto foundBr = sAttachmentBranches.find(attRoot.get());
                    if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                    {
                        const auto& brNodes = foundBr->second.nodes;
                        for (std::size_t ni = 0u; ni < brNodes.size();)
                        {
                            const LLViewerObject* brObj = brNodes[ni].object;
                            if (!brObj || brObj->isDead() || brObj->isHUDAttachment())
                            {
                                ni = brNodes[ni].end;
                                continue;
                            }
                            countObjReadyTex(brObj);
                            ++ni;
                        }
                        continue;
                    }
                }
                sAttReadyStack.clear();
                sAttReadyStack.push_back(attRoot.get());
                while (!sAttReadyStack.empty())
                {
                    const LLViewerObject* curObj = sAttReadyStack.back();
                    sAttReadyStack.pop_back();
                    countObjReadyTex(curObj);
                    for (const LLPointer<LLViewerObject>& ch : curObj->getChildren())
                    {
                        if (ch.notNull() && !ch->isDead() && !ch->isHUDAttachment())
                        {
                            sAttReadyStack.push_back(ch.get());
                        }
                    }
                }
            }
        }
        lastAvatarReadyTexTotalCountTls() = totalCnt;
        const LLUUID avId = avp->getID();
        std::uint64_t avLo = 0u;
        std::uint64_t avHi = 0u;
        std::memcpy(&avLo, avId.mData, 8u);
        std::memcpy(&avHi, avId.mData + 8u, 8u);
        if (CrowdAvatarImpostorRecord* recPtr = sCrowdImpostorTracker.findMutablePtr(avLo, avHi))
        {
            recPtr->cachedTotalTexCount = totalCnt;
        }
        return readyCnt;
    }

    void runSceneCrowdAndOwnerPrepass(SceneCrowdPrepassContext& ctx)
    {
        auto& tls = sceneCrowdPrepassTlsState();
        auto& sAttachmentBranches = tls.attachmentBranches;
        auto& sAttachmentBranchNodes = tls.attachmentBranchNodes;
        auto& sFrameAvatarAttachmentRanges = tls.frameAvatarAttachmentRanges;
        auto& sFrameActiveAvatarAttachmentPoints = tls.frameActiveAvatarAttachmentPoints;
        auto& sOwnerAvatarPrimVbSummaries = tls.ownerAvatarPrimVbSummaries;
        auto& sOwnerAvatarPrimSummaryComplete = tls.ownerAvatarPrimSummaryComplete;
        auto& sOwnerTableGeneration = tls.ownerTableGeneration;

        LLViewerCamera* cam = ctx.cam;
        const LLVector3& orig = ctx.orig;
        const LLVector3& up = ctx.up;
        const float zFar = ctx.zFar;
        const std::array<float, 3>& camOriginArr = ctx.camOriginArr;
        const std::array<float, 3>& camFwdArr = ctx.camFwdArr;
        const std::array<float, 3>& camUpArr = ctx.camUpArr;
        const U32 frameNum = ctx.frameNum;
        auto* const riggedBindProbe = ctx.riggedBindProbe;
        const bool profileClubScene = ctx.profileClubScene;
        const bool useOwnerFaceBindingStamp = ctx.useOwnerFaceBindingStamp;
        auto* const ownerFaceBindingProbe = ctx.ownerFaceBindingProbe;
        const bool profileStep2aAvatars = ctx.profileStep2aAvatars;
        const bool sample2bAvClock = ctx.sample2bAvClock;
        const bool profileStep2aSubPhases = ctx.profileStep2aSubPhases;
        const auto clubNow = [sample2bAvClock] {
            return sample2bAvClock ? ClubClock::now() : ClubClock::time_point{};
        };
        const auto subPhaseNow = [profileStep2aSubPhases] {
            return profileStep2aSubPhases ? ClubClock::now() : ClubClock::time_point{};
        };
        const bool frameCameraTeleportCut32m = ctx.frameCameraTeleportCut32m;
        const bool asyncRiggedPackAllowedForRemote = ctx.asyncRiggedPackAllowedForRemote;
        const bool planarMirrorActive = ctx.planarMirrorActive;
        const bool sunShadowSweepActive = ctx.sunShadowSweepActive;
        const std::array<float, 3>& sunShadowToLight = ctx.sunShadowToLight;
        const double curSceneElapsedSec = ctx.curSceneElapsedSec;
        const bool inInitialWarmupWindow = ctx.inInitialWarmupWindow;
        auto& step2aAvatarSample = *ctx.step2aAvatarSample;
        auto& sActive3DCrowdCountThisFrame = *ctx.active3DCrowdCountThisFrame;
        U32& frameWorldMutSkipped = *ctx.frameWorldMutSkipped;
        U32& frameAvatarWakesDeferred = *ctx.frameAvatarWakesDeferred;
        U32& frameOwnerHierarchyMode = *ctx.frameOwnerHierarchyMode;
        ClubClock::time_point& tSubBeforeRoster = *ctx.tSubBeforeRoster;
        ClubClock::time_point& tSubBeforeOwner = *ctx.tSubBeforeOwner;
        ClubClock::time_point& tOwnerHierarchy = *ctx.tOwnerHierarchy;
        ClubClock::time_point& tOwnerObjectList = *ctx.tOwnerObjectList;
        ClubClock::time_point& tOwnerBridge = *ctx.tOwnerBridge;
        ClubAttachmentOwnerProfile& clubAttachmentOwners = *ctx.clubAttachmentOwners;
        ClubOwnerFaceValidationProfile& clubOwnerFaceValidation = *ctx.clubOwnerFaceValidation;
        auto& sRiggedSliceCache = *ctx.riggedSliceCache;
        auto& sRiggedOwnerSliceKeys = *ctx.riggedOwnerSliceKeys;
        U32& sRiggedArrivalBurstFrames = *ctx.riggedArrivalBurstFrames;
        std::uint64_t& sRiggedBindArenaGeneration = *ctx.riggedBindArenaGeneration;
        auto& sFrameAdmittedUploadAvatarIds = *ctx.frameAdmittedUploadAvatarIds;
        auto canAdmitRiggedBatchCommit = [&](const LLVOAvatar* avatar, U32 totalBatchVerts, U32 totalBatchIndices,
                                            U32 extraPlannedVerts = 0u, U32 extraPlannedIndices = 0u, U64 extraPlannedBytes = 0u) noexcept -> bool {
            return ctx.canAdmitRiggedBatchCommit
                ? ctx.canAdmitRiggedBatchCommit(avatar, totalBatchVerts, totalBatchIndices, extraPlannedVerts, extraPlannedIndices, extraPlannedBytes)
                : false;
        };

    auto* const avatarProfile = profileStep2aAvatars ? &step2aAvatarSample.emplace() : nullptr;
    const auto avatarNow = [avatarProfile] {
        return avatarProfile ? ClubClock::now() : ClubClock::time_point{};
    };

    static thread_local std::unordered_map<U32, std::uint64_t> sAvatarAttachmentDirtyEpoch;
    static const bool testFullAvatarRezStatus = [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_FULL_AVATAR_REZ_STATUS");
        return value && std::strcmp(value, "1") == 0;
    }();
    auto* const rezThresholdProbe = ctx.rezThresholdProbe;
    if (rezThresholdProbe)
    {
        *rezThresholdProbe = {};
        rezThresholdProbe->viewerFrame = frameNum;
        rezThresholdProbe->w66Enabled = avatarProfile != nullptr;
    }
    const bool observeRezQueries = avatarProfile || rezThresholdProbe;
    const U32 curRezWorldTexCommitSerial =
        nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire);
    auto computeAvatarRezFastMetaSig = [](const LLVOAvatar& avatar, S32 optOverallApp = -1) noexcept -> std::uint64_t {
        std::uint64_t h = 14695981039346656037ULL;
        auto mixRez = [&](std::uint64_t v) noexcept {
            h = (h ^ v) * 1099511628211ULL;
        };
        mixRez(avatar.isSelf() ? 1u : 0u);
        mixRez(avatar.isFullyLoaded() ? 1u : 0u);
        const U32 overallAppU32 = (optOverallApp >= 0)
            ? static_cast<U32>(optOverallApp)
            : static_cast<U32>(avatar.getOverallAppearance());
        mixRez(static_cast<std::uint64_t>(overallAppU32));
        mixRez(avatar.getIsAppearanceAnimating() ? 1u : 0u);
        mixRez(static_cast<std::uint64_t>(static_cast<U32>(avatar.getNumTEs())));
        mixRez(static_cast<std::uint64_t>(avatar.mAttachmentPoints.size()));
        mixRez(static_cast<std::uint64_t>(avatar.mSimAttachments.size()));
        mixRez(static_cast<std::uint64_t>(avatar.mPendingAttachment.size()));
        const U32 avLocalId = static_cast<U32>(avatar.getLocalID());
        if (avLocalId != 0u)
        {
            if (const auto itEp = sAvatarAttachmentDirtyEpoch.find(avLocalId);
                itEp != sAvatarAttachmentDirtyEpoch.end())
            {
                mixRez(itEp->second);
            }
        }
        return (h != 0u) ? h : 1u;
    };
    auto computeAvatarRezAppearanceEpochSig = [](const LLVOAvatar& avatar, std::uint64_t fastMetaSig) noexcept -> std::uint64_t {
        std::uint64_t h = fastMetaSig;
        auto mixRez = [&](std::uint64_t v) noexcept {
            h = (h ^ v) * 1099511628211ULL;
        };
        const U32 numTEs = static_cast<U32>(avatar.getNumTEs());
        if (const auto* dict = LLAvatarAppearance::getDictionary())
        {
            for (U32 bi = 0u; bi < static_cast<U32>(LLAvatarAppearanceDefines::BAKED_NUM_INDICES); ++bi)
            {
                const auto* be = dict->getBakedTexture(
                    static_cast<LLAvatarAppearanceDefines::EBakedTextureIndex>(bi));
                if (be && static_cast<U32>(be->mTextureIndex) < numTEs)
                {
                    if (const LLViewerTexture* bt = avatar.getTEImage(static_cast<U8>(be->mTextureIndex)))
                    {
                        std::uint64_t idLo = 0u;
                        std::uint64_t idHi = 0u;
                        std::memcpy(&idLo, bt->getID().mData, 8u);
                        std::memcpy(&idHi, bt->getID().mData + 8u, 8u);
                        mixRez(idLo);
                        mixRez(idHi);
                        mixRez((static_cast<std::uint64_t>(std::max<S32>(0, bt->getWidth())) << 16u) |
                               static_cast<std::uint64_t>(std::max<S32>(0, bt->getHeight())));
                    }
                    else
                    {
                        mixRez(0u);
                    }
                }
            }
        }
        return (h != 0u) ? h : 1u;
    };
    const auto hasRezzedAppearance = [avatarProfile, rezThresholdProbe, observeRezQueries, frameNum,
                                      curRezWorldTexCommitSerial, &computeAvatarRezFastMetaSig,
                                      &computeAvatarRezAppearanceEpochSig](
        const LLVOAvatar& avatar,
        bool requireTextures,
        U32 Step2aAvatarSample::*queries,
        ClubClock::duration Step2aAvatarSample::*elapsed,
        CrowdAvatarImpostorRecord* optRec = nullptr,
        S32 optOverallApp = -1) {
        const auto query = [&avatar, requireTextures] {
            if (testFullAvatarRezStatus)
            {
                return avatar.getRezzedStatus() >= (requireTextures ? 2 : 1);
            }
            return avatar.hasRezzedAppearance(requireTextures);
        };
        CrowdAvatarImpostorRecord* recPtr = optRec;
        if (!recPtr)
        {
            const LLUUID avId = avatar.getID();
            std::uint64_t avLo = 0u;
            std::uint64_t avHi = 0u;
            std::memcpy(&avLo, avId.mData, 8u);
            std::memcpy(&avHi, avId.mData + 8u, 8u);
            recPtr = sCrowdImpostorTracker.findMutablePtr(avLo, avHi);
        }
        std::uint64_t curFastMetaSig = 0u;
        std::uint64_t curRezSig = 0u;
        if (recPtr != nullptr)
        {
            curFastMetaSig = computeAvatarRezFastMetaSig(avatar, optOverallApp);
            const CrowdAvatarRezCacheSlot& slot = recPtr->rezAppearanceCache[requireTextures ? 1u : 0u];
            // Settled remote avatars with unchanged O(1) appearance metadata already verified rezzed
            // (slot.cachedRezzed == true) do not regress to unrezzed when unrelated world prim textures commit;
            // reuse across 23/24 stagger frames (unrezzed slots still re-check every frame immediately).
            if (!avatar.isSelf() &&
                !avatar.getIsAppearanceAnimating() &&
                avatar.mPendingAttachment.empty() &&
                slot.rezFastMetaSig != 0u &&
                slot.rezFastMetaSig == curFastMetaSig &&
                shouldReuseAvatarRezAppearanceCache(
                    slot,
                    recPtr->uuidLo,
                    recPtr->uuidHi,
                    slot.rezEpochSig,
                    frameNum,
                    curRezWorldTexCommitSerial,
                    false,
                    testFullAvatarRezStatus,
                    true))
            {
                if (rezThresholdProbe)
                {
                    auto& counts = requireTextures ? rezThresholdProbe->policy : rezThresholdProbe->roster;
                    ++(testFullAvatarRezStatus ? counts.full : counts.threshold);
                }
                return true;
            }
            curRezSig = computeAvatarRezAppearanceEpochSig(avatar, curFastMetaSig);
            if (shouldReuseAvatarRezAppearanceCache(
                    slot,
                    recPtr->uuidLo,
                    recPtr->uuidHi,
                    curRezSig,
                    frameNum,
                    curRezWorldTexCommitSerial,
                    avatar.isSelf(),
                    testFullAvatarRezStatus))
            {
                if (rezThresholdProbe)
                {
                    auto& counts = requireTextures ? rezThresholdProbe->policy : rezThresholdProbe->roster;
                    ++(testFullAvatarRezStatus ? counts.full : counts.threshold);
                }
                return true;
            }
        }
        const auto before = (observeRezQueries && avatarProfile) ? ClubClock::now() : ClubClock::time_point{};
        const bool rezzed = query();
        if (observeRezQueries)
        {
            if (avatarProfile)
            {
                avatarProfile->*elapsed += ClubClock::now() - before;
                ++(avatarProfile->*queries);
            }
            if (rezThresholdProbe)
            {
                auto& counts = requireTextures ? rezThresholdProbe->policy : rezThresholdProbe->roster;
                ++(testFullAvatarRezStatus ? counts.full : counts.threshold);
            }
        }
        if (recPtr != nullptr)
        {
            CrowdAvatarRezCacheSlot& slot = recPtr->rezAppearanceCache[requireTextures ? 1u : 0u];
            slot.valid = true;
            slot.cachedRezzed = rezzed;
            slot.rezEpochSig = curRezSig;
            slot.rezFastMetaSig = curFastMetaSig;
            slot.cachedFrame = frameNum;
            slot.cachedTexCommitSerial = curRezWorldTexCommitSerial;
            slot.isSelf = avatar.isSelf();
            slot.testFullRezStatus = testFullAvatarRezStatus;
            if (!requireTextures && !rezzed)
            {
                recPtr->rezAppearanceCache[1u].valid = false;
            }
        }
        return rezzed;
    };

    constexpr std::size_t kMaxAttachmentBranchNodes = 32768u;
    constexpr std::size_t kMaxAttachmentBranches = 4096u;

    auto countAvatarReadyTexturesForCrowd = [&](LLVOAvatar* avp, Step2aAvatarSample* profile = nullptr) noexcept -> U32 {
        return ::firedodo_d3d12_scene::countAvatarReadyTexturesForCrowd(avp, *ctx.texResolver, sAttachmentBranches, profile);
    };

    static thread_local const LLViewerRegion* sAttachmentAgentRegion = nullptr;
    static thread_local U64 sAttachmentAgentRegionHandle = 0u;
    static thread_local bool sOwnerTableSnapshotValid = false;
    struct PrevOwnerSlotIdentity
    {
        const LLVOAvatar* avatarp = nullptr;
        U32 avLocalId = 0u;
        std::uint64_t uuidLo = 0u;
        std::uint64_t uuidHi = 0u;
    };
    static thread_local std::vector<PrevOwnerSlotIdentity> sPrevOwnerSlotOrder;
    static thread_local bool sOwnerTableEverBuilt = false;
    static thread_local std::vector<const LLViewerObject*> sFrameDirtyOwnerBranchRoots;
    static thread_local std::vector<U32> sFrameDirtyOwnerAvatarLocalIds;
    static thread_local std::vector<U32> sFrameFaceBindingVerifyAvatarLocalIds;
    static thread_local std::uint64_t sLastObservedOwnerFaceBindingEpoch = 0u;
    static thread_local bool sFrameAnyFaceBindingVerifyRequired = false;
    static thread_local bool sFrameOwnerFullRebuildRequired = false;

    sReservedImpostorBakeOrder.clear();
    auto& attInvalidationTracker = firedodo_step2a_cache::threadAttachmentInvalidationTracker();
    auto& avVertBudgetCache = firedodo_step2a_cache::threadAvatarRiggedVertBudgetCache();
    const auto* curOwnerAgentRegion = gAgent.getRegion();
    const U64 curOwnerAgentRegionHandle = curOwnerAgentRegion ? curOwnerAgentRegion->getHandle() : 0u;
    noteAgentRegionForFirstBake(curOwnerAgentRegionHandle, frameNum, curSceneElapsedSec);
    sFrameDirtyOwnerBranchRoots.clear();
    sFrameDirtyOwnerAvatarLocalIds.clear();
    sFrameFaceBindingVerifyAvatarLocalIds.clear();
    sFrameAnyFaceBindingVerifyRequired = false;
    sFrameOwnerFullRebuildRequired = false;
    if constexpr (kCacheAttachmentOwnerHierarchy)
    {
        const std::uint64_t curOwnerFaceBindingEpoch = firedodo_step2a_cache::ownerFaceBindingEpoch();
        firedodo_step2a_cache::AttachmentInvalidationDelta attDelta{};
        attInvalidationTracker.consumePending(attDelta);
        const std::uint64_t globalFaceBindingDelta =
            (sLastObservedOwnerFaceBindingEpoch != 0u && curOwnerFaceBindingEpoch >= sLastObservedOwnerFaceBindingEpoch)
                ? (curOwnerFaceBindingEpoch - sLastObservedOwnerFaceBindingEpoch)
                : 0u;
        sLastObservedOwnerFaceBindingEpoch = curOwnerFaceBindingEpoch;
        sFrameAnyFaceBindingVerifyRequired =
            attDelta.anyFaceBindingVerifyRequired ||
            (globalFaceBindingDelta > attDelta.faceBindingMutationsSinceLastConsume);
        if (!attDelta.faceBindingVerifyAvatarLocalIds.empty())
        {
            sFrameFaceBindingVerifyAvatarLocalIds.assign(
                attDelta.faceBindingVerifyAvatarLocalIds.begin(),
                attDelta.faceBindingVerifyAvatarLocalIds.end());
        }
        frameWorldMutSkipped = static_cast<U32>(
            std::min<std::uint64_t>(attDelta.skippedWorldMutationsSinceLastConsume, UINT32_MAX));

        // Region transition clears all cached attachment branches, owner snapshots, and avatar caches.
        if (sAttachmentAgentRegion != curOwnerAgentRegion ||
            sAttachmentAgentRegionHandle != curOwnerAgentRegionHandle)
        {
            sAttachmentBranches.clear();
            sAttachmentBranchNodes = 0u;
            sOwnerAvatarPrimVbSummaries.clear();
            sAttachmentAgentRegion = curOwnerAgentRegion;
            sAttachmentAgentRegionHandle = curOwnerAgentRegionHandle;
            sOwnerTableSnapshotValid = false;
            sPrevOwnerSlotOrder.clear();
            sOwnerTableEverBuilt = false;
            sFrameOwnerFullRebuildRequired = true;
            sAvatarAttachmentDirtyEpoch.clear();
            sAvatarPolicySideCache.clear();
            avVertBudgetCache.clear();
            attInvalidationTracker.clearAll();
        }
        else if (attDelta.fullBranchFlushRequired)
        {
            sAttachmentBranches.clear();
            sAttachmentBranchNodes = 0u;
            sOwnerAvatarPrimVbSummaries.clear();
            sOwnerTableSnapshotValid = false;
            sPrevOwnerSlotOrder.clear();
            sFrameOwnerFullRebuildRequired = true;
            sAvatarAttachmentDirtyEpoch.clear();
            avVertBudgetCache.clear();
            attInvalidationTracker.clearTrackedBranches();
        }
        else if (!attDelta.dirtyBranchRoots.empty() || !attDelta.dirtyAvatarLocalIds.empty() || attDelta.ownerTableDirty)
        {
            for (const std::uint32_t avId : attDelta.dirtyAvatarLocalIds)
            {
                if (avId != 0u)
                {
                    sFrameDirtyOwnerAvatarLocalIds.push_back(avId);
                    ++sAvatarAttachmentDirtyEpoch[avId];
                }
            }
            for (const void* dirtyRootVoid : attDelta.dirtyBranchRoots)
            {
                const std::uint32_t rootAvId = attInvalidationTracker.findAvatarLocalIdForRoot(dirtyRootVoid);
                if (rootAvId != 0u)
                {
                    if (std::find(
                            sFrameDirtyOwnerAvatarLocalIds.begin(),
                            sFrameDirtyOwnerAvatarLocalIds.end(),
                            rootAvId) == sFrameDirtyOwnerAvatarLocalIds.end())
                    {
                        sFrameDirtyOwnerAvatarLocalIds.push_back(rootAvId);
                    }
                    ++sAvatarAttachmentDirtyEpoch[rootAvId];
                }
                const auto* dirtyRoot = static_cast<const LLViewerObject*>(dirtyRootVoid);
                sFrameDirtyOwnerBranchRoots.push_back(dirtyRoot);
                auto itDirty = sAttachmentBranches.find(dirtyRoot);
                if (itDirty != sAttachmentBranches.end())
                {
                    sAttachmentBranchNodes -= itDirty->second.nodes.size();
                    sAttachmentBranches.erase(itDirty);
                }
                attInvalidationTracker.unregisterBranch(dirtyRootVoid);
            }
            if (attDelta.ownerTableDirty &&
                sFrameDirtyOwnerBranchRoots.empty() &&
                sFrameDirtyOwnerAvatarLocalIds.empty())
            {
                sOwnerTableSnapshotValid = false;
                sPrevOwnerSlotOrder.clear();
                sFrameOwnerFullRebuildRequired = true;
            }
        }
        // Roster and root membership stay live. Retire branches no longer visited.
        if ((frameNum & 63u) == 0u)
        {
            std::erase_if(sAttachmentBranches, [&](const auto& entry) {
                if (frameNum >= entry.second.lastSeenFrame &&
                    (frameNum - entry.second.lastSeenFrame) < 64u)
                {
                    return false;
                }
                sAttachmentBranchNodes -= entry.second.nodes.size();
                attInvalidationTracker.unregisterBranch(entry.first);
                if (std::find(sFrameDirtyOwnerBranchRoots.begin(),
                              sFrameDirtyOwnerBranchRoots.end(),
                              static_cast<const void*>(entry.first)) == sFrameDirtyOwnerBranchRoots.end())
                {
                    sFrameDirtyOwnerBranchRoots.push_back(entry.first);
                }
                return true;
            });
        }
        if ((frameNum & 255u) == 0u)
        {
            avVertBudgetCache.pruneStale(frameNum, 600u);
            for (auto itSide = sAvatarPolicySideCache.begin(); itSide != sAvatarPolicySideCache.end();)
            {
                if (frameNum < itSide->second.lastSeenFrame ||
                    (frameNum - itSide->second.lastSeenFrame) >= 600u)
                {
                    itSide = sAvatarPolicySideCache.erase(itSide);
                }
                else
                {
                    ++itSide;
                }
            }
        }
    }

    // Pre-Step-2a Deterministic Crowd Evaluation, Unrigged/Rigged Attachment Owner Hash Table,
    // and Multi-Core Parallel Tier-0/1 Bone-Palette Pose & Bounds Prep (0 block-scope worker TLS).
    {
        tSubBeforeRoster = subPhaseNow();
        const auto rosterPhaseNow = [avatarProfile]() noexcept {
            return (!gHeadlessClient || avatarProfile != nullptr) ? ClubClock::now() : ClubClock::time_point{};
        };
        const auto tAvatarRoster = rosterPhaseNow();
        static std::vector<U32> sPrevFrameEyeCorneaAvatars;
        sPrevFrameEyeCorneaAvatars.clear();
        for (const auto& prevDec : sRoFrameAvatarDecisions)
        {
            if (prevDec.avLocalId != 0u && prevDec.observedEyeCorneaOverlayThisFrame)
            {
                sPrevFrameEyeCorneaAvatars.push_back(prevDec.avLocalId);
            }
        }
        sRoFrameAvatarDecisions.clear();
        sRoFrameAvatarDecisions.push_back(FrameAvatarDecisionEntry{}); // index 0 = none
        sActive3DCrowdCountThisFrame = 0u;
        // Round 28: generated avatar LODs replace crowd and distance impostors when
        // FiredodoAvatarGeneratedLods is on. Complexity and friends-only rules still apply.
        firedodo_d3d12_avatar_generated_lod::beginFrame(frameNum);
        const bool generatedLodMode = firedodo_d3d12_avatar_generated_lod::activeThisFrame();
        sCrowdImpostorTracker.pruneStale(frameNum);

        const U32 rawMaxNonImp = gSavedSettings.controlExists("RenderAvatarMaxNonImpostors")
            ? gSavedSettings.getU32("RenderAvatarMaxNonImpostors")
            : 24u;
        static LLCachedControl<bool> sAutoTuneImpostorByDist(gSavedSettings, "AutoTuneImpostorByDistEnabled", false);
        static LLCachedControl<F32> sAutoTuneImpostorDistMeters(gSavedSettings, "AutoTuneImpostorFarAwayDistance", 64.0f);
        static LLCachedControl<S32> sAvatarComplexityMode(gSavedSettings, "RenderAvatarComplexityMode", 0);
        const bool autoTuneImpostorByDist = !generatedLodMode && sAutoTuneImpostorByDist();
        const float autoTuneImpostorDistMeters = std::max(4.0f, sAutoTuneImpostorDistMeters());
        const S32 complexityRenderMode = sAvatarComplexityMode();
        // Round 46/47: closed-loop GPU+CPU crowd budget regulator in generated-LOD mode.
        // Round 47: opt-in (FIREDODO_D3D12_CROWD_BUDGET=1) because enabling crowd impostor caps
        // under CPU harvest load caused white loading crystals, classic Linden fallback bodies,
        // and impostor-bake fenceWait storms on distant club avatars.
        static thread_local firedodo_d3d12_crowd_budget::CrowdBudgetRegulator sCrowdBudgetReg;
        static thread_local U32 sPrevActive3DCrowdCount = 0u;
        static const bool sCrowdBudgetEnabled = []() noexcept {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool enabled = false;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_CROWD_BUDGET") == 0 && raw != nullptr)
            {
                enabled = firedodo_d3d12_crowd_budget::parseCrowdBudgetEnabled(raw);
                std::free(raw);
            }
            return enabled;
#else
            return firedodo_d3d12_crowd_budget::parseCrowdBudgetEnabled(std::getenv("FIREDODO_D3D12_CROWD_BUDGET"));
#endif
        }();
        U32 dynamicCrowdSeatCap = 0u;
        if (generatedLodMode && sCrowdBudgetEnabled && !gHeadlessClient)
        {
            double lastGpuMs = 0.0;
            double lastHarvMs = 0.0;
            ::firedodoQueryLastFrameGpuAndHarvestMs(lastGpuMs, lastHarvMs);
            const auto cbRes = sCrowdBudgetReg.update(lastGpuMs, lastHarvMs, sPrevActive3DCrowdCount);
            dynamicCrowdSeatCap = cbRes.seatCap;
            if (cbRes.changed || (frameNum % 300u) == 0u)
            {
                LL_INFOS("Firedodo") << "[D3D12CrowdBudget] frame=" << frameNum
                    << " seatCap=" << cbRes.seatCap
                    << " activeAv=" << sPrevActive3DCrowdCount
                    << " gpuEmaMs=" << cbRes.gpuEmaMs
                    << " harvEmaMs=" << cbRes.harvestEmaMs
                    << " pressure=" << cbRes.pressure
                    << " changed=" << (cbRes.changed ? 1 : 0) << LL_ENDL;
            }
        }
        else if (!generatedLodMode)
        {
            sCrowdBudgetReg.reset();
        }
        // Round 129 (Step 4): Opt-in decoupled CPU/GPU Crowd Regulator (FIREDODO_D3D12_SPLIT_CROWD_REGULATOR=1).
        // CPU spikes tighten animation/skin cadence without evicting near 3D seats when GPU has headroom;
        // GPU pressure independently adjusts 3D seat cap + animated proxy LOD bias.
        static thread_local firedodo_d3d12_split_crowd_regulator::SplitCrowdRegulator sSplitCrowdReg;
        const bool userRequestedNoNonImpostorLimit =
            (rawMaxNonImp == 0u) ||
            (rawMaxNonImp >= static_cast<U32>(LLVOAvatar::NON_IMPOSTORS_MAX_SLIDER));
        const bool splitRegEnabled =
            firedodo_d3d12_split_crowd_regulator::splitCrowdRegulatorEnvEnabled() &&
            !gHeadlessClient &&
            dynamicCrowdSeatCap == 0u &&
            !userRequestedNoNonImpostorLimit;
        std::uint8_t splitCpuCadenceLevel = 0u;
        bool splitRegGpuUnderPressure = false;
        bool splitRegGpuRecovered = true;
        if (splitRegEnabled)
        {
            const U32 userMaxSeats = std::max<U32>(1u, rawMaxNonImp);
            const U32 userMinSeats = std::min<U32>(8u, userMaxSeats);
            const U32 userCpuOverflowFloor = std::min<U32>(10u, userMaxSeats);
            sSplitCrowdReg.setSeatBounds(userMinSeats, userMaxSeats, userCpuOverflowFloor);
            double splitGpuMs = 0.0;
            double splitHarvMs = 0.0;
            ::firedodoQueryLastFrameGpuAndHarvestMs(splitGpuMs, splitHarvMs);
            // Decouple DXR/PT Full cost from the avatar raster crowd regulator: feed raster-only
            // GPU pass time (copyUpload + shadow + planarMirror + opaque + alpha) when available
            // so ray tracing does not pin gpuSeatCap=8 and gpuLodBias=2 while raster has headroom.
            const double splitRasterGpuMs = ::firedodoQueryLastFrameGpuRasterMs();
            const double effSplitGpuMs =
                (std::isfinite(splitRasterGpuMs) && splitRasterGpuMs > 0.0) ? splitRasterGpuMs : splitGpuMs;
            const double splitAvHarvMs = ::firedodoQueryLastFrameAvatarHarvestMs();
            const double effAvHarvMs = (splitAvHarvMs > 0.0) ? splitAvHarvMs : splitHarvMs;
            const auto prevGpuCap = sSplitCrowdReg.gpuSeatCap();
            const auto prevCpuLvl = sSplitCrowdReg.cpuCadenceLevel();
            const auto splitDec = sSplitCrowdReg.update(effSplitGpuMs, effAvHarvMs, sPrevActive3DCrowdCount);
            dynamicCrowdSeatCap = splitDec.gpuSeatCap;
            splitCpuCadenceLevel = splitDec.cpuCadenceLevel;
            // Fynd 2: Propagate genuine raster-only GPU pressure from SplitCrowdRegulator
            // to downstream pressure consumers (cost-weighted rank, shadow culling, generated LOD).
            splitRegGpuUnderPressure = (splitDec.gpuProxyLodBias > 0u);
            splitRegGpuRecovered = !splitRegGpuUnderPressure && (splitDec.gpuPressure <= 0.85f);

            auto& splitTel = firedodo_d3d12_split_crowd_regulator::splitCrowdRegulatorTelemetry();
            splitTel.gpuSeatCap.store(splitDec.gpuSeatCap, std::memory_order_relaxed);
            splitTel.gpuProxyLodBias.store(splitDec.gpuProxyLodBias, std::memory_order_relaxed);
            splitTel.cpuCadenceLevel.store(splitDec.cpuCadenceLevel, std::memory_order_relaxed);
            if (splitDec.gpuChanged)
            {
                if (splitDec.gpuSeatCap < prevGpuCap) splitTel.gpuStepDowns.fetch_add(1u, std::memory_order_relaxed);
                else if (splitDec.gpuSeatCap > prevGpuCap) splitTel.gpuStepUps.fetch_add(1u, std::memory_order_relaxed);
            }
            if (splitDec.cpuChanged)
            {
                if (splitDec.cpuCadenceLevel > prevCpuLvl) splitTel.cpuLevelUps.fetch_add(1u, std::memory_order_relaxed);
                else if (splitDec.cpuCadenceLevel < prevCpuLvl) splitTel.cpuLevelDowns.fetch_add(1u, std::memory_order_relaxed);
            }
            if (splitDec.gpuChanged || splitDec.cpuChanged || (frameNum % 300u) == 0u)
            {
                LL_INFOS("Firedodo") << "[D3D12SplitCrowdReg] frame=" << frameNum
                    << " gpuSeatCap=" << splitDec.gpuSeatCap
                    << " gpuLodBias=" << static_cast<U32>(splitDec.gpuProxyLodBias)
                    << " cpuCadenceLvl=" << static_cast<U32>(splitDec.cpuCadenceLevel)
                    << " gpuEmaMs=" << splitDec.gpuEmaMs
                    << " rasterGpuMs=" << splitRasterGpuMs
                    << " rawGpuMs=" << splitGpuMs
                    << " avHarvEmaMs=" << splitDec.cpuEmaMs
                    << " gpuP=" << splitDec.gpuPressure
                    << " cpuP=" << splitDec.cpuPressure
                    << " activeAv=" << sPrevActive3DCrowdCount << LL_ENDL;
            }
        }
        // Round 51 + Round 59 (Gap G1-G3): Hybrid Generated-LOD (near/mid) + Distant Impostors (far)
        // with closed-loop GPU+CPU auto crowd regulator (default ON, FIREDODO_D3D12_AUTO_CROWD_REGULATOR=0).
        // Strictly inert outside generatedLodMode (preserves classic non-LOD & all W21 fixtures)
        // or when FIREDODO_D3D12_HYBRID_DISTANT_IMPOSTORS=0 or opt-in FIREDODO_D3D12_CROWD_BUDGET=1.
        static thread_local firedodo_d3d12_hybrid_impostor::HybridImpostorController sHybridImpostorCtrl;
        const auto& hybridCfg = firedodo_d3d12_hybrid_impostor::cachedHybridConfig();
        const bool prevHybridActive = sHybridImpostorCtrl.isActive();
        const U32 prevHybridRegCap = sHybridImpostorCtrl.regulatedSeatCap();
        double hybridLastGpuMs = 0.0;
        double hybridLastHarvMs = 0.0;
        double hybridLastAvatarHarvMs = 0.0;
        const bool needHybridTimingQuery =
            generatedLodMode && !gHeadlessClient && dynamicCrowdSeatCap == 0u &&
            hybridCfg.enabled && hybridCfg.autoRegulatorEnabled;
        const bool needClassicPressureTimingQuery =
            !generatedLodMode && !gHeadlessClient && hybridCfg.classicPressureCrowdOptEnabled;
        if (needHybridTimingQuery || needClassicPressureTimingQuery)
        {
            ::firedodoQueryLastFrameGpuAndHarvestMs(hybridLastGpuMs, hybridLastHarvMs);
            hybridLastAvatarHarvMs = ::firedodoQueryLastFrameAvatarHarvestMs();
        }
        // Round 120: Feed avatar-only Step 2bAv harvest timing (not total scene 2a+2b+2c) to
        // the auto-regulator so static room geometry cannot falsely throttle or trap seatCap.
        const double hybridRegHarvMs =
            firedodo_d3d12_hybrid_impostor::selectAutoRegHarvestMs(
                hybridLastAvatarHarvMs, hybridLastHarvMs);
        const bool adaptive3ZoneActiveNow =
            generatedLodMode && !gHeadlessClient && hybridCfg.enabled &&
            hybridCfg.adaptive3ZoneAvatarsEnabled && dynamicCrowdSeatCap == 0u &&
            !userRequestedNoNonImpostorLimit;
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.adaptive3ZoneActive.store(
            adaptive3ZoneActiveNow ? 1u : 0u, std::memory_order_relaxed);
        const U32 effectiveHybridSliderInput =
            firedodo_d3d12_hybrid_impostor::computeAdaptive3ZoneSliderInput(
                adaptive3ZoneActiveNow,
                hybridCfg.respectLowLegacySlider,
                rawMaxNonImp,
                static_cast<U32>(LLVOAvatar::NON_IMPOSTORS_MAX_SLIDER));
        const auto hybridDecision = sHybridImpostorCtrl.evaluate(
            generatedLodMode && !userRequestedNoNonImpostorLimit,
            !gHeadlessClient,
            dynamicCrowdSeatCap,
            effectiveHybridSliderInput,
            static_cast<U32>(LLVOAvatar::NON_IMPOSTORS_MAX_SLIDER),
            sPrevActive3DCrowdCount,
            hybridCfg,
            hybridLastGpuMs,
            hybridRegHarvMs);
        // Round 70: Interactive classic-mode GPU/CPU pressure tracker enabling R64 cost-weighted
        // crowd ranking and R65 pressure-aware avatar shadow culling outside Generated-LOD mode.
        static thread_local firedodo_d3d12_hybrid_impostor::ClassicCrowdPressureTracker sClassicCrowdPressureTracker;
        const auto classicPressureDecision = sClassicCrowdPressureTracker.evaluate(
            generatedLodMode,
            !gHeadlessClient,
            hybridCfg.classicPressureCrowdOptEnabled,
            sPrevActive3DCrowdCount,
            hybridCfg,
            hybridLastGpuMs,
            hybridRegHarvMs);
        const bool effectiveCrowdUnderPressure =
            hybridDecision.autoRegUnderPressure ||
            classicPressureDecision.underPressure ||
            splitRegGpuUnderPressure;
        const bool hybridDistantImpostorsActive = hybridDecision.active;
        const U32 hybridDistantSeatCap = hybridDecision.seatCap;
        if (hybridDecision.autoRegChanged)
        {
            const U32 curRegCap = sHybridImpostorCtrl.regulatedSeatCap();
            if (prevHybridRegCap == 0u || curRegCap < prevHybridRegCap)
            {
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.regStepDowns.fetch_add(1u, std::memory_order_relaxed);
            }
            else if (curRegCap > prevHybridRegCap)
            {
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.regStepUps.fetch_add(1u, std::memory_order_relaxed);
            }
        }
        // The slider endpoints disable crowd impostors. Within its range, nearby 3D
        // owners consume the first seats, with remaining seats subject to crowd budgets.
        const bool limitNonImpostors =
            !generatedLodMode &&
            (rawMaxNonImp >= 1u) &&
            (rawMaxNonImp < static_cast<U32>(LLVOAvatar::NON_IMPOSTORS_MAX_SLIDER)) ||
            hybridDistantImpostorsActive ||
            (dynamicCrowdSeatCap > 0u);
        const bool animatedProxyBudgetMode =
            !gHeadlessClient && firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled();
        const bool proxyVramSoftPressure =
            animatedProxyBudgetMode &&
            (::firedodoIsNativePtVramSoftPressure() || ::firedodoQueryUnifiedVramGovernorLevel() >= 2u);
        U32 maxNonImpostors = (dynamicCrowdSeatCap > 0u)
            ? dynamicCrowdSeatCap
            : (hybridDistantImpostorsActive
                   ? hybridDistantSeatCap
                   : (limitNonImpostors ? rawMaxNonImp : 0u));
        // Under VRAM soft pressure in Animated Proxy mode, smoothly shift up to 4 full-3D seats
        // onto High-tier Animated 3D Proxies (max 10 full-3D) so RiggedBindArena stays compact.
        if (limitNonImpostors && proxyVramSoftPressure && maxNonImpostors > 10u)
        {
            maxNonImpostors = 10u;
        }
        sFas17SceneTelemetry.maxNonImpostorsEffective.store(maxNonImpostors, std::memory_order_relaxed);
        sFas17SceneTelemetry.limitNonImpostorsActive.store(limitNonImpostors ? 1u : 0u, std::memory_order_relaxed);

        float normCamUp[3] = {camUpArr[0], camUpArr[1], camUpArr[2]};
        const float camUpLenSq =
            normCamUp[0] * normCamUp[0] + normCamUp[1] * normCamUp[1] + normCamUp[2] * normCamUp[2];
        if (camUpLenSq > 1e-8f && std::isfinite(camUpLenSq))
        {
            const float invUpLen = 1.0f / std::sqrt(camUpLenSq);
            normCamUp[0] *= invUpLen;
            normCamUp[1] *= invUpLen;
            normCamUp[2] *= invUpLen;
        }
        else
        {
            normCamUp[0] = 0.0f;
            normCamUp[1] = 0.0f;
            normCamUp[2] = 1.0f;
        }

        static thread_local std::array<float, 3> sCrowdLastCamOrigin{0.0f, 0.0f, 0.0f};
        static thread_local std::array<float, 3> sCrowdLastCamFwd{0.0f, 1.0f, 0.0f};
        static thread_local float sCrowdLastCamFov = 1.0472f;
        static thread_local bool sCrowdHasLastCamState = false;
        static thread_local U32 sCrowdCamSteadyFrames = 0u;
        {
            const LLViewerCamera* crowdCam = LLViewerCamera::getInstance();
            const float curCrowdFov = (crowdCam != nullptr && std::isfinite(crowdCam->getView()))
                ? static_cast<float>(crowdCam->getView())
                : 1.0472f;
            bool crowdCamMovingNow = false;
            if (sCrowdHasLastCamState)
            {
                const float cdx = camOriginArr[0] - sCrowdLastCamOrigin[0];
                const float cdy = camOriginArr[1] - sCrowdLastCamOrigin[1];
                const float cdz = camOriginArr[2] - sCrowdLastCamOrigin[2];
                const float cMoveSq = cdx * cdx + cdy * cdy + cdz * cdz;
                const float cFwdDot =
                    camFwdArr[0] * sCrowdLastCamFwd[0] +
                    camFwdArr[1] * sCrowdLastCamFwd[1] +
                    camFwdArr[2] * sCrowdLastCamFwd[2];
                const float cFovDelta = std::fabs(curCrowdFov - sCrowdLastCamFov);
                crowdCamMovingNow =
                    (std::isfinite(cMoveSq) && cMoveSq > (0.04f * 0.04f)) ||
                    (std::isfinite(cFwdDot) && cFwdDot < 0.9994f) ||
                    (std::isfinite(cFovDelta) && cFovDelta > 0.004f);
            }
            sCrowdLastCamOrigin = camOriginArr;
            sCrowdLastCamFwd = camFwdArr;
            sCrowdLastCamFov = curCrowdFov;
            sCrowdHasLastCamState = true;
            sCrowdCamSteadyFrames = crowdCamMovingNow
                ? 0u
                : std::min<U32>(sCrowdCamSteadyFrames + 1u, 10000u);
        }
        static thread_local std::vector<LLUUID> sBeyondFarSuppressedAvIds;
        sBeyondFarSuppressedAvIds.clear();

        constexpr float kNearCrowdDistanceSq = 6.5f * 6.5f;
        constexpr float kUrgentCrowdDistanceSq = firedodo_d3d12_avatar_impostor::kSelfProximityRankPriorityDistSq;
        constexpr float kNear3DExitMeters = 8.0f + firedodo_d3d12_avatar_impostor::kImpostorModeHysteresisDistMeters;
        auto forcedImpostorReason = [&](const FrameAvatarDecisionEntry& d) -> const char* {
            if (d.isJellyDoll) return "complexity";
            if (d.isSelf || d.avatarp->isControlAvatar()) return nullptr;
            if (complexityRenderMode > LLVOAvatar::AV_RENDER_LIMIT_BY_COMPLEXITY && d.avatarp->isBuddy())
                return nullptr;
            if (complexityRenderMode == LLVOAvatar::AV_RENDER_ONLY_SHOW_FRIENDS) return "friends-only";
            if (!d.culledOffFrustum && autoTuneImpostorByDist && d.distMeters > autoTuneImpostorDistMeters)
                return "distance-limit";
            return nullptr;
        };
        const LLVector3 selfAnchor = isAgentAvatarValid() ? gAgentAvatarp->getRenderPosition() : orig;
        const bool hasSelfAnchor = std::isfinite(selfAnchor.mV[0]) &&
            std::isfinite(selfAnchor.mV[1]) && std::isfinite(selfAnchor.mV[2]);
        // Round 46: detect camera snap-back from distant zoom (>16 m from own avatar -> <=16 m,
        // jump >12 m in one frame) and arm a 24-frame rigged upload burst so neighbors return fast.
        {
            static thread_local float sLastCamToSelfDistSq = 0.0f;
            static thread_local std::array<float, 3> sLastSnapCamOrigin{0.0f, 0.0f, 0.0f};
            static thread_local bool sHasLastSnapCam = false;
            bool snappedBackToSelf = false;
            if (hasSelfAnchor)
            {
                const float dxS = camOriginArr[0] - selfAnchor.mV[0];
                const float dyS = camOriginArr[1] - selfAnchor.mV[1];
                const float dzS = camOriginArr[2] - selfAnchor.mV[2];
                const float curCamToSelfSq = dxS * dxS + dyS * dyS + dzS * dzS;
                if (sHasLastSnapCam && std::isfinite(curCamToSelfSq))
                {
                    const float jx = camOriginArr[0] - sLastSnapCamOrigin[0];
                    const float jy = camOriginArr[1] - sLastSnapCamOrigin[1];
                    const float jz = camOriginArr[2] - sLastSnapCamOrigin[2];
                    const float jumpSq = jx * jx + jy * jy + jz * jz;
                    constexpr float kSnapJumpMinSq = 12.0f * 12.0f;
                    constexpr float kSnapFarSelfSq = 16.0f * 16.0f;
                    snappedBackToSelf =
                        std::isfinite(jumpSq) &&
                        jumpSq > kSnapJumpMinSq &&
                        sLastCamToSelfDistSq > kSnapFarSelfSq &&
                        curCamToSelfSq <= kSnapFarSelfSq;
                }
                sLastCamToSelfDistSq = curCamToSelfSq;
                sLastSnapCamOrigin = camOriginArr;
                sHasLastSnapCam = true;
            }
            advanceRiggedCameraJumpBurst(snappedBackToSelf);
        }

        for (LLCharacter* charp : LLCharacter::sInstances)
        {
            if (sRoFrameAvatarDecisions.size() >= 0xFFFEu)
            {
                break;
            }
            if (avatarProfile) ++avatarProfile->characterVisits;
            LLVOAvatar* avatarp = dynamic_cast<LLVOAvatar*>(charp);
            if (!avatarp || avatarp->isDead())
            {
                continue;
            }
            LLVector3 renderPos = avatarp->getRenderPosition();
            if (!std::isfinite(renderPos.mV[0]) || !std::isfinite(renderPos.mV[1]) || !std::isfinite(renderPos.mV[2]))
            {
                renderPos = avatarp->getPositionAgent();
            }
            if (!std::isfinite(renderPos.mV[0]) || !std::isfinite(renderPos.mV[1]) || !std::isfinite(renderPos.mV[2]))
            {
                continue;
            }
            bool hasRootBonePos = false;
            LLVector3 rootBonePos = renderPos;
            if (avatarp->mRoot != nullptr)
            {
                const LLMatrix4& rm = avatarp->mRoot->getWorldMatrix();
                const float rbx = rm.mMatrix[3][0];
                const float rby = rm.mMatrix[3][1];
                const float rbz = rm.mMatrix[3][2];
                if (std::isfinite(rbx) && std::isfinite(rby) && std::isfinite(rbz) &&
                    (std::fabs(rbx) + std::fabs(rby) + std::fabs(rbz)) > 1e-4f)
                {
                    const LLVector3 candRoot(rbx, rby, rbz);
                    if ((candRoot - renderPos).magVecSquared() <= (24.0f * 24.0f))
                    {
                        rootBonePos = candRoot;
                        hasRootBonePos = true;
                    }
                }
            }

            const float dx = renderPos.mV[0] - camOriginArr[0];
            const float dy = renderPos.mV[1] - camOriginArr[1];
            const float dz = renderPos.mV[2] - camOriginArr[2];
            float distSq = dx * dx + dy * dy + dz * dz;
            if (hasRootBonePos)
            {
                const float rdx = rootBonePos.mV[0] - camOriginArr[0];
                const float rdy = rootBonePos.mV[1] - camOriginArr[1];
                const float rdz = rootBonePos.mV[2] - camOriginArr[2];
                distSq = std::min(distSq, rdx * rdx + rdy * rdy + rdz * rdz);
            }
            const bool isSelf = (avatarp->isSelf() != false);
            const float avRosterFarMultSq =
                (!isSelf && sRoFrameAttachmentOwners.findByAvatar(avatarp) != 0u) ? 2.25f : 1.5f;
            if (!isSelf && distSq > (zFar * zFar * avRosterFarMultSq))
            {
                if (avatarp->isFullyLoaded())
                {
                    sBeyondFarSuppressedAvIds.push_back(avatarp->getID());
                }
                continue;
            }

            U32 throttleFrames = 1u;
            bool culledOffFrustum = false;
            bool isInvisible = false;
            bool isJellyDoll = false;
            bool isCloudUnready = false;
            bool rosterRezzedNoTex = false;
            S32 overallAppVal = -1;
            if (!isSelf)
            {
                const bool isCtrlAv = avatarp->isControlAvatar();
                LLControlAvatar* ctrlAv = isCtrlAv ? dynamic_cast<LLControlAvatar*>(avatarp) : nullptr;
                LLVOAvatar* ctrlOwnerAv = ctrlAv ? ctrlAv->getAttachedAvatar() : nullptr;
                const bool isStandaloneAnimesh = isCtrlAv && (ctrlOwnerAv == nullptr);

                if (!isStandaloneAnimesh)
                {
                    LLVOAvatar* visAv = ctrlOwnerAv ? ctrlOwnerAv : avatarp;
                    if (!visAv->isSelf())
                    {
                        const LLVOAvatar::AvatarOverallAppearance overallApp = visAv->getOverallAppearance();
                        if (visAv == avatarp)
                        {
                            overallAppVal = static_cast<S32>(overallApp);
                        }
                        if (visAv->isRlvSilhouette())
                        {
                            isJellyDoll = true;
                        }
                        else if (overallApp == LLVOAvatar::AOA_INVISIBLE)
                        {
                            isInvisible = true;
                        }
                        else if (overallApp == LLVOAvatar::AOA_JELLYDOLL ||
                                 (visAv->isControlAvatar() && visAv->isVisuallyMuted()))
                        {
                            isJellyDoll = true;
                        }
                        else if (!isCtrlAv)
                        {
                            const bool visRezzed = visAv->isFullyLoaded() &&
                                hasRezzedAppearance(*visAv, false, &Step2aAvatarSample::rosterRezQueries,
                                                    &Step2aAvatarSample::rosterRezTime, nullptr,
                                                    static_cast<S32>(overallApp));
                            if (visRezzed)
                            {
                                rosterRezzedNoTex = true;
                            }
                            else
                            {
                                // RC-CLOUD-1: Suppress all 3D body/attachment emission & impostor baking while still in cloud!
                                isCloudUnready = true;
                            }
                        }
                    }
                }

                // R107/R117 (BUG-02): Keep standalone Animesh full-rate up to 64m (4096 m^2) and
                // self-attached Animesh always at 1u so animations and shadows never stutter in clubs.
                const bool isSelfAttachedAnimesh = isCtrlAv && ctrlOwnerAv != nullptr && ctrlOwnerAv->isSelf();
                throttleFrames = isSelfAttachedAnimesh
                    ? 1u
                    : (isStandaloneAnimesh
                        ? ((distSq > firedodo_d3d12_avatar_skin_cadence::kAnimeshHalfRateDistSq)
                            ? 4u
                            : ((distSq > firedodo_d3d12_avatar_skin_cadence::kAnimeshFullRateDistSq) ? 2u : 1u))
                        : ((distSq > firedodo_d3d12_avatar_skin_cadence::kHalfRateDistSq)
                            ? 4u
                            : ((distSq > firedodo_d3d12_avatar_skin_cadence::kFullRateDistSq) ? 2u : 1u)));
                if (isJellyDoll)
                {
                    throttleFrames = std::max(throttleFrames, 4u);
                }
                else if (isCloudUnready)
                {
                    throttleFrames = 1u;
                }
                const float avFwdDot = dx * camFwdArr[0] + dy * camFwdArr[1] + dz * camFwdArr[2];
                if (!isStandaloneAnimesh && !isSelfAttachedAnimesh && avFwdDot < -3.5f)
                {
                    throttleFrames = std::max(throttleFrames, 8u);
                }
                if (!isInvisible && cam && distSq > 12.25f)
                {
                    float cullRad = 3.5f;
                    if (isCtrlAv)
                    {
                        cullRad = 16.0f;
                        if (ctrlAv && ctrlAv->mRootVolp)
                        {
                            const LLVector3 sc = ctrlAv->mRootVolp->getScale();
                            float estRad = std::max({sc.mV[0], sc.mV[1], sc.mV[2]}) * 1.25f + 2.0f;
                            if (ctrlAv->mRootVolp->mDrawable.notNull())
                            {
                                const LLVector4a* exts = ctrlAv->mRootVolp->mDrawable->getSpatialExtents();
                                const F32* mn = exts[0].getF32ptr();
                                const F32* mx = exts[1].getF32ptr();
                                const float ex = mx[0] - mn[0];
                                const float ey = mx[1] - mn[1];
                                const float ez = mx[2] - mn[2];
                                const float halfDiag = 0.5f * std::sqrt(ex * ex + ey * ey + ez * ez) + 2.0f;
                                if (std::isfinite(halfDiag))
                                {
                                    estRad = std::max(estRad, halfDiag);
                                }
                            }
                            cullRad = std::clamp(estRad, 8.0f, LLControlAvatar::MAX_LEGAL_SIZE);
                        }
                    }
                    const bool inMainFrustum =
                        (cam->sphereInFrustum(renderPos, cullRad) != 0) ||
                        (hasRootBonePos && cam->sphereInFrustum(rootBonePos, cullRad) != 0);
                    if (!inMainFrustum)
                    {
                        bool keepForAvSunShadow = false;
                        if (sunShadowSweepActive && distSq <= 400.0f)
                        {
                            constexpr float shadowReach = 10.0f;
                            const LLVector3 sweptMid = renderPos - LLVector3(
                                sunShadowToLight[0] * (shadowReach * 0.5f),
                                sunShadowToLight[1] * (shadowReach * 0.5f),
                                sunShadowToLight[2] * (shadowReach * 0.5f));
                            keepForAvSunShadow =
                                (cam->sphereInFrustum(sweptMid, cullRad + shadowReach * 0.5f) != 0);
                        }
                        bool keepForPlanarMirror = false;
                        if (planarMirrorActive)
                        {
                            // Keep steady 32m mirror avatar reach during camera turns without pulling distant off-screen crowds.
                            const float avMirMaxDistSq = 1024.0f;
                            if (distSq <= avMirMaxDistSq)
                            {
                                extern bool firedodoGetFramePlanarMirrorPlaneWorld(float outPlane[4]) noexcept;
                                float mirPlane[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                                if (!firedodoGetFramePlanarMirrorPlaneWorld(mirPlane))
                                {
                                    keepForPlanarMirror = true;
                                }
                                else
                                {
                                    const float avPlaneSigned =
                                        mirPlane[0] * renderPos.mV[0] +
                                        mirPlane[1] * renderPos.mV[1] +
                                        mirPlane[2] * renderPos.mV[2] +
                                        mirPlane[3];
                                    if (avPlaneSigned >= -(cullRad + 0.85f))
                                    {
                                        const float avCamRel[3] = {
                                            renderPos.mV[0] - camOriginArr[0],
                                            renderPos.mV[1] - camOriginArr[1],
                                            renderPos.mV[2] - camOriginArr[2]};
                                        keepForPlanarMirror =
                                            firedodoTestSphereInFramePlanarMirrorPortal(avCamRel, cullRad);
                                    }
                                }
                            }
                        }
                        // Keep nearby avatars (<=16m) behind camera in DXR TLAS only when a mirror probe is active.
                        const bool keepForDxrOmniAvatar =
                            planarMirrorActive &&
                            (distSq <= 256.0f) &&
                            !::firedodoIsNativeRtxBudgetSuppressed() &&
                            !::firedodoHasDirectNativeDxrInitFailed() &&
                            gSavedSettings.controlExists("RenderDirectXRaytracing") &&
                            gSavedSettings.getBOOL("RenderDirectXRaytracing") &&
                            FiredodoRenderBridge::getInstance().isDXRSupported();
                        if (!keepForAvSunShadow && !keepForPlanarMirror && !keepForDxrOmniAvatar)
                        {
                            culledOffFrustum = true;
                        }
                    }
                }
            }

            FrameAvatarDecisionEntry dec{};
            dec.avatarp = avatarp;
            dec.avLocalId = static_cast<U32>(avatarp->getLocalID());
            const LLUUID avUuid = avatarp->getID();
            std::memcpy(&dec.uuidLo, avUuid.mData, 8u);
            std::memcpy(&dec.uuidHi, avUuid.mData + 8u, 8u);
            const LLVector3 baseAnchor = hasRootBonePos ? rootBonePos : renderPos;
            dec.renderCenterWorld = {baseAnchor.mV[0], baseAnchor.mV[1], baseAnchor.mV[2]};
            dec.prevCenterWorld = dec.renderCenterWorld;
            const LLQuaternion avRot = (avatarp->mRoot != nullptr)
                ? avatarp->mRoot->getWorldRotation()
                : avatarp->getRenderRotation();
            const LLVector3 avFwdVec = LLVector3(1.0f, 0.0f, 0.0f) * avRot;
            if (std::isfinite(avFwdVec.mV[0]) && std::isfinite(avFwdVec.mV[1]) &&
                (avFwdVec.mV[0] * avFwdVec.mV[0] + avFwdVec.mV[1] * avFwdVec.mV[1]) > 1e-6f)
            {
                dec.currYawRad = std::atan2(avFwdVec.mV[1], avFwdVec.mV[0]);
            }
            dec.distSq = distSq;
            dec.distMeters = std::sqrt(std::max(0.0f, distSq));
            // Bug 4 fix: When the camera is detached/zoomed away from selfAnchor, rank avatars
            // strictly by camera distSq so zooming onto ANY distant avatar immediately gives it
            // top 3D priority instead of losing to avatars standing near selfAnchor.
            const float selfDistSq = hasSelfAnchor ? (renderPos - selfAnchor).magVecSquared() : distSq;
            const float camToSelfDx = hasSelfAnchor ? (selfAnchor.mV[0] - camOriginArr[0]) : 0.0f;
            const float camToSelfDy = hasSelfAnchor ? (selfAnchor.mV[1] - camOriginArr[1]) : 0.0f;
            const float camToSelfDz = hasSelfAnchor ? (selfAnchor.mV[2] - camOriginArr[2]) : 0.0f;
            const float camToSelfDistSq =
                camToSelfDx * camToSelfDx + camToSelfDy * camToSelfDy + camToSelfDz * camToSelfDz;
            const float selfFwdDot =
                camToSelfDx * camFwdArr[0] + camToSelfDy * camFwdArr[1] + camToSelfDz * camFwdArr[2];
            const bool selfBehindCam = hasSelfAnchor && (selfFwdDot < -1.0f);
            dec.selfDistSq = selfDistSq;
            dec.hasSelfAnchor = hasSelfAnchor;
            dec.rankDistSq = firedodo_d3d12_avatar_impostor::computeAvatarCrowdRankDistSq(
                distSq,
                selfDistSq,
                hasSelfAnchor,
                camToSelfDistSq,
                gAgentCamera.getFocusOnAvatar(),
                selfBehindCam);
            // Protect camera-framed close-up inspection targets (<= 8 m, centered in view)
            // ahead of peripheral/behind-camera crowd avatars so zooming onto an avatar's
            // outfit/boots grants a Full-3D seat instead of demoting it to a simplified proxy.
            if (!isSelf && !culledOffFrustum && distSq <= 64.0f && dec.distMeters > 0.05f)
            {
                const float invDist = 1.0f / dec.distMeters;
                const float avCamDot =
                    ((renderPos.mV[0] - camOriginArr[0]) * camFwdArr[0] +
                     (renderPos.mV[1] - camOriginArr[1]) * camFwdArr[1] +
                     (renderPos.mV[2] - camOriginArr[2]) * camFwdArr[2]) * invDist;
                if (std::isfinite(avCamDot) && avCamDot >= 0.90f)
                {
                    dec.rankDistSq = std::min(dec.rankDistSq, distSq * 0.35f);
                }
            }
            dec.throttleFrames = throttleFrames;
            dec.isSelf = isSelf;
            dec.isInvisible = isInvisible;
            dec.bodyIsBaked = firedodo_d3d12_skin_class::isBodyBaked(avatarp->getAttachmentBakeMask());
            dec.hasEyeCorneaOverlay = (dec.avLocalId != 0u) &&
                (std::find(sPrevFrameEyeCorneaAvatars.begin(), sPrevFrameEyeCorneaAvatars.end(), dec.avLocalId) !=
                 sPrevFrameEyeCorneaAvatars.end());
            dec.observedEyeCorneaOverlayThisFrame = false;
            dec.isJellyDoll = isJellyDoll;
            dec.isCloudUnready = isCloudUnready;
            dec.culledOffFrustum = culledOffFrustum;
            dec.overallAppearance = overallAppVal;
            dec.rosterRezzedAppearanceNoTex = rosterRezzedNoTex;
            {
                std::uint64_t avDirtyEp = 0u;
                if (dec.avLocalId != 0u)
                {
                    if (const auto itEp = sAvatarAttachmentDirtyEpoch.find(dec.avLocalId);
                        itEp != sAvatarAttachmentDirtyEpoch.end())
                    {
                        avDirtyEp = itEp->second;
                    }
                }
                dec.attachmentDirtyEpoch = avDirtyEp;
            }
            if (isCloudUnready)
            {
                dec.suppress3DInMainView = true;
                dec.emitImpostorBillboard = false;
                dec.ditherCoverage3D = 0u;
                dec.ditherCoverageImpostor = 0u;
            }
            if (isJellyDoll)
            {
                dec.jellyColor = computeAvatarJellyDollColor(avatarp);
            }

            sRoFrameAvatarDecisions.push_back(dec);
        }

        if (sOwnerTableSnapshotValid &&
            sPrevOwnerSlotOrder.size() > 1u &&
            sRoFrameAvatarDecisions.size() > 1u)
        {
            const std::size_t prevCount = sPrevOwnerSlotOrder.size();
            const std::size_t curCount = sRoFrameAvatarDecisions.size();
            static thread_local std::unordered_map<const LLVOAvatar*, std::size_t> sPrevSlotLookup;
            static thread_local std::vector<FrameAvatarDecisionEntry> sStabilizedDecisions;
            static thread_local std::vector<std::uint8_t> sFilledCurSlots;
            static thread_local std::vector<std::size_t> sOverflowCurIndices;
            sPrevSlotLookup.clear();
            sPrevSlotLookup.reserve(prevCount);
            bool uniquePrevPtrs = true;
            for (std::size_t si = 1u; si < prevCount; ++si)
            {
                const LLVOAvatar* prevAv = sPrevOwnerSlotOrder[si].avatarp;
                if (!prevAv || !sPrevSlotLookup.emplace(prevAv, si).second)
                {
                    uniquePrevPtrs = false;
                    break;
                }
            }
            if (uniquePrevPtrs)
            {
                sStabilizedDecisions.resize(curCount);
                sStabilizedDecisions[0] = sRoFrameAvatarDecisions[0];
                sFilledCurSlots.assign(curCount, 0u);
                sOverflowCurIndices.clear();
                std::size_t inPlaceMatched = 0u;
                for (std::size_t curDi = 1u; curDi < curCount; ++curDi)
                {
                    const auto& dec = sRoFrameAvatarDecisions[curDi];
                    const auto itPrev = sPrevSlotLookup.find(dec.avatarp);
                    if (itPrev != sPrevSlotLookup.end())
                    {
                        const std::size_t slot = itPrev->second;
                        const auto& prevId = sPrevOwnerSlotOrder[slot];
                        if (slot > 0u && slot < prevCount &&
                            dec.avLocalId == prevId.avLocalId &&
                            dec.uuidLo == prevId.uuidLo &&
                            dec.uuidHi == prevId.uuidHi)
                        {
                            if (slot < curCount && sFilledCurSlots[slot] == 0u)
                            {
                                sStabilizedDecisions[slot] = dec;
                                sFilledCurSlots[slot] = 1u;
                                ++inPlaceMatched;
                                continue;
                            }
                        }
                    }
                    sOverflowCurIndices.push_back(curDi);
                }
                const std::size_t prevTailRemoved = (prevCount > curCount) ? (prevCount - curCount) : 0u;
                const std::size_t changedSlotsTotal = sOverflowCurIndices.size() + prevTailRemoved;
                if (inPlaceMatched > 0u && changedSlotsTotal <= 20u)
                {
                    std::size_t ovIdx = 0u;
                    for (std::size_t slot = 1u; slot < curCount && ovIdx < sOverflowCurIndices.size(); ++slot)
                    {
                        if (sFilledCurSlots[slot] == 0u)
                        {
                            sStabilizedDecisions[slot] = sRoFrameAvatarDecisions[sOverflowCurIndices[ovIdx++]];
                            sFilledCurSlots[slot] = 1u;
                        }
                    }
                    if (ovIdx == sOverflowCurIndices.size())
                    {
                        std::swap(sRoFrameAvatarDecisions, sStabilizedDecisions);
                    }
                }
            }
        }

        const auto tAvatarRank = rosterPhaseNow();
        // Deterministic crowd ranking among visible non-self, non-invisible, non-JellyDoll, fully loaded avatars.
        static thread_local std::vector<std::uint16_t> sCrowdRankIndices;
        sCrowdRankIndices.clear();
        sCrowdRankIndices.reserve(sRoFrameAvatarDecisions.size());
        U32 protected3DCount = 0u;
        for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
        {
            auto& dec = sRoFrameAvatarDecisions[di];
            if (!dec.isSelf && !dec.isInvisible && !dec.isJellyDoll && !dec.isCloudUnready && !dec.culledOffFrustum)
            {
                const float nearDistSq = dec.hasSelfAnchor ? std::min(dec.distSq, dec.selfDistSq) : dec.distSq;
                if (limitNonImpostors && nearDistSq <= kNear3DExitMeters * kNear3DExitMeters &&
                    !dec.avatarp->isControlAvatar() && !forcedImpostorReason(dec))
                {
                    bool protect = nearDistSq <= kUrgentCrowdDistanceSq;
                    if (!protect)
                    {
                        const auto it = sAvatarPolicySideCache.find({dec.uuidLo, dec.uuidHi});
                        protect = it != sAvatarPolicySideCache.end() && it->second.lastProtected3DFrame != 0u &&
                            frameNum - it->second.lastProtected3DFrame <= 1u;
                    }
                    if (protect)
                    {
                        dec.selfProximityFloorExempt = true;
                        // Preserve camera-centered focus priority (distSq * 0.35f) over behind-back neighbors.
                        dec.rankDistSq = std::min(dec.rankDistSq, nearDistSq);
                        ++protected3DCount;
                    }
                }
                sCrowdRankIndices.push_back(static_cast<std::uint16_t>(di));
            }
        }
        // Round 64 + Round 70 (Gap Rang 1): Cost-weighted avatar crowd ranking under GPU/CPU pressure
        // (both Generated-LOD auto-regulator pressure and interactive classic-mode crowd pressure).
        // Nearby/protected avatars (< minDistMeters) always preserve pure distance order; headless W21 is inert.
        const bool applyCostWeightedRank =
            ((hybridDistantImpostorsActive && hybridDecision.autoRegUnderPressure) ||
             classicPressureDecision.underPressure ||
             splitRegGpuUnderPressure) &&
            hybridCfg.costWeightedRankEnabled;
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.costWeightedRankEnabled.store(
            hybridCfg.costWeightedRankEnabled ? 1u : 0u, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.costWeightedRankActive.store(
            applyCostWeightedRank ? 1u : 0u, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.autoRegUnderPressure.store(
            effectiveCrowdUnderPressure ? 1u : 0u, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.classicPressureActive.store(
            classicPressureDecision.underPressure ? 1u : 0u, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.active3DCrowdCount.store(
            static_cast<std::uint32_t>(sCrowdRankIndices.size()), std::memory_order_relaxed);

        if (applyCostWeightedRank && sCrowdRankIndices.size() > 1u)
        {
            static thread_local std::vector<float> sCrowdRankEffectiveDistSq;
            sCrowdRankEffectiveDistSq.resize(sRoFrameAvatarDecisions.size());
            std::uint64_t penalizedAvatars = 0u;
            for (std::uint16_t di : sCrowdRankIndices)
            {
                const auto& dec = sRoFrameAvatarDecisions[di];
                U32 cachedVerts = 0u;
                U32 cachedFaces = 0u;
                const auto recIt = sCrowdImpostorTracker.mRecordIndexById.find(
                    CrowdAvatarImpostorTracker::UuidKey{dec.uuidLo, dec.uuidHi});
                if (recIt != sCrowdImpostorTracker.mRecordIndexById.end() &&
                    recIt->second < sCrowdImpostorTracker.records.size())
                {
                    const auto& rec = sCrowdImpostorTracker.records[recIt->second];
                    cachedVerts = rec.cachedRiggedVertCount;
                    cachedFaces = rec.lastObservedReadyFaceCount;
                }
                float penaltyM = 0.0f;
                sCrowdRankEffectiveDistSq[di] =
                    firedodo_d3d12_hybrid_impostor::computePressureWeightedRankDistSq(
                        dec.rankDistSq,
                        hybridDecision.minDistMeters,
                        dec.selfProximityFloorExempt,
                        true,
                        true,
                        cachedVerts,
                        cachedFaces,
                        &penaltyM);
                if (penaltyM > 0.0f)
                {
                    ++penalizedAvatars;
                }
            }
            std::sort(
                sCrowdRankIndices.begin(),
                sCrowdRankIndices.end(),
                [](std::uint16_t ia, std::uint16_t ib) noexcept {
                    const auto& a = sRoFrameAvatarDecisions[ia];
                    const auto& b = sRoFrameAvatarDecisions[ib];
                    if (a.selfProximityFloorExempt != b.selfProximityFloorExempt) return a.selfProximityFloorExempt;
                    const float ka = sCrowdRankEffectiveDistSq[ia];
                    const float kb = sCrowdRankEffectiveDistSq[ib];
                    if (ka != kb) return ka < kb;
                    if (a.rankDistSq != b.rankDistSq) return a.rankDistSq < b.rankDistSq;
                    if (a.uuidLo != b.uuidLo) return a.uuidLo < b.uuidLo;
                    return a.uuidHi < b.uuidHi;
                });
            if (penalizedAvatars > 0u)
            {
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.costWeightedPenalizedAvatars.fetch_add(
                    penalizedAvatars, std::memory_order_relaxed);
                // Count non-exempt avatars demoted behind a strictly farther avatar by cost weighting.
                float maxNonExemptDistSqSeen = -1.0f;
                std::uint64_t reorderedAvatars = 0u;
                for (std::uint16_t di : sCrowdRankIndices)
                {
                    const auto& dec = sRoFrameAvatarDecisions[di];
                    if (dec.selfProximityFloorExempt) continue;
                    if (maxNonExemptDistSqSeen >= 0.0f && dec.rankDistSq < maxNonExemptDistSqSeen)
                    {
                        ++reorderedAvatars;
                    }
                    else if (dec.rankDistSq > maxNonExemptDistSqSeen)
                    {
                        maxNonExemptDistSqSeen = dec.rankDistSq;
                    }
                }
                if (reorderedAvatars > 0u)
                {
                    firedodo_d3d12_hybrid_impostor::sHybridTelemetry.costWeightedReorders.fetch_add(
                        reorderedAvatars, std::memory_order_relaxed);
                }
            }
        }
        else
        {
            std::sort(
                sCrowdRankIndices.begin(),
                sCrowdRankIndices.end(),
                [](std::uint16_t ia, std::uint16_t ib) noexcept {
                    const auto& a = sRoFrameAvatarDecisions[ia];
                    const auto& b = sRoFrameAvatarDecisions[ib];
                    if (a.selfProximityFloorExempt != b.selfProximityFloorExempt) return a.selfProximityFloorExempt;
                    if (a.rankDistSq != b.rankDistSq) return a.rankDistSq < b.rankDistSq;
                    if (a.uuidLo != b.uuidLo) return a.uuidLo < b.uuidLo;
                    return a.uuidHi < b.uuidHi;
                });
        }
        sActive3DCrowdCountThisFrame = static_cast<U32>(sCrowdRankIndices.size());
        sPrevActive3DCrowdCount = sActive3DCrowdCountThisFrame;
        for (U32 rk = 0u; rk < sActive3DCrowdCountThisFrame; ++rk)
        {
            auto& rDec = sRoFrameAvatarDecisions[sCrowdRankIndices[rk]];
            rDec.crowdRank = rk;
            if (sActive3DCrowdCountThisFrame >= firedodo_d3d12_avatar_skin_cadence::kCrowdRankThrottleMinActive &&
                rk >= firedodo_d3d12_avatar_skin_cadence::kCrowdRankThrottleMinRank)
            {
                LLControlAvatar* rCtrlAv =
                    (rDec.avatarp != nullptr && rDec.avatarp->isControlAvatar())
                    ? dynamic_cast<LLControlAvatar*>(rDec.avatarp)
                    : nullptr;
                const bool isNearStandaloneAnimeshRank =
                    rCtrlAv != nullptr &&
                    !rDec.culledOffFrustum &&
                    rDec.distSq <= firedodo_d3d12_avatar_skin_cadence::kAnimeshFullRateDistSq &&
                    (rCtrlAv->getAttachedAvatar() == nullptr);
                const bool isAttachedAnimeshRank =
                    rCtrlAv != nullptr &&
                    (rCtrlAv->getAttachedAvatar() != nullptr);
                if (!isNearStandaloneAnimeshRank && !isAttachedAnimeshRank)
                {
                    const U32 rankFloor = (rDec.distSq > firedodo_d3d12_avatar_skin_cadence::kHalfRateDistSq)
                        ? 8u
                        : ((rk >= firedodo_d3d12_avatar_skin_cadence::kCrowdRankHalfRateMaxRank ||
                            rDec.distSq > firedodo_d3d12_avatar_skin_cadence::kFullRateDistSq)
                               ? 4u
                               : 2u);
                    rDec.throttleFrames = std::max<U32>(rDec.throttleFrames, rankFloor);
                }
            }
        }

        const auto tAvatarBudget = rosterPhaseNow();
        static thread_local std::vector<std::size_t> sFrameAvatarRecIndices;
        static thread_local std::vector<std::uint64_t> sFrameAvatarAttBudgetSigs;
        sFrameAvatarRecIndices.assign(sRoFrameAvatarDecisions.size(), std::numeric_limits<std::size_t>::max());
        sFrameAvatarAttBudgetSigs.assign(sRoFrameAvatarDecisions.size(), 0u);
        {
            auto& recs = sCrowdImpostorTracker.records;
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                const auto& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || dec.isInvisible || dec.isCloudUnready ||
                    (dec.avatarp && dec.avatarp->isControlAvatar()))
                {
                    continue;
                }
                CrowdAvatarImpostorRecord& r = sCrowdImpostorTracker.findOrCreate(dec.uuidLo, dec.uuidHi);
                sFrameAvatarRecIndices[di] = static_cast<std::size_t>(&r - recs.data());
            }
        }
        auto getFrameAvatarRec = [&](std::size_t decIdx) noexcept -> CrowdAvatarImpostorRecord& {
            const std::size_t rIdx = sFrameAvatarRecIndices[decIdx];
            if (rIdx < sCrowdImpostorTracker.records.size())
            {
                return sCrowdImpostorTracker.records[rIdx];
            }
            const auto& d = sRoFrameAvatarDecisions[decIdx];
            return sCrowdImpostorTracker.findOrCreate(d.uuidLo, d.uuidHi);
        };
        auto computeAvatarAttachmentBudgetSigWithEpoch = [](
            const LLVOAvatar* avatarp,
            std::uint64_t dirtyEpoch,
            bool hasDirtyEpoch) noexcept -> std::uint64_t {
            if (!avatarp || avatarp->isDead()) return 1u;
            std::uint64_t h = 14695981039346656037ULL;
            auto mixSig = [&](std::uint64_t v) noexcept {
                h = (h ^ v) * 1099511628211ULL;
            };
            if (hasDirtyEpoch)
            {
                mixSig(dirtyEpoch);
            }
            std::uint64_t activePts = 0u;
            std::uint64_t activeRoots = 0u;
            for (const auto& attPair : avatarp->mAttachmentPoints)
            {
                const LLViewerJointAttachment* attPt = attPair.second;
                if (!attPt || attPt->getIsHUDAttachment() || attPt->mAttachedObjects.empty()) continue;
                ++activePts;
                for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                {
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                    ++activeRoots;
                    mixSig(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(attRoot.get())));
                    mixSig(static_cast<std::uint64_t>(attRoot->getChildren().size()));
                    if (const LLDrawable* d = attRoot->mDrawable.get())
                    {
                        if (!d->isDead())
                        {
                            mixSig(static_cast<std::uint64_t>(d->getOwnerFaceBindingStamp()));
                            mixSig(static_cast<std::uint64_t>(static_cast<U32>(d->getNumFaces())));
                        }
                    }
                    if (attRoot->getPCode() == LL_PCODE_VOLUME)
                    {
                        if (const LLVOVolume* vov = fastAsVolume(const_cast<LLViewerObject*>(attRoot.get())))
                        {
                            mixSig(static_cast<std::uint64_t>(static_cast<U32>(vov->getLOD() + 16)));
                        }
                    }
                    // Round 10: Also hash child linkset prims (bounded) so linked mesh body/outfit
                    // child prims finishing LOD/VBO builds trigger appearance/impostor rebake detection.
                    const auto& attChildren = attRoot->getChildren();
                    const std::size_t maxChildSig = 16u;
                    std::size_t childSigSeen = 0u;
                    for (const LLPointer<LLViewerObject>& chPtr : attChildren)
                    {
                        if (childSigSeen++ >= maxChildSig) break;
                        const LLViewerObject* ch = chPtr.get();
                        if (!ch || ch->isDead() || ch->isHUDAttachment()) continue;
                        if (const LLDrawable* cd = ch->mDrawable.get(); cd && !cd->isDead())
                        {
                            mixSig(static_cast<std::uint64_t>(cd->getOwnerFaceBindingStamp()));
                            mixSig(static_cast<std::uint64_t>(static_cast<U32>(cd->getNumFaces())));
                        }
                        if (ch->getPCode() == LL_PCODE_VOLUME)
                        {
                            if (const LLVOVolume* cvov = fastAsVolume(const_cast<LLViewerObject*>(ch)))
                            {
                                mixSig(static_cast<std::uint64_t>(static_cast<U32>(cvov->getLOD() + 16)));
                            }
                        }
                    }
                }
            }
            mixSig((activePts << 32u) | activeRoots);
            return (h != 0u) ? h : 1u;
        };
        auto computeAvatarAttachmentBudgetSig = [&](const LLVOAvatar* avatarp, U32 avLocalId) noexcept -> std::uint64_t {
            std::uint64_t dirtyEp = 0u;
            bool hasDirtyEp = false;
            if (avLocalId != 0u)
            {
                const auto itEp = sAvatarAttachmentDirtyEpoch.find(avLocalId);
                if (itEp != sAvatarAttachmentDirtyEpoch.end())
                {
                    dirtyEp = itEp->second;
                    hasDirtyEp = true;
                }
            }
            return computeAvatarAttachmentBudgetSigWithEpoch(avatarp, dirtyEp, hasDirtyEp);
        };
        auto computeAvatarBakedTexSig = [](LLVOAvatar* avatarp) noexcept -> std::uint64_t {
            if (!avatarp || avatarp->isDead()) return 1u;
            std::uint64_t h = 14695981039346656037ULL;
            auto mixSig = [&](std::uint64_t v) noexcept {
                h = (h ^ v) * 1099511628211ULL;
            };
            mixSig(static_cast<std::uint64_t>(avatarp->getNumTEs()));
            for (U32 bi = 0u; bi < static_cast<U32>(LLAvatarAppearanceDefines::BAKED_NUM_INDICES); ++bi)
            {
                if (LLViewerTexture* bt = avatarp->getBakedTexture(static_cast<U8>(bi)))
                {
                    std::uint64_t bidLo = 0u;
                    std::memcpy(&bidLo, bt->getID().mData, 8u);
                    mixSig(bidLo);
                    mixSig((static_cast<std::uint64_t>(std::max<S32>(0, bt->getWidth())) << 16u) |
                           static_cast<std::uint64_t>(std::max<S32>(0, bt->getHeight())));
                }
                else
                {
                    mixSig(0u);
                }
            }
            return (h != 0u) ? h : 1u;
        };
        auto estimateAvatarRiggedMeshVerts = [&sAttachmentBranches, avatarProfile](const LLVOAvatar* avatarp) noexcept -> U32 {
            if (!avatarp || avatarp->isDead()) return 0u;
            std::uint64_t totalRigVerts = 0u;
            auto sumRigObj = [&](const LLViewerObject* attObj) noexcept {
                if (!attObj || attObj->isDead() || attObj->isHUDAttachment() || attObj->getPCode() != LL_PCODE_VOLUME)
                {
                    return;
                }
                if (avatarProfile) ++avatarProfile->riggedEstimateObjects;
                const LLVOVolume* vov = fastAsVolume(const_cast<LLViewerObject*>(attObj));
                if (!vov) return;
                if (vov->isMesh() && (vov->getVolume() == nullptr || !vov->getVolume()->isMeshAssetLoaded())) return;
                const bool objIsRig = vov->isRiggedMesh();
                const LLDrawable* d = attObj->mDrawable.get();
                if (!d || d->isDead() || d->getNumFaces() <= 0) return;
                if (avatarProfile) avatarProfile->riggedEstimateFaces += static_cast<U32>(d->getFaces().size());
                for (LLFace* f : d->getFaces())
                {
                    if (f != nullptr && f->hasGeometry() && f->getVertexBuffer() != nullptr && f->getGeomCount() >= 3u)
                    {
                        if (objIsRig || f->mSkinInfo.notNull() || f->isState(LLFace::RIGGED))
                        {
                            totalRigVerts += static_cast<std::uint64_t>(f->getGeomCount());
                        }
                    }
                }
            };
            static thread_local std::vector<const LLViewerObject*> sRigEstStack;
            for (const auto& attPair : avatarp->mAttachmentPoints)
            {
                if (!attPair.second || attPair.second->getIsHUDAttachment()) continue;
                for (const LLPointer<LLViewerObject>& attRoot : attPair.second->mAttachedObjects)
                {
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                    if constexpr (kCacheAttachmentOwnerHierarchy)
                    {
                        if (attRoot->getChildren().empty())
                        {
                            sumRigObj(attRoot.get());
                            continue;
                        }
                        auto foundBr = sAttachmentBranches.find(attRoot.get());
                        if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                        {
                            const auto& brNodes = foundBr->second.nodes;
                            for (std::size_t ni = 0u; ni < brNodes.size();)
                            {
                                const LLViewerObject* brObj = brNodes[ni].object;
                                if (!brObj || brObj->isDead() || brObj->isHUDAttachment())
                                {
                                    ni = brNodes[ni].end;
                                    continue;
                                }
                                sumRigObj(brObj);
                                ++ni;
                            }
                            continue;
                        }
                    }
                    sRigEstStack.clear();
                    sRigEstStack.push_back(attRoot.get());
                    while (!sRigEstStack.empty())
                    {
                        const LLViewerObject* curAtt = sRigEstStack.back();
                        sRigEstStack.pop_back();
                        sumRigObj(curAtt);
                        for (const LLPointer<LLViewerObject>& childObj : curAtt->getChildren())
                        {
                            if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                            {
                                sRigEstStack.push_back(childObj.get());
                            }
                        }
                    }
                }
            }
            return static_cast<U32>(std::min<std::uint64_t>(totalRigVerts, 0xFFFFFFFFULL));
        };

        // Charge nearby owners to the normal seat and vertex budgets first. They
        // keep their representation when either soft limit is already exhausted,
        // while keeping the 4.5-8 m ring bounded below the 6M skinned output
        // arena so packed clubs never starve mesh attachments into bare bodies.
        static const U32 sEnvCrowd3DVertCap = []() noexcept -> U32 {
            const char* raw = std::getenv("FIREDODO_D3D12_CROWD_3D_VERT_CAP");
            if (!raw || !*raw) return 0u;
            const unsigned long parsed = std::strtoul(raw, nullptr, 10);
            return (parsed >= 64000ul && parsed <= 16000000ul) ? static_cast<U32>(parsed) : 0u;
        }();
        const auto crowdVertCaps = firedodo_d3d12_hybrid_impostor::computeCrowdVertexAndNearCaps(
            hybridDistantImpostorsActive, sEnvCrowd3DVertCap, maxNonImpostors, animatedProxyBudgetMode);
        const U32 rawCrowd3DVertCap = (sEnvCrowd3DVertCap != 0u)
            ? sEnvCrowd3DVertCap
            : (hybridDistantImpostorsActive
                   ? firedodo_d3d12_hybrid_impostor::kHybridCrowd3DVertCap
                   : crowdVertCaps.crowd3DVertCap);
        const U32 crowd3DVertCap =
            (proxyVramSoftPressure && sEnvCrowd3DVertCap == 0u)
                ? std::min<U32>(rawCrowd3DVertCap, 5000000u)
                : rawCrowd3DVertCap;
        const U32 kMinGuaranteed3DCrowdAvatars = (sEnvCrowd3DVertCap != 0u)
            ? std::min<U32>(maxNonImpostors, 3u)
            : std::min<U32>(maxNonImpostors, 4u);
        constexpr float kCoreSelfProximityFloorDistSq =
            firedodo_d3d12_avatar_impostor::kSelfProximityFloorDistMeters *
            firedodo_d3d12_avatar_impostor::kSelfProximityFloorDistMeters;
        const U64 effectiveProtectedOuterNearVertBudget = crowdVertCaps.protectedOuterNearVertBudget;
        const U64 effectiveProtectedOuterNearRetainVertBudget = crowdVertCaps.protectedOuterNearRetainVertBudget;
        const U64 kHardProtected3DVertCeiling = crowdVertCaps.hardProtected3DVertCeiling;
        const U32 kProtectedCoreNearSeatCap = crowdVertCaps.protectedCoreNearSeatCap;
        const U32 kProtectedOuterNearSeatCap = crowdVertCaps.protectedOuterNearSeatCap;
        const U32 kProtectedOuterNearRetainSeatCap = crowdVertCaps.protectedOuterNearRetainSeatCap;
        U32 effectiveMaxNonImpostors = maxNonImpostors;
        struct Crowd3DBudgetDiagSnapshot
        {
            bool vertLoopRan = false;
            bool vertBudgetReduced = false;
            U32 postVertCap = 0u;
            U32 admittedByVertBudget = 0u;
            U32 rawProtectedCount = 0u;
            U64 running3DRiggedVerts = 0u;
            U64 runningProtectedChargeVerts = 0u;
            bool protectedEntryExhausted = false;
            bool protectedRetainExhausted = false;
        };
        Crowd3DBudgetDiagSnapshot crowdBudgetDiag{};
        crowdBudgetDiag.postVertCap = maxNonImpostors;
        crowdBudgetDiag.rawProtectedCount = protected3DCount;
        if (limitNonImpostors && sActive3DCrowdCountThisFrame > kMinGuaranteed3DCrowdAvatars)
        {
            const U32 rawProtectedCount = protected3DCount;
            const U32 rankLimit = std::min<U32>(
                std::max<U32>(maxNonImpostors, rawProtectedCount),
                sActive3DCrowdCountThisFrame);
            U64 running3DRiggedVerts = 0u;
            U64 runningProtectedChargeVerts = 0u;
            U32 admittedByVertBudget = 0u;
            U32 keptProtected3DCount = 0u;
            bool protectedEntryExhausted = false;
            bool protectedRetainExhausted = false;
            // Round 53 (ARCH C6 / Gap G4): parallel precomputation of due budget attachment signatures
            // and cache-missing rigged vertex counts across worker threads (100% read-only).
            {
                struct C6BudgetSigJob
                {
                    std::uint16_t decIdx = 0u;
                    const LLVOAvatar* avatarp = nullptr;
                    std::uint64_t dirtyEpoch = 0u;
                    bool hasDirtyEpoch = false;
                };
                static thread_local std::vector<C6BudgetSigJob> sC6BudgetSigJobs;
                sC6BudgetSigJobs.clear();
                for (U32 rk = 0u; rk < rankLimit; ++rk)
                {
                    const std::uint16_t decIdx = sCrowdRankIndices[rk];
                    const auto& rDec = sRoFrameAvatarDecisions[decIdx];
                    if (!rDec.avatarp || sFrameAvatarAttBudgetSigs[decIdx] != 0u)
                    {
                        continue;
                    }
                    const CrowdAvatarImpostorRecord& rRec = getFrameAvatarRec(decIdx);
                    std::uint64_t curAttDirtyEp = 0u;
                    bool hasDirtyEp = false;
                    if (rDec.avLocalId != 0u)
                    {
                        if (const auto itEp = sAvatarAttachmentDirtyEpoch.find(rDec.avLocalId);
                            itEp != sAvatarAttachmentDirtyEpoch.end())
                        {
                            curAttDirtyEp = itEp->second;
                            hasDirtyEp = true;
                        }
                    }
                    // Round 148: Avatars with a ready Animated Proxy track outfits directly via
                    // attachmentDirtyEpoch/outfitSig; do not re-hash 56 attachment points every 8f
                    // due to stale 2D-baker rRec.lastObservedIncompleteMesh.
                    const bool hasReadyProxyBudgetPre =
                        firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled() &&
                        rDec.avLocalId != 0u &&
                        [&]() noexcept -> bool {
                            const auto* pe = firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                                .lookupOrCreateEntryMainThread(rDec.avLocalId, 0u, false);
                            return pe != nullptr && pe->readyProxy != nullptr && pe->readyProxy->materialCount > 0u;
                        }();
                    const U32 attSigMask = hasReadyProxyBudgetPre
                        ? 63u
                        : (rRec.lastObservedIncompleteMesh ? 7u : 31u);
                    if (((frameNum + static_cast<U32>(decIdx) * 3u) & attSigMask) != 0u)
                    {
                        if (const auto itSide = sAvatarPolicySideCache.find(
                                firedodo_step2a_cache::AvatarUuidKey{rDec.uuidLo, rDec.uuidHi});
                            itSide != sAvatarPolicySideCache.end() &&
                            itSide->second.lastAttachmentBudgetSig != 0u &&
                            itSide->second.lastObservedAttDirtyEpoch == curAttDirtyEp)
                        {
                            sFrameAvatarAttBudgetSigs[decIdx] = itSide->second.lastAttachmentBudgetSig;
                            continue;
                        }
                    }
                    sC6BudgetSigJobs.push_back(C6BudgetSigJob{decIdx, rDec.avatarp, curAttDirtyEp, hasDirtyEp});
                }
                if (firedodo_d3d12_cpu_c6::shouldParallelizeCrowdPhase(
                        firedodo_d3d12_cpu_c6::c6ParallelCrowdEnabled(),
                        sC6BudgetSigJobs.size(),
                        firedodo_d3d12_cpu_c6::kMinParallelBudgetSigJobs))
                {
                    firedodo_d3d12_cpu_c6::sCpuC6Telemetry.sigPrecompParDispatches.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_cpu_c6::sCpuC6Telemetry.sigPrecompParAvatars.fetch_add(
                        static_cast<std::uint64_t>(sC6BudgetSigJobs.size()), std::memory_order_relaxed);
                    const auto* jobsPtr = sC6BudgetSigJobs.data();
                    auto* sigsPtr = sFrameAvatarAttBudgetSigs.data();
                    firedodo_d3d12_cutover::FiredodoD3D12MultiCorePool::instance().parallelFor(
                        sC6BudgetSigJobs.size(),
                        [jobsPtr, sigsPtr, &computeAvatarAttachmentBudgetSigWithEpoch](std::size_t ji) noexcept {
                            const auto& job = jobsPtr[ji];
                            sigsPtr[job.decIdx] = computeAvatarAttachmentBudgetSigWithEpoch(
                                job.avatarp, job.dirtyEpoch, job.hasDirtyEpoch);
                        });
                }
                if (avatarProfile == nullptr && firedodo_d3d12_cpu_c6::c6ParallelCrowdEnabled())
                {
                    struct C6RigEstJob
                    {
                        std::uint16_t decIdx = 0u;
                        const LLVOAvatar* avatarp = nullptr;
                        std::uint64_t attSig = 0u;
                        U32 estVerts = 0u;
                    };
                    static thread_local std::vector<C6RigEstJob> sC6RigEstJobs;
                    sC6RigEstJobs.clear();
                    for (U32 rk = 0u; rk < rankLimit; ++rk)
                    {
                        const std::uint16_t decIdx = sCrowdRankIndices[rk];
                        const auto& rDec = sRoFrameAvatarDecisions[decIdx];
                        const std::uint64_t attSig = sFrameAvatarAttBudgetSigs[decIdx];
                        if (!rDec.avatarp || attSig == 0u) continue;
                        U32 cachedVerts = 0u;
                        if (!avVertBudgetCache.lookup(rDec.uuidLo, rDec.uuidHi, attSig, frameNum, cachedVerts))
                        {
                            sC6RigEstJobs.push_back(C6RigEstJob{decIdx, rDec.avatarp, attSig, 0u});
                        }
                    }
                    if (firedodo_d3d12_cpu_c6::shouldParallelizeCrowdPhase(
                            true,
                            sC6RigEstJobs.size(),
                            firedodo_d3d12_cpu_c6::kMinParallelRigVertEstJobs))
                    {
                        firedodo_d3d12_cpu_c6::sCpuC6Telemetry.rigEstParDispatches.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_cpu_c6::sCpuC6Telemetry.rigEstParAvatars.fetch_add(
                            static_cast<std::uint64_t>(sC6RigEstJobs.size()), std::memory_order_relaxed);
                        auto* estPtr = sC6RigEstJobs.data();
                        firedodo_d3d12_cutover::FiredodoD3D12MultiCorePool::instance().parallelFor(
                            sC6RigEstJobs.size(),
                            [estPtr, &estimateAvatarRiggedMeshVerts](std::size_t ji) noexcept {
                                estPtr[ji].estVerts = estimateAvatarRiggedMeshVerts(estPtr[ji].avatarp);
                            });
                        for (const auto& estJob : sC6RigEstJobs)
                        {
                            const auto& rDec = sRoFrameAvatarDecisions[estJob.decIdx];
                            avVertBudgetCache.store(rDec.uuidLo, rDec.uuidHi, estJob.attSig, frameNum, estJob.estVerts);
                        }
                    }
                }
            }
            for (U32 rk = 0u; rk < rankLimit; ++rk)
            {
                if (avatarProfile) ++avatarProfile->budgetRankVisits;
                const std::uint16_t decIdx = sCrowdRankIndices[rk];
                auto& rDec = sRoFrameAvatarDecisions[decIdx];
                CrowdAvatarImpostorRecord& rRec = getFrameAvatarRec(decIdx);
                if (rDec.avatarp)
                {
                    std::uint64_t attSig = sFrameAvatarAttBudgetSigs[decIdx];
                    if (attSig == 0u)
                    {
                        std::uint64_t curAttDirtyEp = 0u;
                        if (rDec.avLocalId != 0u)
                        {
                            if (const auto itEp = sAvatarAttachmentDirtyEpoch.find(rDec.avLocalId);
                                itEp != sAvatarAttachmentDirtyEpoch.end())
                            {
                                curAttDirtyEp = itEp->second;
                            }
                        }
                        // Round 148: Avatars with a ready Animated Proxy track outfits directly via
                        // attachmentDirtyEpoch/outfitSig; do not re-hash 56 attachment points every 8f
                        // due to stale 2D-baker rRec.lastObservedIncompleteMesh.
                        const bool hasReadyProxyBudgetPre =
                            firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled() &&
                            rDec.avLocalId != 0u &&
                            [&]() noexcept -> bool {
                                const auto* pe = firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                                    .lookupOrCreateEntryMainThread(rDec.avLocalId, 0u, false);
                                return pe != nullptr && pe->readyProxy != nullptr && pe->readyProxy->materialCount > 0u;
                            }();
                        const U32 attSigMask = hasReadyProxyBudgetPre
                            ? 63u
                            : (rRec.lastObservedIncompleteMesh ? 7u : 31u);
                        if (((frameNum + static_cast<U32>(decIdx) * 3u) & attSigMask) != 0u)
                        {
                            if (const auto itSide = sAvatarPolicySideCache.find(
                                    firedodo_step2a_cache::AvatarUuidKey{rDec.uuidLo, rDec.uuidHi});
                                itSide != sAvatarPolicySideCache.end() &&
                                itSide->second.lastAttachmentBudgetSig != 0u &&
                                itSide->second.lastObservedAttDirtyEpoch == curAttDirtyEp)
                            {
                                attSig = itSide->second.lastAttachmentBudgetSig;
                            }
                        }
                        if (attSig == 0u)
                        {
                            attSig = computeAvatarAttachmentBudgetSig(rDec.avatarp, rDec.avLocalId);
                        }
                        sFrameAvatarAttBudgetSigs[decIdx] = attSig;
                    }
                    U32 cachedVerts = 0u;
                    if (avVertBudgetCache.lookup(rDec.uuidLo, rDec.uuidHi, attSig, frameNum, cachedVerts))
                    {
                        rRec.cachedRiggedVertCount = cachedVerts;
                    }
                    else
                    {
                        if (avatarProfile) ++avatarProfile->riggedEstimates;
                        const auto tRiggedEstimate = avatarNow();
                        const U32 estVerts = estimateAvatarRiggedMeshVerts(rDec.avatarp);
                        rRec.cachedRiggedVertCount = estVerts;
                        avVertBudgetCache.store(rDec.uuidLo, rDec.uuidHi, attSig, frameNum, estVerts);
                        if (avatarProfile) avatarProfile->riggedEstimateTime += ClubClock::now() - tRiggedEstimate;
                    }
                }
                // Drawn-vertex budget: scale cached L0 source vertices by this avatar's active
                // Generated LOD drawn ratio so L1/L2/L3 avatars are charged for drawn geometry.
                const U64 rawAvRiggedVerts = static_cast<U64>(rRec.cachedRiggedVertCount);
                const float genLodDrawnRatio = (generatedLodMode && rDec.avLocalId != 0u)
                    ? firedodo_d3d12_avatar_generated_lod::queryAvatarDrawnRatio(rDec.avLocalId)
                    : 1.0f;
                const U64 avRiggedVerts = (rawAvRiggedVerts > 0u && genLodDrawnRatio < 0.999f)
                    ? std::max<U64>(
                          1u,
                          static_cast<U64>(std::llround(
                              static_cast<double>(rawAvRiggedVerts) * static_cast<double>(genLodDrawnRatio))))
                    : rawAvRiggedVerts;
                const U64 nextRiggedVerts = running3DRiggedVerts + avRiggedVerts;
                if (rDec.selfProximityFloorExempt)
                {
                    const bool isCoreNearFloor = (rDec.rankDistSq <= kCoreSelfProximityFloorDistSq);
                    const bool alreadyOuter3D = !isCoreNearFloor && !rRec.wasImpostorMode && rRec.hasImpostorModeHistory;
                    const U64 protectedChargeVerts = (avRiggedVerts > 0u) ? avRiggedVerts : 150000ull;
                    const U64 nextProtectedChargeVerts = runningProtectedChargeVerts + protectedChargeVerts;
                    bool keepProtected = false;
                    if (isCoreNearFloor)
                    {
                        const bool withinCoreSeatCap =
                            (kProtectedCoreNearSeatCap == 0u) || (keptProtected3DCount < kProtectedCoreNearSeatCap);
                        keepProtected = !protectedRetainExhausted &&
                            (rk < kMinGuaranteed3DCrowdAvatars ||
                             (withinCoreSeatCap &&
                              nextRiggedVerts <= kHardProtected3DVertCeiling &&
                              nextProtectedChargeVerts <= kHardProtected3DVertCeiling));
                    }
                    else if (alreadyOuter3D)
                    {
                        keepProtected = !protectedRetainExhausted &&
                            keptProtected3DCount < kProtectedOuterNearRetainSeatCap &&
                            nextProtectedChargeVerts <= effectiveProtectedOuterNearRetainVertBudget;
                    }
                    else
                    {
                        keepProtected = !protectedEntryExhausted && !protectedRetainExhausted &&
                            keptProtected3DCount < kProtectedOuterNearSeatCap &&
                            nextProtectedChargeVerts <= effectiveProtectedOuterNearVertBudget;
                    }
                    if (keepProtected)
                    {
                        ++keptProtected3DCount;
                        runningProtectedChargeVerts = nextProtectedChargeVerts;
                    }
                    else
                    {
                        rDec.selfProximityFloorExempt = false;
                        if (isCoreNearFloor || alreadyOuter3D)
                        {
                            protectedRetainExhausted = true;
                            protectedEntryExhausted = true;
                        }
                        else
                        {
                            protectedEntryExhausted = true;
                        }
                    }
                }
                if (rk < kMinGuaranteed3DCrowdAvatars || rDec.selfProximityFloorExempt ||
                    (rk < maxNonImpostors && nextRiggedVerts <= static_cast<U64>(crowd3DVertCap)))
                {
                    running3DRiggedVerts = nextRiggedVerts;
                    ++admittedByVertBudget;
                }
                else if (rk + 1u < rawProtectedCount && !protectedRetainExhausted)
                {
                    continue;
                }
                else
                {
                    for (U32 clearRk = rk + 1u; clearRk < rawProtectedCount && clearRk < sActive3DCrowdCountThisFrame; ++clearRk)
                    {
                        sRoFrameAvatarDecisions[sCrowdRankIndices[clearRk]].selfProximityFloorExempt = false;
                    }
                    break;
                }
            }
            for (U32 clearRk = rankLimit; clearRk < rawProtectedCount && clearRk < sActive3DCrowdCountThisFrame; ++clearRk)
            {
                sRoFrameAvatarDecisions[sCrowdRankIndices[clearRk]].selfProximityFloorExempt = false;
            }
            protected3DCount = keptProtected3DCount;
            if (admittedByVertBudget < rankLimit)
            {
                effectiveMaxNonImpostors = std::max<U32>(
                    kMinGuaranteed3DCrowdAvatars,
                    admittedByVertBudget);
                crowdBudgetDiag.vertBudgetReduced = (effectiveMaxNonImpostors < maxNonImpostors);
            }
            crowdBudgetDiag.vertLoopRan = true;
            crowdBudgetDiag.postVertCap = effectiveMaxNonImpostors;
            crowdBudgetDiag.admittedByVertBudget = admittedByVertBudget;
            crowdBudgetDiag.rawProtectedCount = rawProtectedCount;
            crowdBudgetDiag.running3DRiggedVerts = running3DRiggedVerts;
            crowdBudgetDiag.runningProtectedChargeVerts = runningProtectedChargeVerts;
            crowdBudgetDiag.protectedEntryExhausted = protectedEntryExhausted;
            crowdBudgetDiag.protectedRetainExhausted = protectedRetainExhausted;
        }
        effectiveMaxNonImpostors = std::max(effectiveMaxNonImpostors, protected3DCount);
        // Round 24: read by rigged-slice eviction (isWithinCrowd3DRankLimit).
        sCrowd3DRankLimit = limitNonImpostors ? effectiveMaxNonImpostors + kNearDemoteHoldExtraRanks : 0u;
        // Round 24: only owners ranked below this keep the R23 main 3D seat this frame.
        const U32 main3DSeatCutoff = limitNonImpostors
            ? main3DSeatRankCutoff(effectiveMaxNonImpostors, sActive3DCrowdCountThisFrame, [&](U32 rank) {
                  return hadMainAvatarDrawsLastFrame(sRoFrameAvatarDecisions[sCrowdRankIndices[rank]], frameNum);
              })
            : 0xFFFFFFFFu;
        float demoteBoundaryDistMeters = 1.0e6f;
        float promoteBoundaryDistMeters = 1.0e6f;
        if (limitNonImpostors && effectiveMaxNonImpostors > 0u &&
            sActive3DCrowdCountThisFrame > effectiveMaxNonImpostors)
        {
            demoteBoundaryDistMeters = std::sqrt(std::max(
                0.0f,
                sRoFrameAvatarDecisions[sCrowdRankIndices[effectiveMaxNonImpostors - 1u]].rankDistSq));
            promoteBoundaryDistMeters = std::sqrt(std::max(
                0.0f,
                sRoFrameAvatarDecisions[sCrowdRankIndices[effectiveMaxNonImpostors]].rankDistSq));
        }
        constexpr U32 kMaxLiveAvatarWakesPerFrame = 2u;
        const bool paceNearReentryOnly = inInitialWarmupWindow || sRiggedArrivalBurstFrames <= 64u;
        static thread_local std::vector<std::uint16_t> sPromotionOrder;
        static thread_local std::vector<U32> sNearPromotionAge;
        sPromotionOrder = sCrowdRankIndices;
        sNearPromotionAge.assign(sRoFrameAvatarDecisions.size(), 0u);
        if (limitNonImpostors && riggedBindProbe == nullptr)
        {
            const U32 active3DLimit = std::min<U32>(effectiveMaxNonImpostors, sActive3DCrowdCountThisFrame);
            U32 waiting = 0u;
            for (const auto di : sPromotionOrder)
            {
                const auto& d = sRoFrameAvatarDecisions[di];
                if (!d.selfProximityFloorExempt) break;
                auto& side = sAvatarPolicySideCache[{d.uuidLo, d.uuidHi}];
                const bool packing = side.nearPromotionSince != 0u && asyncRiggedPackAllowedForRemote &&
                    firedodo_rigged_async_pack::RiggedAsyncPacker::instance().isInImpostorTransition(
                        d.avLocalId, sRiggedBindArenaGeneration);
                if (!getFrameAvatarRec(di).wasImpostorMode && !packing) continue;
                if (side.nearPromotionSince == 0u || frameNum - side.lastSeenFrame > 1u)
                    side.nearPromotionSince = frameNum;
                sNearPromotionAge[di] = 1u + frameNum - side.nearPromotionSince;
                ++waiting;
            }
            if (waiting != 0u)
            {
                // A stream of closer arrivals cannot take the first upload from a waiting
                // near owner. Equal-age and ordinary owners retain their distance order.
                // R122: Avatars zoomed directly in front of the camera (<= 4.5 m) always
                // jump ahead of older outer-ring (4.5-8 m) or self-anchor waiters.
                std::sort(sPromotionOrder.begin(), sPromotionOrder.begin() + protected3DCount, [](auto a, auto b) {
                    const auto& da = sRoFrameAvatarDecisions[a];
                    const auto& db = sRoFrameAvatarDecisions[b];
                    return firedodo_d3d12_avatar_impostor::nearPromotionOrderBefore(
                        firedodo_d3d12_avatar_impostor::NearPromotionOrderKey{
                            sNearPromotionAge[a] != 0u &&
                                firedodo_d3d12_avatar_impostor::isCameraCoreZoom3DAvatar(da.culledOffFrustum, da.distSq),
                            da.distSq,
                            sNearPromotionAge[a],
                            da.crowdRank},
                        firedodo_d3d12_avatar_impostor::NearPromotionOrderKey{
                            sNearPromotionAge[b] != 0u &&
                                firedodo_d3d12_avatar_impostor::isCameraCoreZoom3DAvatar(db.culledOffFrustum, db.distSq),
                            db.distSq,
                            sNearPromotionAge[b],
                            db.crowdRank});
                });
            }
            U64 reentryEstVerts = 0u;
            U32 reentries = 0u;
            for (U32 rk = 0u; rk < active3DLimit; ++rk)
            {
                const auto decIdx = sPromotionOrder[rk];
                auto& rDec = sRoFrameAvatarDecisions[decIdx];
                if (rDec.isSelf || rDec.isInvisible || rDec.isCloudUnready || forcedImpostorReason(rDec))
                {
                    continue;
                }
                CrowdAvatarImpostorRecord& rRec = getFrameAvatarRec(decIdx);
                // Bug 1B fix: An avatar already packing in background workers MUST NOT hog the
                // lone reentryEstVerts == 0u slot and head-of-line starve other approaching avatars.
                if (asyncRiggedPackAllowedForRemote &&
                    rDec.avLocalId != 0u &&
                    firedodo_rigged_async_pack::RiggedAsyncPacker::instance().isInImpostorTransition(
                        rDec.avLocalId, sRiggedBindArenaGeneration))
                {
                    continue;
                }
                // During arrival, complete nearby billboards can stay visible while another
                // avatar finishes its cold bind upload. Preserve the usual arrival path for new arrivals.
                if (paceNearReentryOnly &&
                    (!rRec.wasImpostorMode || !rDec.selfProximityFloorExempt ||
                     !(firedodoIsAvatarD3D12Suppressed3D(rDec.avatarp->getID()) ||
                       firedodoIsAvatarD3D12SettledAnimatedProxy(rDec.avatarp->getID()))))
                {
                    continue;
                }
                if (!rRec.wasImpostorMode)
                {
                    if (rDec.avLocalId != 0u)
                    {
                        sFrameAdmittedUploadAvatarIds.insert(rDec.avLocalId);
                    }
                    continue;
                }
                const U64 estVerts = static_cast<U64>(rRec.cachedRiggedVertCount);
                const U64 reentryCapVerts = rDec.selfProximityFloorExempt
                    ? static_cast<U64>(kMaxBakeBurstBindUploadVertsPerFrame)
                    : static_cast<U64>(kSteadyRiggedBindUploadVertsPerFrame);
                if (reentries < kMaxLiveAvatarWakesPerFrame &&
                    (reentryEstVerts == 0u || reentryEstVerts + estVerts <= reentryCapVerts))
                {
                    if (rDec.avLocalId != 0u)
                    {
                        sFrameAdmittedUploadAvatarIds.insert(rDec.avLocalId);
                    }
                    reentryEstVerts += std::max<U64>(estVerts, 1u);
                    ++reentries;
                }
                else if (rRec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                         rRec.activeEpoch != 0u &&
                         firedodoQueryD3D12AvatarImpostorSlotValid(rRec.activeSlot, rRec.activeEpoch))
                {
                    rDec.defer3DReentryOneFrame = true;
                }
            }
        }

        const auto tAvatarPolicy = rosterPhaseNow();
        const bool trackPolicySubTimers = !gHeadlessClient;
        auto policySubNow = [trackPolicySubTimers]() noexcept -> ClubClock::time_point {
            return trackPolicySubTimers ? ClubClock::now() : ClubClock::time_point{};
        };
        ClubClock::duration policySigDur{};
        ClubClock::duration policyAppDur{};
        ClubClock::duration policyRezDur{};
        ClubClock::duration policyAsyncDur{};
        ClubClock::duration policyPoseDur{};
        ClubClock::duration policyTexDur{};
        double maxAvPolicyMs = 0.0;
        U64 maxAvAttObjs = 0u;
        U32 appRefBudgetDeferred = 0u;
        static thread_local std::vector<std::size_t> sWakeResumeIndices;
        sWakeResumeIndices.clear();
        // Evaluate SL-faithful crowd impostor state, mode-validated GPU slots & 1-view perspective bake priorities.
        static thread_local std::vector<std::uint16_t> sBakeCandidateDecIndices;
        sBakeCandidateDecIndices.clear();
        static thread_local std::vector<std::uint16_t> sColdUnbakedOverflowDecIndices;
        sColdUnbakedOverflowDecIndices.clear();
        U32 coldUnbakedImpostorNeededCount = 0u;
        U32 main3DSeatsKeptThisFrame = 0u;
        U32 main3DSeatsCappedThisFrame = 0u; // Round 24: seats denied by kMaxMain3DSeats
        U32 hybridImpostorsEmittedThisFrame = 0u;
        U32 hybridKeep3DBakingThisFrame = 0u;
        U32 classicKeep3DBakingThisFrame = 0u;
        U32 lastMain3DSeatAvatar = 0u;
        U32 nearDemoteHeldThisFrame = 0u;
        U32 nearDemoteReleasedThisFrame = 0u;
        U32 lastNearDemoteHoldAvatar = 0u;
        U32 backoffReadyTexScansThisFrame = 0u;
        U32 commitOnlyReadyTexScansThisFrame = 0u;
        U32 totalReadyTexScansThisFrame = 0u;
        auto& countAvatarReadyTextures = countAvatarReadyTexturesForCrowd;
        std::uint32_t incompleteMeshSlotCountThisFrame = 0u;
        U32 nonUrgentAppearanceRefreshesThisFrame = 0u;
        U32 totalAppearanceRefreshesThisFrame = 0u;
        constexpr U32 kMaxNonUrgentAppearanceRefreshesPerFrame = 4u;
        constexpr U32 kMaxNonNearAppearanceRefreshesTotalPerFrame = 6u;
        constexpr U32 kMaxNonNearReadyTexScansTotalPerFrame = 4u;
        // Round 138: Resolve animatedProxyModeOn & per-avatar ready-proxy mask ONCE before the
        // policy/sig loop so settled Animated Proxies are recognized as settled (instead of failing
        // legacy 2D-impostor rec.activeSlot checks and burning appearanceRefresh / poseHash /
        // countAvatarReadyTextures CPU every frame).
        const bool animatedProxyModeOn = firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled();
        static thread_local std::vector<std::uint8_t> sFrameHasReadyProxyEarly;
        sFrameHasReadyProxyEarly.assign(sRoFrameAvatarDecisions.size(), 0u);
        if (animatedProxyModeOn)
        {
            auto& proxyMgrEarly = firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance();
            const std::size_t decCntEarly = sRoFrameAvatarDecisions.size();
            for (std::size_t di = 1u; di < decCntEarly; ++di)
            {
                const auto& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready ||
                    dec.avatarp == nullptr || dec.avatarp->isControlAvatar())
                {
                    continue;
                }
                const auto* pEntryEarly = proxyMgrEarly.lookupOrCreateEntryMainThread(dec.avLocalId, 0u, false);
                if (pEntryEarly != nullptr &&
                    pEntryEarly->readyProxy != nullptr &&
                    pEntryEarly->readyProxy->materialCount > 0u)
                {
                    sFrameHasReadyProxyEarly[di] = 1u;
                    // Round 142: Keep every live region avatar's readyProxy + tiny Low fallback alive
                    // (including off-frustum and live-3D avatars) by refreshing lastTouchedFrame only
                    // after >512f idle — well above 180f High/Medium GPU span retirement so arenaMB
                    // stays lean, and well below 900f entry eviction so turning the camera around
                    // never triggers a 25+ avatar first-impostor-pending rebuild storm!
                    if (frameNum > pEntryEarly->lastTouchedFrame &&
                        (frameNum - pEntryEarly->lastTouchedFrame) > 512u)
                    {
                        (void)proxyMgrEarly.lookupOrCreateEntryMainThread(dec.avLocalId, frameNum, false);
                    }
                }
            }
        }
        // Round 53 (ARCH C6 / Gap G4): precompute non-reusable policy attachment signatures in parallel
        // so the sequential policy loop consumes pre-filled sFrameAvatarAttBudgetSigs[di] in O(1).
        if (firedodo_d3d12_cpu_c6::c6ParallelCrowdEnabled() &&
            sRoFrameAvatarDecisions.size() > firedodo_d3d12_cpu_c6::kMinParallelBudgetSigJobs)
        {
            struct C6PolicySigJob
            {
                std::uint16_t decIdx = 0u;
                const LLVOAvatar* avatarp = nullptr;
                std::uint64_t dirtyEpoch = 0u;
                bool hasDirtyEpoch = false;
            };
            static thread_local std::vector<C6PolicySigJob> sC6PolicySigJobs;
            sC6PolicySigJobs.clear();
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                const auto& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || dec.isInvisible || dec.isCloudUnready || dec.isJellyDoll ||
                    !dec.avatarp || dec.avatarp->isControlAvatar() ||
                    sFrameAvatarAttBudgetSigs[di] != 0u)
                {
                    continue;
                }
                const CrowdAvatarImpostorRecord& rec = getFrameAvatarRec(di);
                const auto itSide = sAvatarPolicySideCache.find(
                    firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi});
                std::uint64_t curAttDirtyEp = 0u;
                bool hasDirtyEp = false;
                if (dec.avLocalId != 0u)
                {
                    if (const auto itEp = sAvatarAttachmentDirtyEpoch.find(dec.avLocalId);
                        itEp != sAvatarAttachmentDirtyEpoch.end())
                    {
                        curAttDirtyEp = itEp->second;
                        hasDirtyEp = true;
                    }
                }
                bool canReuse = false;
                if (itSide != sAvatarPolicySideCache.end() &&
                    itSide->second.lastAttachmentBudgetSig != 0u &&
                    itSide->second.lastBakedTexSig != 0u &&
                    curAttDirtyEp == itSide->second.lastObservedAttDirtyEpoch)
                {
                    const bool isNearOrActive3DPre =
                        (!limitNonImpostors ||
                         (!dec.culledOffFrustum && dec.crowdRank < effectiveMaxNonImpostors) ||
                         dec.rankDistSq <= kNearCrowdDistanceSq);
                    const bool hasReadyProxyPreC6 =
                        animatedProxyModeOn && (di < sFrameHasReadyProxyEarly.size()) &&
                        (sFrameHasReadyProxyEarly[di] != 0u);
                    const bool settledOrBackedOffImpostor =
                        rec.wasImpostorMode &&
                        !isNearOrActive3DPre &&
                        (hasReadyProxyPreC6 ||
                         (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                          rec.activeEpoch != 0u &&
                          (!rec.lastObservedIncompleteMesh || rec.incompleteMeshRebakeStreak >= 2u)));
                    canReuse =
                        (settledOrBackedOffImpostor &&
                         (((frameNum + static_cast<U32>(di) * 3u) & 63u) != 0u)) ||
                        (!rec.lastObservedIncompleteMesh &&
                         (((frameNum + static_cast<U32>(di) * 3u) & 31u) != 0u)) ||
                        (rec.lastObservedIncompleteMesh &&
                         (((frameNum + static_cast<U32>(di) * 3u) & 15u) != 0u));
                }
                if (!canReuse)
                {
                    sC6PolicySigJobs.push_back(C6PolicySigJob{
                        static_cast<std::uint16_t>(di), dec.avatarp, curAttDirtyEp, hasDirtyEp});
                }
            }
            if (firedodo_d3d12_cpu_c6::shouldParallelizeCrowdPhase(
                    true,
                    sC6PolicySigJobs.size(),
                    firedodo_d3d12_cpu_c6::kMinParallelBudgetSigJobs))
            {
                const auto tParSig0 = policySubNow();
                firedodo_d3d12_cpu_c6::sCpuC6Telemetry.sigPrecompParDispatches.fetch_add(1u, std::memory_order_relaxed);
                firedodo_d3d12_cpu_c6::sCpuC6Telemetry.sigPrecompParAvatars.fetch_add(
                    static_cast<std::uint64_t>(sC6PolicySigJobs.size()), std::memory_order_relaxed);
                const auto* jobsPtr = sC6PolicySigJobs.data();
                auto* sigsPtr = sFrameAvatarAttBudgetSigs.data();
                firedodo_d3d12_cutover::FiredodoD3D12MultiCorePool::instance().parallelFor(
                    sC6PolicySigJobs.size(),
                    [jobsPtr, sigsPtr, &computeAvatarAttachmentBudgetSigWithEpoch](std::size_t ji) noexcept {
                        const auto& job = jobsPtr[ji];
                        sigsPtr[job.decIdx] = computeAvatarAttachmentBudgetSigWithEpoch(
                            job.avatarp, job.dirtyEpoch, job.hasDirtyEpoch);
                    });
                if (trackPolicySubTimers) policySigDur += ClubClock::now() - tParSig0;
            }
        }
        U32 frameNearCoarseLodUpgrades = 0u;
        constexpr U32 kMaxNearCoarseLodUpgradesPerFrame = 2u;
        for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
        {
            auto& dec = sRoFrameAvatarDecisions[di];
            if (dec.isSelf || dec.isInvisible || (dec.avatarp && dec.avatarp->isControlAvatar()))
            {
                continue;
            }
            if (dec.isCloudUnready)
            {
                // RC-CLOUD-1: Never bake or emit impostors while avatar is still an orange particle cloud!
                dec.suppress3DInMainView = true;
                dec.emitImpostorBillboard = false;
                dec.ditherCoverage3D = 0u;
                dec.ditherCoverageImpostor = 0u;
                continue;
            }
            if (avatarProfile) ++avatarProfile->policyAvatars;
            const auto tAvPolicyStart = policySubNow();
            LLVOAvatar* avatarp = dec.avatarp;
            CrowdAvatarImpostorRecord& rec = getFrameAvatarRec(di);
            rec.lastSeenFrame = frameNum;
            if (rec.firstSeenElapsedSec <= 0.0 || curSceneElapsedSec < rec.firstSeenElapsedSec)
            {
                rec.firstSeenElapsedSec = curSceneElapsedSec;
            }
            AvatarPolicyStep2aSideState& side =
                sAvatarPolicySideCache[firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi}];
            if (frameNum - side.lastSeenFrame > 1u) side.firstBakeWaitingSince = 0u;
            side.lastSeenFrame = frameNum;
            if (sNearPromotionAge[di] == 0u) side.nearPromotionSince = 0u;

            // Track motion stationarity & previous center for billboard velocity vectors.
            const std::array<float, 3> curBasePos = dec.renderCenterWorld;
            if (rec.hasLastPos && !frameCameraTeleportCut32m)
            {
                const float mdx = curBasePos[0] - rec.lastWorldPos[0];
                const float mdy = curBasePos[1] - rec.lastWorldPos[1];
                const float mdz = curBasePos[2] - rec.lastWorldPos[2];
                const float moveSq = mdx * mdx + mdy * mdy + mdz * mdz;
                if (std::isfinite(moveSq) && moveSq <= (0.04f * 0.04f))
                {
                    rec.stationaryFrames = std::min<U32>(rec.stationaryFrames + 1u, 100000u);
                }
                else
                {
                    rec.stationaryFrames = 0u;
                }
            }
            else
            {
                rec.stationaryFrames = 0u;
            }

            // Lightweight appearance/outfit + loaded rigged/attachment mesh state hash (RC-IMP-2).
            std::uint64_t curAttBudgetSig = sFrameAvatarAttBudgetSigs[di];
            std::uint64_t curBakedTexSig = side.lastBakedTexSig;
            bool attOrBakedSigChanged = false;
            const bool isNearOrActive3DPre =
                !dec.isJellyDoll &&
                (!limitNonImpostors ||
                 (!dec.culledOffFrustum && dec.crowdRank < effectiveMaxNonImpostors) ||
                 dec.rankDistSq <= kNearCrowdDistanceSq);
            const bool hasReadyProxyPre =
                animatedProxyModeOn && (di < sFrameHasReadyProxyEarly.size()) &&
                (sFrameHasReadyProxyEarly[di] != 0u);
            const bool looksSettledCompletePre =
                !dec.isJellyDoll &&
                rec.wasImpostorMode &&
                (hasReadyProxyPre ||
                 (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                  rec.activeEpoch != 0u &&
                  !rec.lastObservedIncompleteMesh &&
                  !rec.lastObservedUnreadyTextures &&
                  rec.rejectedIncompleteEpoch == 0u));
            if (!dec.isJellyDoll)
            {
                std::uint64_t curAttDirtyEp = 0u;
                if (dec.avLocalId != 0u)
                {
                    if (const auto itEp = sAvatarAttachmentDirtyEpoch.find(dec.avLocalId);
                        itEp != sAvatarAttachmentDirtyEpoch.end())
                    {
                        curAttDirtyEp = itEp->second;
                    }
                }
                const bool settledOrBackedOffImpostor =
                    !isNearOrActive3DPre &&
                    ((rec.wasImpostorMode &&
                      (hasReadyProxyPre ||
                       (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                        rec.activeEpoch != 0u &&
                        (!rec.lastObservedIncompleteMesh || rec.incompleteMeshRebakeStreak >= 2u)))) ||
                     (animatedProxyModeOn && hasReadyProxyPre && dec.culledOffFrustum));
                const bool canReuseSettledSigs =
                    side.lastAttachmentBudgetSig != 0u &&
                    side.lastBakedTexSig != 0u &&
                    curAttDirtyEp == side.lastObservedAttDirtyEpoch &&
                    ((settledOrBackedOffImpostor &&
                      (((frameNum + static_cast<U32>(di) * 3u) & 63u) != 0u)) ||
                     (!rec.lastObservedIncompleteMesh &&
                      (((frameNum + static_cast<U32>(di) * 3u) & 31u) != 0u)) ||
                     (rec.lastObservedIncompleteMesh &&
                      (((frameNum + static_cast<U32>(di) * 3u) & 15u) != 0u)));
                if (canReuseSettledSigs)
                {
                    curAttBudgetSig = side.lastAttachmentBudgetSig;
                    sFrameAvatarAttBudgetSigs[di] = curAttBudgetSig;
                    curBakedTexSig = side.lastBakedTexSig;
                    attOrBakedSigChanged = false;
                }
                else
                {
                    const auto tSig0 = policySubNow();
                    if (curAttBudgetSig == 0u)
                    {
                        curAttBudgetSig = computeAvatarAttachmentBudgetSig(avatarp, dec.avLocalId);
                        sFrameAvatarAttBudgetSigs[di] = curAttBudgetSig;
                    }
                    curBakedTexSig = computeAvatarBakedTexSig(avatarp);
                    side.lastObservedAttDirtyEpoch = curAttDirtyEp;
                    attOrBakedSigChanged =
                        (side.lastAttachmentBudgetSig != 0u && curAttBudgetSig != side.lastAttachmentBudgetSig) ||
                        (side.lastBakedTexSig != 0u && curBakedTexSig != side.lastBakedTexSig);
                    if (trackPolicySubTimers) policySigDur += ClubClock::now() - tSig0;
                }
            }
            firedodo_step2a_cache::AvatarPolicyCadenceInput cadenceIn{};
            cadenceIn.frameNum = frameNum;
            cadenceIn.avatarSlotIndex = static_cast<U32>(di);
            cadenceIn.lastRefreshFrame = side.lastAppearanceRefreshFrame;
            cadenceIn.incompleteMeshRebakeStreak = rec.incompleteMeshRebakeStreak;
            cadenceIn.incompleteTexRebakeStreak = rec.incompleteTexRebakeStreak;
            cadenceIn.hasCachedAppearanceHash = (rec.lastAppearanceHash != 0u);
            cadenceIn.hasCachedPoseHash = (side.cachedPoseHash != 0u);
            cadenceIn.wasJellyDoll = rec.wasJellyDoll;
            cadenceIn.lastObservedIncompleteMesh = rec.lastObservedIncompleteMesh;
            cadenceIn.isNearOrActive3D = isNearOrActive3DPre;
            cadenceIn.hasCompleteSettledImpostor = looksSettledCompletePre;
            cadenceIn.attachmentOrBakedSigChanged = attOrBakedSigChanged;

            std::uint64_t appHash = 14695981039346656037ULL;
            auto mixApp = [&](std::uint64_t v) noexcept {
                appHash = (appHash ^ v) * 1099511628211ULL;
            };
            mixApp(dec.isJellyDoll ? 0x4A454C4C59ULL : 0x33444156ULL);
            if (dec.isJellyDoll)
            {
                if (avatarProfile) ++avatarProfile->jellyAppearances;
                U32 jc0 = 0u, jc1 = 0u, jc2 = 0u;
                std::memcpy(&jc0, &dec.jellyColor[0], sizeof(U32));
                std::memcpy(&jc1, &dec.jellyColor[1], sizeof(U32));
                std::memcpy(&jc2, &dec.jellyColor[2], sizeof(U32));
                mixApp(jc0);
                mixApp(jc1);
                mixApp(jc2);
                mixApp(avatarp->isWearingWearableType(LLWearableType::WT_SKIRT) ? 1u : 0u);
            }
            else
            {
                // Round 28b: with generated LODs an incomplete outfit keeps its 16-frame recheck, so
                // the outfit hold (cutover_scene.cpp) sees the last mesh arrive without a 128-frame lag.
                // Round 143: when an avatar already has a ready Animated Proxy, its outfit tracking runs
                // directly via attachmentDirtyEpoch & outfitSig, so legacy 2D-impostor incomplete-mesh
                // recheck does not need to saturate policyAppDur every frame.
                const bool steadyActive3DSkipAppRefresh =
                    !gHeadlessClient &&
                    isNearOrActive3DPre &&
                    !rec.wasImpostorMode &&
                    rec.lastAppearanceHash != 0u &&
                    !attOrBakedSigChanged &&
                    !(generatedLodMode && rec.lastObservedIncompleteMesh && !hasReadyProxyPre) &&
                    (((frameNum + static_cast<U32>(di) * 3u) & 127u) != 0u);
                // Round 49: once a generated-LOD avatar without an impostor has been observed for >= 45 s,
                // any still-incomplete face is a permanently broken/unloaded asset — back off to the
                // steady 128-frame cadence so club crowds do not saturate policyAppDur every frame.
                const double policySeenAgeSec =
                    (rec.firstSeenElapsedSec > 0.0 && curSceneElapsedSec >= rec.firstSeenElapsedSec)
                        ? (curSceneElapsedSec - rec.firstSeenElapsedSec)
                        : 0.0;
                const bool settledGenLodIncompleteBackoff =
                    !gHeadlessClient &&
                    generatedLodMode &&
                    (!limitNonImpostors || hybridDistantImpostorsActive) &&
                    rec.activeSlot >= kFiredodoAvatarImpostorMaxSlots &&
                    isNearOrActive3DPre &&
                    !rec.wasImpostorMode &&
                    rec.lastAppearanceHash != 0u &&
                    !attOrBakedSigChanged &&
                    rec.lastObservedIncompleteMesh &&
                    policySeenAgeSec >= 45.0 &&
                    (((frameNum + static_cast<U32>(di) * 3u) & 127u) != 0u);
                const bool wallCapDeferAppRefresh =
                    trackPolicySubTimers &&
                    rec.lastAppearanceHash != 0u &&
                    totalAppearanceRefreshesThisFrame >= 2u &&
                    std::chrono::duration<double, std::milli>(policyAppDur).count() >= 0.6;
                // Round 138/143: Settled ready Animated Proxies (both in-view and off-frustum) track
                // outfit changes directly via attachmentDirtyEpoch & outfitSig in proxy harvest; avoid
                // saturating legacy 2D-impostor appearanceRefresh when attachmentDirtyEpoch/sigs are unchanged.
                const bool settledAnimatedProxySkipAppRefresh =
                    animatedProxyModeOn &&
                    hasReadyProxyPre &&
                    (rec.wasImpostorMode || dec.culledOffFrustum) &&
                    (!isNearOrActive3DPre || rec.wasImpostorMode) &&
                    rec.lastAppearanceHash != 0u &&
                    !attOrBakedSigChanged &&
                    (((frameNum + static_cast<U32>(di) * 3u) & 255u) != 0u);
                const bool canDeferNonUrgentAppearanceRefresh =
                    steadyActive3DSkipAppRefresh ||
                    settledGenLodIncompleteBackoff ||
                    settledAnimatedProxySkipAppRefresh ||
                    wallCapDeferAppRefresh ||
                    (rec.lastAppearanceHash != 0u &&
                     !isNearOrActive3DPre &&
                     ((!attOrBakedSigChanged &&
                       nonUrgentAppearanceRefreshesThisFrame >= kMaxNonUrgentAppearanceRefreshesPerFrame) ||
                      totalAppearanceRefreshesThisFrame >= kMaxNonNearAppearanceRefreshesTotalPerFrame));
                if (!firedodo_step2a_cache::shouldRunAvatarAppearanceRefresh(cadenceIn) ||
                    canDeferNonUrgentAppearanceRefresh)
                {
                    if (wallCapDeferAppRefresh) ++appRefBudgetDeferred;
                    if (avatarProfile) ++avatarProfile->appearanceReuses;
                    appHash = rec.lastAppearanceHash;
                }
                else
                {
                    ++totalAppearanceRefreshesThisFrame;
                    if (!isNearOrActive3DPre && !attOrBakedSigChanged)
                    {
                        ++nonUrgentAppearanceRefreshesThisFrame;
                    }
                    if (avatarProfile) ++avatarProfile->appearanceRefreshes;
                    const auto tAppearanceRefresh = (avatarProfile || trackPolicySubTimers)
                        ? ClubClock::now()
                        : ClubClock::time_point{};
                    mixApp(static_cast<std::uint64_t>(avatarp->getNumTEs()));
                for (U32 bi = 0u; bi < static_cast<U32>(LLAvatarAppearanceDefines::BAKED_NUM_INDICES); ++bi)
                {
                    if (LLViewerTexture* bt = avatarp->getBakedTexture(static_cast<U8>(bi)))
                    {
                        std::uint64_t bidLo = 0u;
                        std::memcpy(&bidLo, bt->getID().mData, 8u);
                        mixApp(bidLo);
                        mixApp(static_cast<std::uint64_t>(std::max<S32>(0, bt->getWidth())) << 16u |
                               static_cast<std::uint64_t>(std::max<S32>(0, bt->getHeight())));
                    }
                }
                std::uint64_t attObjCount = 0u;
                std::uint64_t readyAttObjCount = 0u;
                std::uint64_t loadedAttFaceCount = 0u;
                std::uint64_t totalAttFaceCount = 0u;
                std::uint64_t unreadyAttFaceCount = 0u;
                std::uint64_t loadedRiggedFaceCount = 0u;
                std::uint64_t loadedRiggedVertCount = 0u;
                std::uint64_t pendingUnloadedAttCount = 0u;
                auto inspectAttObjForHash = [&](LLViewerObject* attObj) noexcept {
                    if (!attObj || attObj->isDead() || attObj->isHUDAttachment()) return;
                    if (avatarProfile) ++avatarProfile->appearanceObjects;
                    ++attObjCount;
                    const LLVOVolume* vov = (attObj->getPCode() == LL_PCODE_VOLUME) ? fastAsVolume(attObj) : nullptr;
                    const bool isMeshUnloaded =
                        vov != nullptr &&
                        vov->isMesh() &&
                        (vov->getVolume() == nullptr || !vov->getVolume()->isMeshAssetLoaded());
                    LLDrawable* d = attObj->mDrawable.get();
                    if (d != nullptr && !d->isDead() && d->isState(LLDrawable::FORCE_INVISIBLE))
                    {
                        return;
                    }
                    if (isMeshUnloaded)
                    {
                        ++pendingUnloadedAttCount;
                        return;
                    }
                    if (!d || d->isDead() || d->getNumFaces() <= 0)
                    {
                        return;
                    }
                    const bool isRig = (vov != nullptr && vov->isRiggedMesh());
                    U32 readyFacesOnObj = 0u;
                    U32 totalFacesOnObj = 0u;
                    U32 unreadyFacesOnObj = 0u;
                    U32 readyRigFacesOnObj = 0u;
                    U32 readyRigVertsOnObj = 0u;
                    if (avatarProfile) avatarProfile->appearanceFaces += static_cast<U32>(d->getFaces().size());
                    const auto& facesOnObj = d->getFaces();
                    for (S32 fi = 0; fi < static_cast<S32>(facesOnObj.size()); ++fi)
                    {
                        LLFace* f = facesOnObj[fi];
                        if (f == nullptr) continue;
                        ++totalFacesOnObj;
                        if (f->hasGeometry())
                        {
                            if (f->getVertexBuffer() != nullptr && f->getGeomCount() >= 3u)
                            {
                                ++readyFacesOnObj;
                                if (isRig || f->mSkinInfo.notNull() || f->isState(LLFace::RIGGED))
                                {
                                    ++readyRigFacesOnObj;
                                    readyRigVertsOnObj += static_cast<U32>(f->getGeomCount());
                                }
                            }
                            else if (f->getVertexBuffer() != nullptr ||
                                     !isAttachmentFaceIntentionallyHidden(attObj, f, fi))
                            {
                                // Round 26: a hidden face never gets a vertex buffer, so it does not
                                // keep the mesh incomplete (lastObservedIncompleteMesh): in the R25
                                // run it blocked the held mesh capture of most mesh bodies.
                                ++unreadyFacesOnObj;
                            }
                        }
                    }
                    totalAttFaceCount += totalFacesOnObj;
                    unreadyAttFaceCount += unreadyFacesOnObj;
                    if (readyFacesOnObj == 0u)
                    {
                        if (unreadyFacesOnObj > 0u)
                        {
                            ++pendingUnloadedAttCount;
                        }
                    }
                    else
                    {
                        ++readyAttObjCount;
                        loadedAttFaceCount += readyFacesOnObj;
                        loadedRiggedFaceCount += readyRigFacesOnObj;
                        loadedRiggedVertCount += readyRigVertsOnObj;
                        if (unreadyFacesOnObj > 0u)
                        {
                            ++pendingUnloadedAttCount;
                        }
                    }
                };
                static thread_local std::vector<LLViewerObject*> sHashAttStack;
                for (const auto& attPair : avatarp->mAttachmentPoints)
                {
                    if (!attPair.second || attPair.second->getIsHUDAttachment()) continue;
                    for (const LLPointer<LLViewerObject>& attRoot : attPair.second->mAttachedObjects)
                    {
                        if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                        if constexpr (kCacheAttachmentOwnerHierarchy)
                        {
                            if (attRoot->getChildren().empty())
                            {
                                inspectAttObjForHash(attRoot.get());
                                continue;
                            }
                            auto foundBr = sAttachmentBranches.find(attRoot.get());
                            if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                            {
                                const auto& brNodes = foundBr->second.nodes;
                                for (std::size_t ni = 0u; ni < brNodes.size();)
                                {
                                    LLViewerObject* brObj = brNodes[ni].object;
                                    if (brObj->isDead() || brObj->isHUDAttachment())
                                    {
                                        ni = brNodes[ni].end;
                                        continue;
                                    }
                                    inspectAttObjForHash(brObj);
                                    ++ni;
                                }
                                continue;
                            }
                        }
                        sHashAttStack.clear();
                        sHashAttStack.push_back(attRoot.get());
                        while (!sHashAttStack.empty())
                        {
                            LLViewerObject* curAtt = sHashAttStack.back();
                            sHashAttStack.pop_back();
                            inspectAttObjForHash(curAtt);
                            for (const LLPointer<LLViewerObject>& childObj : curAtt->getChildren())
                            {
                                if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                                {
                                    sHashAttStack.push_back(childObj.get());
                                }
                            }
                        }
                    }
                }
                const bool pendingAttachmentData =
                    (!avatarp->isFullyLoaded() && !avatarp->hasFirstFullAttachmentData()) ||
                    avatarp->hasPendingAttachedMeshes();
                mixApp(attObjCount);
                mixApp(readyAttObjCount);
                mixApp(loadedAttFaceCount);
                mixApp(totalAttFaceCount);
                mixApp(unreadyAttFaceCount);
                mixApp(loadedRiggedFaceCount);
                mixApp(pendingUnloadedAttCount);
                mixApp(pendingAttachmentData ? 1u : 0u);
                rec.cachedRiggedVertCount = static_cast<U32>(
                    std::min<std::uint64_t>(loadedRiggedVertCount, 0xFFFFFFFFULL));
                if (curAttBudgetSig != 0u)
                {
                    avVertBudgetCache.store(dec.uuidLo, dec.uuidHi, curAttBudgetSig, frameNum, rec.cachedRiggedVertCount);
                }
                side.lastAttachmentBudgetSig = curAttBudgetSig;
                side.lastBakedTexSig = curBakedTexSig;
                side.lastAppearanceRefreshFrame = frameNum;
                const U32 curReadyFaceCount32 = static_cast<U32>(
                    std::min<std::uint64_t>(loadedAttFaceCount, 0xFFFFFFFFULL));
                const U32 curReadyAttObjCount32 = static_cast<U32>(
                    std::min<std::uint64_t>(readyAttObjCount, 0xFFFFFFFFULL));
                firedodo_d3d12_avatar_impostor::resetIncompleteRebakeStreakOnProgress(
                    rec.incompleteMeshRebakeStreak, curReadyFaceCount32, rec.lastObservedReadyFaceCount);
                firedodo_d3d12_avatar_impostor::resetIncompleteRebakeStreakOnProgress(
                    rec.incompleteMeshRebakeStreak, curReadyAttObjCount32, rec.lastObservedReadyAttObjCount);
                rec.lastObservedReadyFaceCount = curReadyFaceCount32;
                rec.lastObservedReadyAttObjCount = curReadyAttObjCount32;
                rec.lastObservedIncompleteMesh =
                    (pendingUnloadedAttCount > 0u) || (unreadyAttFaceCount > 0u) || pendingAttachmentData;
                if (attObjCount > maxAvAttObjs) maxAvAttObjs = attObjCount;
                side.lastAttObjCount = static_cast<U32>(std::min<std::uint64_t>(attObjCount, 0xFFFFFFFFULL));
                side.lastAttObjCountKnown = true;
                if (avatarProfile || trackPolicySubTimers)
                {
                    const auto appDurNow = ClubClock::now() - tAppearanceRefresh;
                    if (avatarProfile) avatarProfile->appearanceRefreshTime += appDurNow;
                    if (trackPolicySubTimers) policyAppDur += appDurNow;
                }
                }
            }
            if (appHash == 0u) appHash = 1u;
            if (rec.lastAppearanceHash != 0u && rec.lastAppearanceHash != appHash)
            {
                ++rec.desiredEpoch;
                if (rec.desiredEpoch == 0u) rec.desiredEpoch = 1u;
                rec.incompleteMeshRebakeStreak = 0u;
            }
            rec.lastAppearanceHash = appHash;

            if (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots)
            {
                sCrowdImpostorTracker.touchSlot(rec.activeSlot, dec.uuidLo, dec.uuidHi, frameNum);
            }
            if (rec.pendingSlot < kFiredodoAvatarImpostorMaxSlots)
            {
                sCrowdImpostorTracker.touchSlot(rec.pendingSlot, dec.uuidLo, dec.uuidHi, frameNum);
            }

            // Promote completed pending GPU bake slot -> activeSlot seamlessly, rejecting stale mode bakes!
            std::uint32_t pendingValidEpoch = 0u;
            bool pendingBakedIsJelly = false;
            bool pendingBakedIncompleteTex = false;
            bool pendingBakedIncompleteMesh = false;
            if (rec.pendingSlot < kFiredodoAvatarImpostorMaxSlots &&
                rec.pendingEpoch != 0u &&
                firedodoQueryD3D12AvatarImpostorSlotState(
                    rec.pendingSlot,
                    &pendingValidEpoch,
                    &pendingBakedIsJelly,
                    &pendingBakedIncompleteTex,
                    &pendingBakedIncompleteMesh) &&
                pendingValidEpoch == rec.pendingEpoch)
            {
                const U32 simAttCount = dec.avatarp ? static_cast<U32>(dec.avatarp->mSimAttachments.size()) : 0u;
                const bool hasDressedOutfitOrNoSimAtt =
                    (side.lastAttObjCountKnown && side.lastAttObjCount > 0u) || (simAttCount == 0u);
                const U32 firstBakeWaitedFrames =
                    (side.firstBakeWaitingSince != 0u && frameNum >= side.firstBakeWaitingSince)
                        ? (frameNum - side.firstBakeWaitingSince)
                        : 0u;
                const bool publishProvisionalFirstTile =
                    firedodo_d3d12_hybrid_impostor::shouldPublishProvisionalFirstImpostor(
                        !gHeadlessClient,
                        hybridCfg.provisionalFirstImpostorEnabled,
                        dec.isJellyDoll,
                        rec.activeEpoch,
                        rec.pendingEpoch,
                        rec.desiredEpoch,
                        pendingBakedIncompleteTex,
                        pendingBakedIncompleteMesh,
                        hasDressedOutfitOrNoSimAtt,
                        firstBakeWaitedFrames,
                        rec.incompleteMeshRebakeStreak);
                if (!dec.isJellyDoll && rec.activeEpoch == 0u && !publishProvisionalFirstTile)
                {
                    const U32 reject = (pendingBakedIsJelly ? 1u : 0u) | (pendingBakedIncompleteTex ? 2u : 0u) |
                        (pendingBakedIncompleteMesh ? 4u : 0u) | (rec.pendingEpoch != rec.desiredEpoch ? 8u : 0u);
                    if (reject && (reject != side.lastGpuReject || frameNum - side.lastGpuRejectFrame >= 600u))
                    {
                        side.lastGpuReject = reject;
                        side.lastGpuRejectFrame = frameNum;
                        LL_INFOS("Firedodo") << "D3D12AvatarFirstBakeGPUReject frame=" << frameNum
                            << " avatar=" << dec.avLocalId << " slot=" << rec.pendingSlot << " epoch=" << rec.pendingEpoch
                            << " mode=" << pendingBakedIsJelly << " textures=" << pendingBakedIncompleteTex
                            << " geometry=" << pendingBakedIncompleteMesh << " desiredEpoch=" << rec.desiredEpoch << LL_ENDL;
                    }
                }
                if (pendingBakedIsJelly != dec.isJellyDoll)
                {
                    sFas17SceneTelemetry.staleModeImpostorRejectsTotal.fetch_add(1u, std::memory_order_relaxed);
                    sCrowdImpostorTracker.releaseSlot(rec.pendingSlot);
                    rec.pendingSlot = 0xFFFFFFFFu;
                    rec.pendingEpoch = 0u;
                    rec.hasPendingBakeCameraBasis = false;
                    rec.pendingBakeWasCameraAngleOnly = false;
                }
                else
                {
                    // The renderer can discover unavailable geometry or texture slots after harvest.
                    rec.incompleteTexRebakeStreak = pendingBakedIncompleteTex
                        ? rec.incompleteTexRebakeStreak + 1u : 0u;
                    rec.incompleteMeshRebakeStreak = pendingBakedIncompleteMesh
                        ? rec.incompleteMeshRebakeStreak + 1u : 0u;
                    bool publishProvisionalAngleTile = false;
                    if (!dec.isJellyDoll && (pendingBakedIncompleteTex || pendingBakedIncompleteMesh) &&
                        !publishProvisionalFirstTile &&
                        rec.pendingBakeWasCameraAngleOnly &&
                        rec.activeEpoch != 0u &&
                        !gHeadlessClient)
                    {
                        std::uint32_t curActEpoch = 0u;
                        bool curActJelly = false;
                        bool curActIncTex = false;
                        bool curActIncMesh = false;
                        const bool curActOk = (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots) &&
                            firedodoQueryD3D12AvatarImpostorSlotState(
                                rec.activeSlot, &curActEpoch, &curActJelly, &curActIncTex, &curActIncMesh) &&
                            (curActEpoch == rec.activeEpoch);
                        const float pendingAngleDot = rec.hasPendingBakeCameraBasis
                            ? (rec.lastBakeCamDir[0] * rec.pendingBakeCamDir[0] +
                               rec.lastBakeCamDir[1] * rec.pendingBakeCamDir[1] +
                               rec.lastBakeCamDir[2] * rec.pendingBakeCamDir[2])
                            : 0.0f;
                        const float pendingElevDelta = rec.hasPendingBakeCameraBasis
                            ? (rec.pendingBakeCamDir[2] - rec.lastBakeCamDir[2])
                            : 0.0f;
                        publishProvisionalAngleTile =
                            firedodo_d3d12_avatar_impostor::shouldAcceptProvisionalAngleRebakeTile(
                                !gHeadlessClient,
                                dec.isJellyDoll,
                                rec.activeEpoch,
                                rec.pendingEpoch,
                                rec.desiredEpoch,
                                rec.pendingBakeWasCameraAngleOnly,
                                pendingBakedIncompleteTex,
                                pendingBakedIncompleteMesh,
                                curActOk ? curActIncMesh : false,
                                rec.hasBakeCameraBasis,
                                pendingAngleDot,
                                pendingElevDelta,
                                rec.pendingBakeDrawCount,
                                rec.activeBakeDrawCount,
                                !gHeadlessClient);
                    }
                    if (!dec.isJellyDoll && (pendingBakedIncompleteTex || pendingBakedIncompleteMesh) &&
                        !publishProvisionalFirstTile &&
                        !publishProvisionalAngleTile)
                    {
                        // A partial tile cannot represent the outfit in strict mode or when a complete
                        // tile is already active. Leave the previous tile or 3D representation in place,
                        // and preserve rec.lastBakeCamDir pointing at the STILL-ACTIVE tile's angle!
                        if (rec.pendingBakeWasCameraAngleOnly)
                        {
                            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesGpuRejected.fetch_add(
                                1u, std::memory_order_relaxed);
                            if (!gHeadlessClient)
                            {
                                // Evicted VRAM textures or transient face VBOs recover within a few frames;
                                // do not trap an active orbit target in 30-60 frame streak backoff.
                                rec.incompleteTexRebakeStreak = std::min<U32>(rec.incompleteTexRebakeStreak, 1u);
                                rec.incompleteMeshRebakeStreak = std::min<U32>(rec.incompleteMeshRebakeStreak, 1u);
                                static thread_local U32 sLastAngleRejLogFrame = 0u;
                                if (sLastAngleRejLogFrame == 0u || frameNum < sLastAngleRejLogFrame ||
                                    (frameNum - sLastAngleRejLogFrame) >= 30u)
                                {
                                    sLastAngleRejLogFrame = frameNum;
                                    const float rejDot = rec.hasPendingBakeCameraBasis
                                        ? std::clamp(
                                              rec.lastBakeCamDir[0] * rec.pendingBakeCamDir[0] +
                                                  rec.lastBakeCamDir[1] * rec.pendingBakeCamDir[1] +
                                                  rec.lastBakeCamDir[2] * rec.pendingBakeCamDir[2],
                                              -1.0f, 1.0f)
                                        : 1.0f;
                                    const float rejDeg = std::acos(rejDot) * 57.2957795f;
                                    LL_INFOS("Firedodo")
                                        << "[D3D12ImpostorAngle] frame=" << frameNum
                                        << " avatar=" << dec.avLocalId
                                        << " dist=" << dec.distMeters
                                        << " att=" << side.lastAttObjCount
                                        << " bodyOnly=" << (side.activeTileBodyOnly ? 1 : 0)
                                        << " deg=" << rejDeg
                                        << " slot=" << rec.activeSlot << "->" << rec.pendingSlot
                                        << " draws=" << rec.pendingBakeDrawCount << "/" << rec.activeBakeDrawCount
                                        << " tex=" << (pendingBakedIncompleteTex ? 1 : 0)
                                        << " geom=" << (pendingBakedIncompleteMesh ? 1 : 0)
                                        << " outcome=gpu_reject" << LL_ENDL;
                                }
                            }
                        }
                        rec.rejectedIncompleteEpoch = rec.pendingEpoch;
                        rec.rejectedIncompleteTextures = pendingBakedIncompleteTex;
                        rec.rejectedIncompleteMesh = pendingBakedIncompleteMesh;
                        sCrowdImpostorTracker.releaseSlot(rec.pendingSlot);
                    }
                    else if (rec.pendingEpoch != rec.desiredEpoch)
                    {
                        // The outfit changed between harvesting this bake and its GPU completion.
                        sCrowdImpostorTracker.releaseSlot(rec.pendingSlot);
                    }
                    else
                    {
                        if (publishProvisionalFirstTile)
                        {
                            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.provisionalFirstTilesPublished.fetch_add(
                                1u, std::memory_order_relaxed);
                        }
                        if (rec.pendingBakeWasCameraAngleOnly)
                        {
                            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesPromoted.fetch_add(
                                1u, std::memory_order_relaxed);
                            if (publishProvisionalAngleTile)
                            {
                                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesProvPromoted.fetch_add(
                                    1u, std::memory_order_relaxed);
                            }
                            if (!gHeadlessClient)
                            {
                                static thread_local U32 sLastAnglePromLogFrame = 0u;
                                const bool dressedProm = !side.activeTileBodyOnly && side.lastAttObjCount > 0u;
                                const U32 promLogInterval = dressedProm ? 15u : 60u;
                                if (sLastAnglePromLogFrame == 0u || frameNum < sLastAnglePromLogFrame ||
                                    (frameNum - sLastAnglePromLogFrame) >= promLogInterval)
                                {
                                    sLastAnglePromLogFrame = frameNum;
                                    const float promDot = rec.hasPendingBakeCameraBasis
                                        ? std::clamp(
                                              rec.lastBakeCamDir[0] * rec.pendingBakeCamDir[0] +
                                                  rec.lastBakeCamDir[1] * rec.pendingBakeCamDir[1] +
                                                  rec.lastBakeCamDir[2] * rec.pendingBakeCamDir[2],
                                              -1.0f, 1.0f)
                                        : 1.0f;
                                    const float promDeg = std::acos(promDot) * 57.2957795f;
                                    LL_INFOS("Firedodo")
                                        << "[D3D12ImpostorAngle] frame=" << frameNum
                                        << " avatar=" << dec.avLocalId
                                        << " dist=" << dec.distMeters
                                        << " att=" << side.lastAttObjCount
                                        << " bodyOnly=" << (side.activeTileBodyOnly ? 1 : 0)
                                        << " deg=" << promDeg
                                        << " slot=" << rec.activeSlot << "->" << rec.pendingSlot
                                        << " draws=" << rec.pendingBakeDrawCount
                                        << " prov=" << (publishProvisionalAngleTile ? 1 : 0)
                                        << " tex=" << (pendingBakedIncompleteTex ? 1 : 0)
                                        << " geom=" << (pendingBakedIncompleteMesh ? 1 : 0)
                                        << " outcome=promoted" << LL_ENDL;
                                }
                            }
                        }
                        if (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots && rec.activeSlot != rec.pendingSlot)
                        {
                            sCrowdImpostorTracker.releaseSlot(rec.activeSlot);
                        }
                        side.activeTileBodyOnly =
                            !dec.isJellyDoll && side.lastAttObjCountKnown && side.lastAttObjCount == 0u &&
                            dec.avatarp != nullptr && !avatarHasWorldAttachmentObject(*dec.avatarp);
                        if (!dec.isJellyDoll && rec.activeEpoch == 0u)
                        {
                            LL_INFOS("Firedodo") << "D3D12AvatarFirstTile frame=" << frameNum
                                << " avatar=" << dec.avLocalId << " distance=" << dec.distMeters
                                << " slot=" << rec.pendingSlot << " epoch=" << rec.pendingEpoch
                                << " attObjs=" << side.lastAttObjCount
                                << " simAtt=" << simAttCount
                                << " bodyOnly=" << side.activeTileBodyOnly
                                << (publishProvisionalFirstTile ? " provisional=1" : "") << LL_ENDL;
                            if (dec.avatarp) releaseFirstBakeFocusAvatar(dec.avatarp->getID(), frameNum, "first-tile");
                        }
                        rec.activeSlot = rec.pendingSlot;
                        rec.activeEpoch = rec.pendingEpoch;
                        rec.activeBounds = rec.pendingBounds;
                        if (rec.pendingBakeDrawCount > 0u)
                        {
                            rec.activeBakeDrawCount = rec.pendingBakeDrawCount;
                        }
                        if (rec.hasPendingBakeCameraBasis)
                        {
                            rec.lastBakeCamDir = rec.pendingBakeCamDir;
                            rec.lastBakeCamUp = rec.pendingBakeCamUp;
                            rec.lastBakeDist = rec.pendingBakeDist;
                            rec.lastBakePoseHash = rec.pendingBakePoseHash;
                            rec.hasBakeCameraBasis = true;
                        }
                        rec.rejectedIncompleteEpoch = 0u;
                        rec.rejectedIncompleteTextures = false;
                        rec.rejectedIncompleteMesh = false;
                        side.coldPrepCursor = 0u;
                        side.coldPrepActive = false;
                        side.coldPrepComplete = false;
                        clearFirstBakeStagedPacket(dec.uuidLo, dec.uuidHi);
                    }
                    rec.pendingSlot = 0xFFFFFFFFu;
                    rec.pendingEpoch = 0u;
                    rec.hasPendingBakeCameraBasis = false;
                    rec.pendingBakeWasCameraAngleOnly = false;
                }
            }

            std::uint32_t activeValidEpoch = 0u;
            bool activeBakedIsJelly = false;
            bool activeBakedHadIncompleteTex = false;
            bool activeBakedHadIncompleteMesh = false;
            bool hasValidGpu = false;
            if (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots && rec.activeEpoch != 0u)
            {
                const bool slotOk = firedodoQueryD3D12AvatarImpostorSlotState(
                    rec.activeSlot,
                    &activeValidEpoch,
                    &activeBakedIsJelly,
                    &activeBakedHadIncompleteTex,
                    &activeBakedHadIncompleteMesh);
                if (slotOk && activeValidEpoch == rec.activeEpoch)
                {
                    if (activeBakedIsJelly != dec.isJellyDoll)
                    {
                        // NEVER reuse an AOA_NORMAL bake for a JellyDoll or vice versa!
                        sFas17SceneTelemetry.staleModeImpostorRejectsTotal.fetch_add(1u, std::memory_order_relaxed);
                        sCrowdImpostorTracker.releaseSlot(rec.activeSlot);
                        rec.activeSlot = 0xFFFFFFFFu;
                        rec.activeEpoch = 0u;
                        rec.hasBakeCameraBasis = false;
                        side.activeTileBodyOnly = false;
                        hasValidGpu = false;
                    }
                    else if (side.activeTileBodyOnly && !dec.isJellyDoll && dec.avatarp != nullptr &&
                             avatarHasWorldAttachmentObject(*dec.avatarp))
                    {
                        // Round 22: the tile shows a bare system body but the outfit has since
                        // arrived. Drop it so the avatar shows its loading marker or 3D outfit
                        // instead of a stuck Linden body until the replacement bake publishes.
                        LL_INFOS("Firedodo") << "D3D12AvatarBodyOnlyTileDropped frame=" << frameNum
                            << " avatar=" << dec.avLocalId << " distance=" << dec.distMeters
                            << " slot=" << rec.activeSlot << " epoch=" << rec.activeEpoch
                            << " attObjs=" << side.lastAttObjCount << LL_ENDL;
                        sCrowdImpostorTracker.releaseSlot(rec.activeSlot);
                        rec.activeSlot = 0xFFFFFFFFu;
                        rec.activeEpoch = 0u;
                        rec.hasBakeCameraBasis = false;
                        side.activeTileBodyOnly = false;
                        hasValidGpu = false;
                    }
                    else
                    {
                        const bool allowProvisionalActive =
                            firedodo_d3d12_hybrid_impostor::allowProvisionalActiveImpostorTile(
                                !gHeadlessClient,
                                hybridCfg.provisionalFirstImpostorEnabled,
                                dec.isJellyDoll,
                                activeBakedHadIncompleteTex,
                                activeBakedHadIncompleteMesh);
                        hasValidGpu = dec.isJellyDoll ||
                            (!activeBakedHadIncompleteTex && !activeBakedHadIncompleteMesh) ||
                            allowProvisionalActive;
                        if (activeBakedHadIncompleteMesh)
                        {
                            ++incompleteMeshSlotCountThisFrame;
                        }
                    }
                }
            }
            const bool waitingForCompleteReplacement =
                !dec.isJellyDoll && rec.rejectedIncompleteEpoch != 0u &&
                rec.rejectedIncompleteEpoch == rec.desiredEpoch;
            dec.hasActiveCompleteImpostor =
                hasValidGpu &&
                !activeBakedHadIncompleteMesh &&
                !activeBakedHadIncompleteTex;
            const auto tRez0 = policySubNow();
            dec.hasCompleteReadyImpostor =
                hasValidGpu &&
                !activeBakedHadIncompleteMesh &&
                !activeBakedHadIncompleteTex &&
                !rec.lastObservedIncompleteMesh &&
                !rec.lastObservedUnreadyTextures &&
                rec.rejectedIncompleteEpoch == 0u &&
                hasRezzedAppearance(*avatarp, true, &Step2aAvatarSample::policyRezQueries,
                                    &Step2aAvatarSample::policyRezTime, &rec, dec.overallAppearance);
            if (trackPolicySubTimers) policyRezDur += ClubClock::now() - tRez0;

            const bool friendExempt =
                (complexityRenderMode > LLVOAvatar::AV_RENDER_LIMIT_BY_COMPLEXITY) &&
                avatarp->isBuddy();
            const char* forcedReason = forcedImpostorReason(dec);
            bool wantImpostor = false;
            if (forcedReason)
            {
                wantImpostor = true;
            }
            else if (friendExempt)
            {
                wantImpostor = false;
            }
            else if (!dec.culledOffFrustum)
            {
                if (dec.selfProximityFloorExempt)
                {
                    // Core <= 4.5 m enters 3D immediately. In the 4.5-8 m outer ring, enforce a short
                    // dwell after a recent 3D->impostor demotion so rank/budget jitter cannot ping-pong.
                    const bool outerNearRecentDemoteHold =
                        dec.rankDistSq > kCoreSelfProximityFloorDistSq &&
                        rec.wasImpostorMode &&
                        rec.hasImpostorModeHistory &&
                        dec.hasActiveCompleteImpostor &&
                        frameNum >= rec.lastImpostorModeChangeFrame &&
                        (frameNum - rec.lastImpostorModeChangeFrame) < 45u;
                    wantImpostor = outerNearRecentDemoteHold || (dec.defer3DReentryOneFrame && dec.hasActiveCompleteImpostor);
                }
                else if (!limitNonImpostors)
                {
                    // RenderAvatarMaxNonImpostors == 0 or >= 66 (without AutoTune dist): impostors OFF for AOA_NORMAL avatars.
                    wantImpostor = false;
                }
                else if (side.lastProtected3DFrame != 0u && frameNum - side.lastProtected3DFrame == 1u &&
                         dec.crowdRank >= effectiveMaxNonImpostors &&
                         dec.rankDistSq > kNear3DExitMeters * kNear3DExitMeters)
                {
                    // This owner already crossed the spatial release margin. Applying a second
                    // rank margin can keep the first overflow seat in 3D indefinitely.
                    wantImpostor = true;
                }
                else
                {
                    // Outside the protected neighborhood, use normal crowd-rank hysteresis.
                    const float rankDistMeters = std::sqrt(std::max(0.0f, dec.rankDistSq));
                    const float cutoffBoundaryDistMeters = rec.wasImpostorMode
                        ? demoteBoundaryDistMeters
                        : promoteBoundaryDistMeters;
                    firedodo_d3d12_avatar_impostor::CrowdImpostorHysteresisInput hystIn;
                    hystIn.crowdRank = dec.crowdRank;
                    hystIn.effectiveMaxNonImpostors = effectiveMaxNonImpostors;
                    hystIn.rankDistMeters = rankDistMeters;
                    hystIn.cutoffBoundaryDistMeters = cutoffBoundaryDistMeters;
                    hystIn.wasImpostorMode = rec.wasImpostorMode;
                    hystIn.hasModeHistory = rec.hasImpostorModeHistory;
                    hystIn.frameNum = frameNum;
                    hystIn.lastModeChangeFrame = rec.lastImpostorModeChangeFrame;
                    hystIn.defer3DReentryOneFrame = dec.defer3DReentryOneFrame;
                    wantImpostor =
                        firedodo_d3d12_avatar_impostor::evaluateCrowdImpostorHysteresis(hystIn).wantImpostor;
                    // Damp transient pan/zoom promotion spikes for complete distant impostors.
                    if (rec.wasImpostorMode &&
                        !wantImpostor &&
                        dec.hasActiveCompleteImpostor &&
                        sCrowdCamSteadyFrames < 8u &&
                        dec.distSq > kNearCrowdDistanceSq)
                    {
                        wantImpostor = true;
                    }
                    // Round 51: Hybrid mode enforces a hard distance floor (default 20 m, 2 m hysteresis)
                    // so nearby avatars and zoomed-in targets stay in full 3D with Generated LODs.
                    if (hybridDistantImpostorsActive && wantImpostor)
                    {
                        const float hybridNearDistMeters = std::min(dec.distMeters, rankDistMeters);
                        if (firedodo_d3d12_hybrid_impostor::hybridDistanceProtects3D(
                                hybridNearDistMeters,
                                rec.wasImpostorMode,
                                dec.crowdRank,
                                hybridDecision.maxNearProtected3D,
                                hybridDecision.minDistMeters))
                        {
                            wantImpostor = false;
                        }
                    }
                }
            }
            else
            {
                wantImpostor = rec.wasImpostorMode;
            }
            // Round 24: a near owner drawn in 3D does not leave 3D on a rank change until it has a
            // complete impostor and has stayed past the limit (see nearDemoteHoldKeeps3D).
            bool nearDemoteHeld = false;
            if (!forcedReason && !friendExempt && limitNonImpostors && !dec.culledOffFrustum &&
                wantImpostor && rec.hasImpostorModeHistory && !rec.wasImpostorMode)
            {
                if (side.nearDemoteSince == 0u)
                {
                    side.nearDemoteSince = frameNum;
                    side.nearDemoteSinceSec = curSceneElapsedSec;
                }
                NearDemoteHoldInput hold{};
                hold.nearMeters = std::sqrt(std::max(0.0f, std::min(dec.distSq, dec.rankDistSq)));
                hold.crowdRank = dec.crowdRank;
                hold.rankLimit = effectiveMaxNonImpostors;
                hold.drawn3DLastFrame = hadMainAvatarDrawsLastFrame(dec, frameNum);
                // In Animated Proxy mode, 2D impostors are never baked; keep the 3 s / 30-frame
                // anti-oscillation dwell intact while removing the impossible 2D-impostor gate.
                // Once released, proxy routing holds full 3D seamlessly until hasReadyProxy is true.
                hold.hasCompleteImpostor = animatedProxyModeOn ? true : dec.hasActiveCompleteImpostor;
                hold.heldFrames = frameNum - side.nearDemoteSince;
                hold.heldSec = curSceneElapsedSec - side.nearDemoteSinceSec;
                if (nearDemoteHoldKeeps3D(hold))
                {
                    wantImpostor = false;
                    nearDemoteHeld = true;
                    ++nearDemoteHeldThisFrame;
                    lastNearDemoteHoldAvatar = dec.avLocalId;
                }
                else if (hold.heldFrames > 0u)
                {
                    ++nearDemoteReleasedThisFrame;
                }
            }
            if (!nearDemoteHeld)
            {
                side.nearDemoteSince = 0u;
            }
            dec.resume3D = rec.wasImpostorMode && !wantImpostor;
            // Detail/geometry repair on an avatar already selected for 3D shares the
            // wake budget with promotions, but does not start an impostor transition.
            if (!dec.resume3D && !wantImpostor && !dec.culledOffFrustum &&
                (dec.selfProximityFloorExempt || dec.distSq <= (18.0f * 18.0f)) &&
                dec.avLocalId != 0u)
            {
                const bool checkDue = side.lastNearRepairCheckFrame == 0u || frameNum < side.lastNearRepairCheckFrame ||
                    frameNum - side.lastNearRepairCheckFrame >= kNearRepairWakeIntervalFrames;
                if (checkDue || attOrBakedSigChanged || side.recheckMissingNearPart)
                {
                    // Round 25: the flagged parts decide the wake (nearRepairWakeDue).
                    NearRepairFlags repairFlags;
                    NearRepairPart firstPart;
                    bool missingShownPart = false;
                    const auto inspectAttachment = [&](LLViewerObject* obj, S32 attachmentPoint) {
                        if (!obj || obj->isDead() || obj->isHUDAttachment() || obj->getPCode() != LL_PCODE_VOLUME) return;
                        const LLVOVolume* v = fastAsVolume(obj);
                        const LLDrawable* d = obj->mDrawable.get();
                        if (!v || !v->isMesh() || !d || d->isDead() || d->isState(LLDrawable::FORCE_INVISIBLE)) return;
                        const bool meshLoaded = v->getVolume() && v->getVolume()->isMeshAssetLoaded();
                        // Round 26: hidden faces never get a vertex buffer (classifyNearRepairPart).
                        NearRepairFaceCounts faces;
                        if (meshLoaded)
                        {
                            const auto& faceList = d->getFaces();
                            for (S32 fi = 0; fi < static_cast<S32>(faceList.size()); ++fi)
                            {
                                const LLFace* face = faceList[fi];
                                if (!face || !face->hasGeometry()) continue;
                                ++faces.withGeometry;
                                if (face->getVertexBuffer()) continue;
                                if (isAttachmentFaceIntentionallyHidden(obj, face, fi)) ++faces.hidden;
                                else ++faces.withoutVb;
                            }
                        }
                        if (faces.hidden > 0u && faces.withoutVb == 0u) ++sNearRepairStats.hiddenParts;
                        const NearRepairKind kind = classifyNearRepairPart(
                            meshLoaded, faces, v->getLOD(), !v->getSkinInfo() && !v->isSkinInfoUnavaliable());
                        if (kind == NearRepairKind::None) return;
                        const U32 localId = obj->getLocalID();
                        addNearRepairPart(repairFlags, localId, kind);
                        const bool missingGeometry = isMissingGeometryNearRepairKind(kind);
                        if (missingGeometry && wasMainAvatarPartDrawn(dec, frameNum, localId)) missingShownPart = true;
                        if (firstPart.localId == 0u || (missingGeometry && !isMissingGeometryNearRepairKind(firstPart.kind)))
                        {
                            firstPart = NearRepairPart{localId, kind, attachmentPoint, faces.withoutVb, faces.withGeometry,
                                                       v->getLOD(), faces.hidden};
                        }
                    };
                    for (const auto& attPair : avatarp->mAttachmentPoints)
                    {
                        const LLViewerJointAttachment* attPt = attPair.second;
                        if (!attPt || attPt->getIsHUDAttachment()) continue;
                        for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                        {
                            if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                            inspectAttachment(attRoot.get(), attPair.first);
                            if (missingShownPart) break;
                            std::size_t chSeen = 0u;
                            for (const LLPointer<LLViewerObject>& child : attRoot->getChildren())
                            {
                                if (chSeen++ >= 64u) break;
                                inspectAttachment(child.get(), attPair.first);
                                if (missingShownPart) break;
                            }
                            if (missingShownPart) break;
                        }
                        if (missingShownPart) break;
                    }
                    if (checkDue) side.lastNearRepairCheckFrame = frameNum;
                    side.recheckMissingNearPart = missingShownPart;
                    if (missingShownPart) noteIncompleteMainAvatar(dec.avLocalId, frameNum);
                    noteNearRepairCheck(side.nearRepair, repairFlags, frameNum);
                    const U32 sinceRepairWake =
                        (side.lastNearRepairWakeFrame == 0u || frameNum < side.lastNearRepairWakeFrame)
                            ? 0xFFFFFFFFu
                            : frameNum - side.lastNearRepairWakeFrame;
                    if (nearRepairWakeDue(repairFlags, side.nearRepair, sinceRepairWake))
                    {
                        side.nearRepairPending = repairFlags;
                        side.nearRepairPendingPart = firstPart;
                        side.nearRepairPendingFrame = frameNum;
                        sWakeResumeIndices.push_back(di);
                    }
                    else if (repairFlags.missingParts > 0u && sinceRepairWake >= kNearRepairWakeIntervalFrames)
                    {
                        ++sNearRepairStats.backoffSkips;
                    }
                    else if (repairFlags.missingParts == 0u && repairFlags.softParts > 0u)
                    {
                        ++sNearRepairStats.softSkips;
                    }
                }
            }
            // R107/R118 (BUG-03): Always mark nearby non-impostor avatars Near3D even when
            // RenderAvatarMaxNonImpostors == 0 (!limitNonImpostors) and extend source-LOD protection
            // out to 12 m (kSourceLodNearDistMeters) so body, tight clothing (jeans), and hair stay
            // uniformly on Creator LOD 3 instead of mixing Creator LOD 2 over LOD 3 in clubs.
            constexpr float kSourceLodNearDistSq =
                firedodo_d3d12_avatar_generated_lod::kSourceLodNearDistMeters *
                firedodo_d3d12_avatar_generated_lod::kSourceLodNearDistMeters;
            if (!wantImpostor && !dec.culledOffFrustum && !avatarp->isControlAvatar() &&
                (dec.selfProximityFloorExempt || dec.rankDistSq <= kSourceLodNearDistSq))
            {
                const bool wasNearForSourceLod =
                    firedodo_d3d12_avatar_generated_lod::nearForSourceLod(avatarp->framesSinceD3D12Near3D());
                if (dec.selfProximityFloorExempt) side.lastProtected3DFrame = frameNum;
                if (avatarProfile) ++avatarProfile->near3DSelections;
                avatarp->noteD3D12Near3D();
                if (!avatarp->isSelf())
                {
                    // Paket C: Do not limit Creator LOD 2->3 upgrade to the one-shot !wasNearForSourceLod
                    // transition. Late-arriving SL attachments (e.g. roots=0 -> 25 while already within
                    // 12 m) or meshes still downloading on first entry would otherwise stay stuck on
                    // Creator LOD 1/2 forever because framesSinceD3D12Near3D() stays within 900f dwell.
                    const bool firstNearTransition = !wasNearForSourceLod;
                    const bool closePeriodicCheck =
                        dec.distSq <= (10.0f * 10.0f) &&
                        (((frameNum + dec.avLocalId) & 7u) == 0u);
                    const U32 upgradeCooldown = attOrBakedSigChanged ? 30u : (firstNearTransition ? 180u : 120u);
                    const bool upgradeDue =
                        side.lastCoarseLodUpgradeFrame == 0u ||
                        frameNum < side.lastCoarseLodUpgradeFrame ||
                        (frameNum - side.lastCoarseLodUpgradeFrame) >= upgradeCooldown;
                    if ((side.pendingCoarseLodUpgrade || firstNearTransition || attOrBakedSigChanged || closePeriodicCheck) &&
                        upgradeDue)
                    {
                        if (frameNearCoarseLodUpgrades < kMaxNearCoarseLodUpgradesPerFrame)
                        {
                            side.lastCoarseLodUpgradeFrame = frameNum;
                            side.pendingCoarseLodUpgrade = false;
                            ++frameNearCoarseLodUpgrades;
                            // Upgrade ONLY rigged mesh attachments currently below Creator LOD 3
                            // (avoids unconditionally rebuilding LOD 3 VBOs and bloating CpuVBOPool).
                            avatarp->upgradeNearD3D12CoarseRiggedAttachments(dec.distMeters);
                        }
                        else
                        {
                            // Paket D: Spread simultaneous near-avatar LOD 2->3 upgrades across frames
                            // so walking into a cluster does not spike main-thread geometry rebuilds.
                            side.pendingCoarseLodUpgrade = true;
                        }
                    }
                }
                if (dec.selfProximityFloorExempt || dec.rankDistSq <= kNearCrowdDistanceSq)
                {
                    dec.throttleFrames = 1u;
                }
            }
            else if (!wantImpostor && !dec.culledOffFrustum && avatarp->isControlAvatar())
            {
                LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(avatarp);
                LLVOAvatar* ctrlOwner = ctrlAv ? ctrlAv->getAttachedAvatar() : nullptr;
                const bool nearAnimesh =
                    (ctrlOwner && (ctrlOwner->isSelf() || ctrlOwner->isD3D12Near3D())) ||
                    dec.distSq <= kSourceLodNearDistSq;
                if (nearAnimesh && frameNearCoarseLodUpgrades < kMaxNearCoarseLodUpgradesPerFrame)
                {
                    const U32 upgradeCooldown = attOrBakedSigChanged ? 30u : 120u;
                    const bool upgradeDue =
                        side.lastCoarseLodUpgradeFrame == 0u ||
                        frameNum < side.lastCoarseLodUpgradeFrame ||
                        (frameNum - side.lastCoarseLodUpgradeFrame) >= upgradeCooldown;
                    if (upgradeDue)
                    {
                        side.lastCoarseLodUpgradeFrame = frameNum;
                        ++frameNearCoarseLodUpgrades;
                        avatarp->upgradeNearD3D12CoarseRiggedAttachments(dec.distMeters);
                    }
                }
            }
            if (!rec.hasImpostorModeHistory || rec.wasImpostorMode != wantImpostor)
            {
                rec.lastImpostorModeChangeFrame = frameNum;
                rec.hasImpostorModeHistory = true;
            }
            rec.wasImpostorMode = wantImpostor;
            rec.wasJellyDoll = dec.isJellyDoll;
            dec.wantAnimatedProxyCandidate = wantImpostor;
            if (!wantImpostor || hasValidGpu || dec.culledOffFrustum) side.firstBakeWaitingSince = 0u;
            const auto tAsync0 = policySubNow();
            if (wantImpostor)
            {
                if (hasValidGpu || dec.isJellyDoll || dec.culledOffFrustum)
                {
                    rec.hasAsyncTransitionHoldStart = false;
                    rec.asyncTransitionHoldStartFrame = 0u;
                    if (asyncRiggedPackAllowedForRemote && dec.avLocalId != 0u)
                    {
                        firedodo_rigged_async_pack::RiggedAsyncPacker::instance().cancelAvatarTransition(dec.avLocalId);
                    }
                }
            }
            else if (asyncRiggedPackAllowedForRemote && dec.avLocalId != 0u)
            {
                auto& packerTr = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
                if (packerTr.isInImpostorTransition(dec.avLocalId, sRiggedBindArenaGeneration))
                {
                    if (!rec.hasAsyncTransitionHoldStart || frameNum < rec.asyncTransitionHoldStartFrame)
                    {
                        rec.hasAsyncTransitionHoldStart = true;
                        rec.asyncTransitionHoldStartFrame = frameNum;
                    }
                    else if ((frameNum - rec.asyncTransitionHoldStartFrame) >= 90u)
                    {
                        packerTr.cancelAvatarTransition(dec.avLocalId);
                        rec.hasAsyncTransitionHoldStart = false;
                        rec.asyncTransitionHoldStartFrame = 0u;
                    }
                }
                else
                {
                    rec.hasAsyncTransitionHoldStart = false;
                    rec.asyncTransitionHoldStartFrame = 0u;
                }
            }
            if (trackPolicySubTimers) policyAsyncDur += ClubClock::now() - tAsync0;

            const std::array<float, 3> curCenterWithOff = {
                curBasePos[0],
                curBasePos[1],
                curBasePos[2] + rec.activeBounds.centerOffsetZ};
            dec.renderCenterWorld = curCenterWithOff;
            if (rec.hasLastPos && !frameCameraTeleportCut32m)
            {
                const float jdx = curCenterWithOff[0] - rec.prevCenterWorld[0];
                const float jdy = curCenterWithOff[1] - rec.prevCenterWorld[1];
                const float jdz = curCenterWithOff[2] - rec.prevCenterWorld[2];
                const float jumpSq = jdx * jdx + jdy * jdy + jdz * jdz;
                dec.prevCenterWorld = (std::isfinite(jumpSq) && jumpSq <= (16.0f * 16.0f))
                    ? rec.prevCenterWorld
                    : curCenterWithOff;
            }
            else
            {
                dec.prevCenterWorld = curCenterWithOff;
            }
            rec.lastWorldPos = curBasePos;
            rec.prevCenterWorld = curCenterWithOff;
            rec.hasLastPos = true;

            dec.halfWidth = rec.activeBounds.halfWidth;
            dec.halfHeight = rec.activeBounds.halfHeight;

            // Knife-sharp SL-authentic transition (0 Bayer hole dithering, 0 vanishing before GPU slot is valid!):
            rec.smoothedFade01 = (hasValidGpu && wantImpostor) ? 1.0f : 0.0f;
            if (!hasValidGpu || !wantImpostor)
            {
                dec.hasValidGpuImpostor = hasValidGpu;
                const bool overflowWithoutHeldMesh =
                    wantImpostor &&
                    !hasValidGpu &&
                    !dec.isJellyDoll &&
                    limitNonImpostors &&
                    dec.crowdRank >= effectiveMaxNonImpostors &&
                    !hasPreviousMainAvatarMesh(dec, frameNum);
                // Round 23: an owner drawn in 3D last frame keeps its seat while its appearance hash
                // changes or its outfit is incomplete (no held mesh). Losing it left the owner out
                // until a cold admission (2-4 per frame, by rank) picked it again: 44 one-frame
                // dropouts on 14 avatars in the R22 Warehouse 21 run. A seated owner also stays out
                // of the main-scene-suppressing staged first bake and bakes on the direct path.
                // Round 24: only the kMaxMain3DSeats nearest owners past the limit that were drawn
                // in 3D last frame keep the seat (main3DSeatCutoff). In the R23 club run seats
                // cascaded up to 40 owners in 3D, which fed the rigged-arena and VRAM pressure.
                const bool main3DSeatCandidate =
                    overflowWithoutHeldMesh && hadMainAvatarDrawsLastFrame(dec, frameNum);
                const bool keepsMain3DSeat = main3DSeatCandidate && dec.crowdRank < main3DSeatCutoff;
                const bool isColdOverflowImpostor = overflowWithoutHeldMesh && !keepsMain3DSeat;
                const bool drawnLastFrameForHybrid = hadMainAvatarDrawsLastFrame(dec, frameNum);
                const bool trackKeep3DHold =
                    (hybridDistantImpostorsActive && overflowWithoutHeldMesh && drawnLastFrameForHybrid) ||
                    (!hybridDistantImpostorsActive && !generatedLodMode && !gHeadlessClient &&
                     hybridCfg.classicKeep3DWhileBakingEnabled && isColdOverflowImpostor && drawnLastFrameForHybrid);
                U32 hybridKeep3DHeldFrames = 0u;
                if (trackKeep3DHold)
                {
                    if (side.hybridKeep3DSinceFrame == 0u || frameNum < side.hybridKeep3DSinceFrame)
                    {
                        side.hybridKeep3DSinceFrame = frameNum;
                    }
                    hybridKeep3DHeldFrames = frameNum - side.hybridKeep3DSinceFrame;
                }
                else
                {
                    side.hybridKeep3DSinceFrame = 0u;
                }
                const bool hybridKeep3DUntilBaked =
                    firedodo_d3d12_hybrid_impostor::hybridShouldKeep3DUntilBaked(
                        hybridDistantImpostorsActive,
                        overflowWithoutHeldMesh,
                        drawnLastFrameForHybrid,
                        hybridKeep3DBakingThisFrame,
                        hybridKeep3DHeldFrames);
                if (hybridKeep3DUntilBaked)
                {
                    ++hybridKeep3DBakingThisFrame;
                }
                const bool classicKeep3DUntilBaked =
                    !hybridKeep3DUntilBaked &&
                    firedodo_d3d12_hybrid_impostor::classicShouldKeep3DUntilBaked(
                        !gHeadlessClient,
                        generatedLodMode,
                        isColdOverflowImpostor,
                        drawnLastFrameForHybrid,
                        classicKeep3DBakingThisFrame,
                        hybridKeep3DHeldFrames,
                        hybridCfg.classicKeep3DWhileBakingEnabled);
                if (classicKeep3DUntilBaked)
                {
                    ++classicKeep3DBakingThisFrame;
                }
                if (keepsMain3DSeat)
                {
                    ++main3DSeatsKeptThisFrame;
                    lastMain3DSeatAvatar = dec.avLocalId;
                }
                else if (main3DSeatCandidate)
                {
                    ++main3DSeatsCappedThisFrame;
                }
                if (wantImpostor && !hasValidGpu && !dec.isJellyDoll && !dec.culledOffFrustum)
                {
                    ++coldUnbakedImpostorNeededCount;
                }
                if (isColdOverflowImpostor)
                {
                    if (hybridKeep3DUntilBaked || classicKeep3DUntilBaked)
                    {
                        // Round 51 / Round 70: Keep already-visible 3D avatars drawn while their
                        // impostor bakes in the background so they never flash to a white loading crystal.
                        dec.suppress3DInMainView = false;
                        dec.emitImpostorBillboard = false;
                        dec.ditherCoverage3D = 255u;
                        dec.ditherCoverageImpostor = 0u;
                    }
                    else
                    {
                        // Cap cold overflow full-3D admissions to <= 3 nearest unbaked overflow avatars per frame below!
                        dec.suppress3DInMainView = true;
                        dec.emitImpostorBillboard = false;
                        dec.ditherCoverage3D = 0u;
                        dec.ditherCoverageImpostor = 0u;
                        if (!dec.culledOffFrustum)
                        {
                            sColdUnbakedOverflowDecIndices.push_back(static_cast<std::uint16_t>(di));
                        }
                    }
                }
                else
                {
                    // RC-JELLY-3: Suppress 3D main-view JellyDolls only when 2D impostor baking is active;
                    // in Animated Proxy mode (no 2D impostor baking), render JellyDolls directly as solid
                    // 3D silhouettes so complexity-capped/muted/non-friend avatars never vanish invisibly.
                    const bool suppressJelly3DFor2DBake = dec.isJellyDoll && !animatedProxyModeOn;
                    dec.suppress3DInMainView = suppressJelly3DFor2DBake;
                    dec.emitImpostorBillboard = false;
                    dec.ditherCoverage3D = suppressJelly3DFor2DBake ? 0u : 255u;
                    dec.ditherCoverageImpostor = 0u;
                }
            }
            else
            {
                const char* reason = forcedReason ? forcedReason :
                    dec.defer3DReentryOneFrame ? "promotion-upload-budget" : "crowd-rank";
                noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, reason);
                dec.hasValidGpuImpostor = true;
                dec.impostorAtlasSlot = rec.activeSlot;
                dec.impostorAtlasEpoch = rec.activeEpoch;
                dec.suppress3DInMainView = true;
                dec.emitImpostorBillboard = true;
                dec.ditherCoverage3D = 0u;
                dec.ditherCoverageImpostor = 255u;
                side.hybridKeep3DSinceFrame = 0u;
                if (hybridDistantImpostorsActive)
                {
                    ++hybridImpostorsEmittedThisFrame;
                }
            }

            // Round 138: Skip legacy 2D-impostor bake projection, poseHash sampling,
            // countAvatarReadyTextures() scans, and sBakeCandidateDecIndices scoring when
            // Animated Avatar Proxy mode is active (sBakeCandidateDecIndices is cleared below
            // and 2D impostor baking is completely inactive).
            if (!animatedProxyModeOn)
            {
            if (avatarProfile) ++avatarProfile->bakeProjections;
            const auto tBakeProjection = (avatarProfile || trackPolicySubTimers)
                ? ClubClock::now()
                : ClubClock::time_point{};
            // Compute current camera-to-avatar perspective basis & animation pose hash for SL-faithful 1-view rebaking.
            float curCamToAvDir[3] = {
                curCenterWithOff[0] - camOriginArr[0],
                curCenterWithOff[1] - camOriginArr[1],
                curCenterWithOff[2] - camOriginArr[2]};
            const float camToAvLenSq =
                curCamToAvDir[0] * curCamToAvDir[0] +
                curCamToAvDir[1] * curCamToAvDir[1] +
                curCamToAvDir[2] * curCamToAvDir[2];
            const float curCamToAvDist = (camToAvLenSq > 1e-8f && std::isfinite(camToAvLenSq))
                ? std::sqrt(camToAvLenSq)
                : std::max(dec.distMeters, 0.5f);
            if (camToAvLenSq > 1e-8f && std::isfinite(camToAvLenSq))
            {
                const float invLen = 1.0f / curCamToAvDist;
                curCamToAvDir[0] *= invLen;
                curCamToAvDir[1] *= invLen;
                curCamToAvDir[2] *= invLen;
            }
            else
            {
                curCamToAvDir[0] = camFwdArr[0];
                curCamToAvDir[1] = camFwdArr[1];
                curCamToAvDir[2] = camFwdArr[2];
            }

            U32 posePeriodFrames = static_cast<U32>(std::clamp(curCamToAvDist * 1.5f, 20.0f, 120.0f));
            if (limitNonImpostors && dec.crowdRank >= effectiveMaxNonImpostors)
            {
                posePeriodFrames = std::max<U32>(posePeriodFrames, 100u);
            }
            if (hybridDistantImpostorsActive && wantImpostor && hasValidGpu)
            {
                posePeriodFrames = std::max<U32>(
                    posePeriodFrames,
                    firedodo_d3d12_hybrid_impostor::kHybridSteadyPosePeriodFrames);
            }
            const bool avatarMovedOrTurned =
                (rec.stationaryFrames == 0u) ||
                !side.hasLastPoseYaw ||
                (std::fabs(dec.currYawRad - side.lastPoseYawRad) > 0.03f);
            cadenceIn.framesSinceLastBake = (frameNum >= rec.lastBakeFrame) ? (frameNum - rec.lastBakeFrame) : 0u;
            cadenceIn.posePeriodFrames = posePeriodFrames;
            cadenceIn.hasValidGpuImpostor = hasValidGpu;
            cadenceIn.hasCompleteSettledImpostor = dec.hasCompleteReadyImpostor && wantImpostor;
            cadenceIn.isNearOrActive3D = !wantImpostor || (dec.rankDistSq <= kNearCrowdDistanceSq);
            cadenceIn.movedOrTurned = avatarMovedOrTurned;

            std::uint64_t curPoseHash = side.cachedPoseHash;
            if (firedodo_step2a_cache::shouldSampleAvatarPoseHash(cadenceIn))
            {
                curPoseHash = 14695981039346656037ULL;
                auto mixPoseQuant = [&](float v) noexcept {
                    const std::int32_t q = std::isfinite(v) ? static_cast<std::int32_t>(std::lround(v * 512.0f)) : 0;
                    curPoseHash = (curPoseHash ^ static_cast<std::uint64_t>(static_cast<std::uint32_t>(q))) * 1099511628211ULL;
                };
                mixPoseQuant(dec.currYawRad);
                if (avatarp->mRoot != nullptr)
                {
                    const LLVector3 rPos = avatarp->mRoot->getPosition();
                    const LLQuaternion rRot = avatarp->mRoot->getWorldRotation();
                    mixPoseQuant(rPos.mV[2]);
                    mixPoseQuant(rRot.mQ[0]);
                    mixPoseQuant(rRot.mQ[1]);
                    mixPoseQuant(rRot.mQ[2]);
                    mixPoseQuant(rRot.mQ[3]);
                    U32 sampledChildren = 0u;
                    for (LLJoint* cj : avatarp->mRoot->mChildren)
                    {
                        if (!cj) continue;
                        const LLQuaternion cRot = cj->getRotation();
                        mixPoseQuant(cRot.mQ[0]);
                        mixPoseQuant(cRot.mQ[1]);
                        mixPoseQuant(cRot.mQ[2]);
                        if (++sampledChildren >= 6u) break;
                    }
                }
                if (curPoseHash == 0u) curPoseHash = 1u;
                side.cachedPoseHash = curPoseHash;
                side.lastPoseYawRad = dec.currYawRad;
                side.hasLastPoseYaw = true;
            }
            if (curPoseHash == 0u) curPoseHash = 1u;
            dec.poseHash = curPoseHash;
            if (avatarProfile || trackPolicySubTimers)
            {
                const auto poseDurNow = ClubClock::now() - tBakeProjection;
                if (avatarProfile) avatarProfile->bakeProjectionTime += poseDurNow;
                if (trackPolicySubTimers) policyPoseDur += poseDurNow;
            }

            const bool continuingUploadCap = (rec.uploadCapContinueUntilFrame >= frameNum);
            dec.continuingUploadCapBake = continuingUploadCap;
            dec.inUploadCapBackoff = (rec.uploadCapBackoffUntilFrame > frameNum);
            const bool pendingInFlight =
                (rec.pendingSlot < kFiredodoAvatarImpostorMaxSlots) &&
                (frameNum < rec.pendingScheduledFrame + 8u);
            const bool hasPendingAsyncPackWork =
                asyncRiggedPackAllowedForRemote &&
                dec.avLocalId != 0u &&
                firedodo_rigged_async_pack::RiggedAsyncPacker::instance().hasPendingBatch(
                    dec.avLocalId, sRiggedBindArenaGeneration, frameNum);
            const bool eligiblePreBake = !dec.isJellyDoll && !friendExempt &&
                ((limitNonImpostors && !dec.selfProximityFloorExempt && ((dec.crowdRank + 2u) >= effectiveMaxNonImpostors)) ||
                 (autoTuneImpostorByDist && !dec.isSelf && !avatarp->isControlAvatar() &&
                  (dec.distMeters >= std::max(0.0f, autoTuneImpostorDistMeters - 6.0f))));
            if (!dec.culledOffFrustum && !pendingInFlight &&
                !dec.inUploadCapBackoff &&
                rec.uploadCapBackoffUntilFrame <= frameNum &&
                !hasPendingAsyncPackWork &&
                (wantImpostor || eligiblePreBake))
            {
                if (avatarProfile) ++avatarProfile->bakePriorityChecks;
                const U32 clampedDistCm = static_cast<U32>(std::clamp(dec.distMeters * 100.0f, 0.0f, 80000.0f));
                const float camDirDot =
                    curCamToAvDir[0] * rec.lastBakeCamDir[0] +
                    curCamToAvDir[1] * rec.lastBakeCamDir[1] +
                    curCamToAvDir[2] * rec.lastBakeCamDir[2];
                const float camUpDot =
                    normCamUp[0] * rec.lastBakeCamUp[0] +
                    normCamUp[1] * rec.lastBakeCamUp[1] +
                    normCamUp[2] * rec.lastBakeCamUp[2];
                const float refBakeDist = std::max(rec.lastBakeDist, 0.5f);
                // RC-IMP-3 & #358 P0: Widen steady camera-turn rebake threshold from 3.53 deg (0.9981) to 15 deg (0.9659) with 15-frame cooldown
                // and prioritize incomplete-mesh / incomplete-texture rebakes ahead of camera-angle rebakes!
                // An incomplete replacement retries on the resource backoff below.
                const bool needEpochOrInitialBasis = !waitingForCompleteReplacement &&
                    ((rec.activeEpoch != rec.desiredEpoch) || !rec.hasBakeCameraBasis);
                firedodo_d3d12_avatar_impostor::ImpostorAngleRebakeInput angleIn{};
                angleIn.interactiveClient = !gHeadlessClient;
                angleIn.frameNum = frameNum;
                angleIn.lastBakeFrame = rec.lastBakeFrame;
                angleIn.steadyCamFrames = sCrowdCamSteadyFrames;
                angleIn.camDirDot = camDirDot;
                angleIn.camUpDot = camUpDot;
                angleIn.elevationZDelta = curCamToAvDir[2] - rec.lastBakeCamDir[2];
                angleIn.curDist = curCamToAvDist;
                angleIn.lastBakeDist = refBakeDist;
                const auto angleRebake =
                    firedodo_d3d12_avatar_impostor::evaluateImpostorAngleRebake(angleIn);
                // Round 119 (BUG-01): With all 8 azimuth views baked into each 512x512 tile on
                // first complete bake, camera rotation and avatar turning require zero rebaking;
                // only outfit/epoch changes, incomplete-resource retries, and pose changes rebake.
                const bool needCameraPerspectiveRebake =
                    !firedodo_d3d12_avatar_impostor::kImpostorEightViewAtlasEnabled &&
                    rec.hasBakeCameraBasis &&
                    (angleRebake.routineTrigger || angleRebake.emergencyTrigger);
                const bool needPoseRebake =
                    (curPoseHash != rec.lastBakePoseHash) &&
                    (frameNum >= rec.lastBakeFrame + posePeriodFrames);
                const U32 incompleteMeshPeriod =
                    firedodo_d3d12_avatar_impostor::computeIncompleteBakeBackoffFrames(
                        rec.incompleteMeshRebakeStreak);
                const bool needIncompleteMeshRebake =
                    !dec.isJellyDoll &&
                    (activeBakedHadIncompleteMesh || rec.lastObservedIncompleteMesh ||
                     (waitingForCompleteReplacement && rec.rejectedIncompleteMesh)) &&
                    (frameNum >= rec.lastBakeFrame + incompleteMeshPeriod);
                bool needIncompleteTexRebake = false;
                bool needSurfaceDetailRebake = false;
                const U32 curTexCommitSerial =
                    nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire);
                // A shaded tile stays drawable while normal/ORM streams. Revisit it only
                // after texture progress, behind first tiles and camera corrections.
                const bool checkSurfaceDetail = hasValidGpu && !dec.isJellyDoll &&
                    frameNum - rec.lastBakeFrame >= 120u && curTexCommitSerial != rec.lastBakeTexCommitSerial &&
                    (rec.lastBakeReadyTexCount < rec.cachedTotalTexCount ||
                     impostorTileNeedsSurfaceDetail(rec.activeSlot, rec.activeEpoch));
                const bool activeTexIncomplete = activeBakedHadIncompleteTex || rec.lastObservedUnreadyTextures;
                const bool retryRequiredTexture = activeTexIncomplete ||
                    (waitingForCompleteReplacement && rec.rejectedIncompleteTextures);
                if (!dec.isJellyDoll && (retryRequiredTexture || checkSurfaceDetail))
                {
                    const std::uint64_t combinedReadyTexSig =
                        curAttBudgetSig ^ (curBakedTexSig * 0x9e3779b97f4a7c15ULL);
                    const std::uint64_t curReadyTexSig =
                        (combinedReadyTexSig != 0u) ? combinedReadyTexSig : 1u;
                    U32 curAvatarReadyTex = rec.cachedReadyTexCount;
                    const bool baseReadyTexDue = firedodo_d3d12_avatar_impostor::isReadyTexScanDue(
                        frameNum,
                        rec.lastReadyTexScanFrame,
                        curTexCommitSerial,
                        rec.lastReadyTexCommitSerial,
                        activeTexIncomplete);
                    const bool commitOnlyReadyTexCooldown =
                        !baseReadyTexDue &&
                        !cadenceIn.attachmentOrBakedSigChanged &&
                        rec.lastReadyTexScanFrame != 0u &&
                        frameNum >= rec.lastReadyTexScanFrame &&
                        (((frameNum - rec.lastReadyTexScanFrame) < 16u) ||
                         (!cadenceIn.isNearOrActive3D && commitOnlyReadyTexScansThisFrame >= 4u)) &&
                        rec.lastReadyTexAttSig != 0u &&
                        rec.lastReadyTexAttSig == curReadyTexSig;
                    const bool epochReadyTexDue = !commitOnlyReadyTexCooldown && shouldRescanAvatarReadyTexturesNow(
                        frameNum,
                        rec.lastReadyTexScanFrame,
                        rec.lastReadyTexAttSig,
                        curReadyTexSig,
                        rec.cachedReadyTexCount,
                        rec.cachedTotalTexCount,
                        rec.lastReadyTexCommitSerial,
                        curTexCommitSerial,
                        dec.uuidLo,
                        dec.uuidHi,
                        baseReadyTexDue);
                    const bool canDeferNonNearReadyTexScan =
                        !cadenceIn.isNearOrActive3D &&
                        rec.lastReadyTexScanFrame != 0u &&
                        totalReadyTexScansThisFrame >= kMaxNonNearReadyTexScansTotalPerFrame;
                    if (!canDeferNonNearReadyTexScan &&
                        firedodo_step2a_cache::shouldRunAvatarReadyTexScanNow(
                            cadenceIn, epochReadyTexDue, backoffReadyTexScansThisFrame, 4u))
                    {
                        ++totalReadyTexScansThisFrame;
                        if (!baseReadyTexDue && !cadenceIn.attachmentOrBakedSigChanged)
                        {
                            ++commitOnlyReadyTexScansThisFrame;
                        }
                        if (!cadenceIn.isNearOrActive3D &&
                            rec.incompleteTexRebakeStreak >= 2u &&
                            !cadenceIn.attachmentOrBakedSigChanged)
                        {
                            ++backoffReadyTexScansThisFrame;
                        }
                        if (avatarProfile) ++avatarProfile->textureReadyScans;
                        const auto tTextureReady = (avatarProfile || trackPolicySubTimers)
                            ? ClubClock::now()
                            : ClubClock::time_point{};
                        curAvatarReadyTex = avatarProfile
                            ? countAvatarReadyTextures(avatarp, avatarProfile)
                            : countAvatarReadyTextures(avatarp, nullptr);
                        if (avatarProfile || trackPolicySubTimers)
                        {
                            const auto texDurNow = ClubClock::now() - tTextureReady;
                            if (avatarProfile) avatarProfile->textureReadyTime += texDurNow;
                            if (trackPolicySubTimers) policyTexDur += texDurNow;
                        }
                        rec.cachedReadyTexCount = curAvatarReadyTex;
                        rec.cachedTotalTexCount = lastAvatarReadyTexTotalCountTls();
                        rec.lastReadyTexAttSig = curReadyTexSig;
                        rec.lastReadyTexScanFrame = frameNum;
                        rec.lastReadyTexCommitSerial = curTexCommitSerial;
                    }
                    firedodo_d3d12_avatar_impostor::resetIncompleteRebakeStreakOnProgress(
                        rec.incompleteTexRebakeStreak,
                        curAvatarReadyTex,
                        rec.lastBakeReadyTexCount);
                    const U32 incompleteTexPeriod =
                        firedodo_d3d12_avatar_impostor::computeIncompleteBakeBackoffFrames(
                            rec.incompleteTexRebakeStreak);
                    const bool texMadeProgress = (curAvatarReadyTex > rec.lastBakeReadyTexCount);
                    const bool periodicRetryDue =
                        (activeBakedHadIncompleteTex || (waitingForCompleteReplacement && rec.rejectedIncompleteTextures)) &&
                        (frameNum >= rec.lastBakeFrame + 120u);
                    const bool earlyRetryDue = frameNum >= rec.lastBakeFrame + incompleteTexPeriod &&
                        (texMadeProgress || rec.incompleteTexRebakeStreak < 2u);
                    needIncompleteTexRebake = retryRequiredTexture && (earlyRetryDue || periodicRetryDue);
                    // The CPU can already count a texture resident while the submitted
                    // GPU descriptor still lags. A later commit permits a bounded retry.
                    needSurfaceDetailRebake = checkSurfaceDetail && (texMadeProgress ||
                        (curAvatarReadyTex >= rec.cachedTotalTexCount &&
                         impostorTileNeedsSurfaceDetail(rec.activeSlot, rec.activeEpoch)));
                }

                const float gazeDot =
                    camFwdArr[0] * curCamToAvDir[0] +
                    camFwdArr[1] * curCamToAvDir[1] +
                    camFwdArr[2] * curCamToAvDir[2];
                const U32 angleGazeBonus =
                    firedodo_d3d12_avatar_impostor::computeImpostorAngleGazeBonus(!gHeadlessClient, gazeDot);
                const bool interactiveAngleOverridesIncomplete =
                    !gHeadlessClient && hasValidGpu && needCameraPerspectiveRebake;
                const bool firstBakeDue = !waitingForCompleteReplacement || needIncompleteMeshRebake || needIncompleteTexRebake;
                if (wantImpostor && !hasValidGpu && firstBakeDue)
                {
                    dec.bakePriorityScore = (dec.isJellyDoll ? 320000u : 300000u) - std::min<U32>(clampedDistCm, 90000u);
                    if (!side.firstBakeWaitingSince) side.firstBakeWaitingSince = frameNum;
                    const U32 waiting = frameNum - side.firstBakeWaitingSince;
                    // Give a nearby or partly uploaded owner a short head start.
                    // Thereafter serve first-coverage requests oldest first, even
                    // if closer owners repeatedly abort and re-enter the queue.
                    if (waiting >= 12u) dec.bakePriorityScore = 400000u + std::min(waiting, 10000000u);
                }
                else if (!hasValidGpu && eligiblePreBake && firstBakeDue)
                {
                    dec.bakePriorityScore = 220000u - std::min<U32>(clampedDistCm, 90000u);
                }
                else if (hasValidGpu && needEpochOrInitialBasis)
                {
                    const U32 ageBonus = std::min<U32>(frameNum - rec.lastBakeFrame, 10000u);
                    dec.bakePriorityScore = 190000u - std::min<U32>(clampedDistCm / 2u, 45000u) + ageBonus;
                    dec.bakeReasonIncompleteMesh = activeBakedHadIncompleteMesh || rec.lastObservedIncompleteMesh;
                }
                else if (interactiveAngleOverridesIncomplete)
                {
                    // Round 76 + Round 77: Live camera-orbit rebakes take priority over stale incomplete-mesh/tex
                    // retries and deprioritize bare bodyOnly tiles behind real dressed club impostors.
                    const U32 ageBonus = std::min<U32>(frameNum - rec.lastBakeFrame, 10000u);
                    const U32 baseAngleScore = (!gHeadlessClient && side.activeTileBodyOnly) ? 70000u : 110000u;
                    dec.bakePriorityScore = baseAngleScore - std::min<U32>(clampedDistCm / 2u, 45000u) + ageBonus +
                        angleRebake.priorityBonus + angleGazeBonus;
                    dec.bakeReasonCameraAngleOnly = true;
                    dec.bakeReasonIncompleteMesh = activeBakedHadIncompleteMesh || rec.lastObservedIncompleteMesh;
                }
                else if (hasValidGpu && needIncompleteMeshRebake)
                {
                    const U32 ageBonus = std::min<U32>(frameNum - rec.lastBakeFrame, 10000u);
                    dec.bakePriorityScore = 170000u - std::min<U32>(clampedDistCm / 2u, 30000u) + ageBonus;
                    dec.bakeReasonIncompleteMesh = true;
                }
                else if (hasValidGpu && needIncompleteTexRebake)
                {
                    const U32 ageBonus = std::min<U32>(frameNum - rec.lastBakeFrame, 10000u);
                    dec.bakePriorityScore = 150000u - std::min<U32>(clampedDistCm / 2u, 30000u) + ageBonus;
                    sFas17SceneTelemetry.unreadyTexImpostorRebakesTotal.fetch_add(1u, std::memory_order_relaxed);
                }
                else if (hasValidGpu &&
                         (!waitingForCompleteReplacement || (!gHeadlessClient && angleRebake.emergencyTrigger)) &&
                         needCameraPerspectiveRebake)
                {
                    const U32 ageBonus = std::min<U32>(frameNum - rec.lastBakeFrame, 10000u);
                    dec.bakePriorityScore = 110000u - std::min<U32>(clampedDistCm / 2u, 45000u) + ageBonus +
                        angleRebake.priorityBonus + angleGazeBonus;
                    dec.bakeReasonCameraAngleOnly = true;
                }
                else if (hasValidGpu && !waitingForCompleteReplacement && needPoseRebake)
                {
                    const U32 ageBonus = std::min<U32>(frameNum - rec.lastBakeFrame, 9000u);
                    dec.bakePriorityScore = 40000u - std::min<U32>(clampedDistCm / 4u, 20000u) + ageBonus;
                }
                else if (needSurfaceDetailRebake && !waitingForCompleteReplacement)
                {
                    dec.bakePriorityScore = 20000u - std::min<U32>(clampedDistCm / 4u, 15000u);
                }
                if (continuingUploadCap)
                {
                    dec.bakePriorityScore = std::max<U32>(dec.bakePriorityScore, hasValidGpu ? 260000u : 340000u);
                }
                // Finish staged first outfits quickly instead of rotating 40+ half-staged
                // owners until bind retention expires. Ready-to-publish packets finalize
                // immediately; actively staging outfits get alternate frames ordered by
                // progress while odd frames preserve first-coverage FIFO fairness.
                if (!hasValidGpu && dec.bakePriorityScore &&
                    (side.coldPrepActive || side.coldPrepComplete) && frameNum - side.coldPrepFrame < 240u)
                {
                    if (side.coldPrepComplete)
                    {
                        dec.bakePriorityScore = std::max(
                            dec.bakePriorityScore,
                            650000u + std::min<U32>(frameNum - side.coldPrepFrame, 10000u));
                    }
                    else if ((frameNum & 1u) == 0u)
                    {
                        dec.bakePriorityScore = std::max(
                            dec.bakePriorityScore,
                            600000u + std::min<U32>(side.coldPrepCursor, 40000u));
                    }
                }
                if (dec.bakePriorityScore > 0u)
                {
                    sBakeCandidateDecIndices.push_back(static_cast<std::uint16_t>(di));
                }
            }
            } // !animatedProxyModeOn
            if (trackPolicySubTimers)
            {
                const double avPolicyMs = std::chrono::duration<double, std::milli>(
                    ClubClock::now() - tAvPolicyStart).count();
                if (avPolicyMs > maxAvPolicyMs) maxAvPolicyMs = avPolicyMs;
            }
        }
        static thread_local U32 sMain3DSeatLogFrame = 0u;
        static thread_local U32 sMain3DSeatAvatarFrames = 0u;
        static thread_local U32 sMain3DSeatCappedAvatarFrames = 0u;
        sMain3DSeatAvatarFrames += main3DSeatsKeptThisFrame;
        sMain3DSeatCappedAvatarFrames += main3DSeatsCappedThisFrame;
        if ((sMain3DSeatAvatarFrames > 0u || sMain3DSeatCappedAvatarFrames > 0u) &&
            (sMain3DSeatLogFrame == 0u || frameNum - sMain3DSeatLogFrame >= 600u))
        {
            LL_INFOS("Firedodo") << "D3D12AvatarMain3DSeat frame=" << frameNum << " keptNow=" << main3DSeatsKeptThisFrame
                << " keptAvatarFrames=" << sMain3DSeatAvatarFrames
                << " cappedAvatarFrames=" << sMain3DSeatCappedAvatarFrames
                << " lastAvatar=" << lastMain3DSeatAvatar << LL_ENDL;
            sMain3DSeatLogFrame = frameNum;
            sMain3DSeatAvatarFrames = 0u;
            sMain3DSeatCappedAvatarFrames = 0u;
        }
        // Round 24: near 3D demotion holds (owners kept in 3D) and releases (holds that ended
        // with the owner leaving 3D) since the last line.
        static thread_local U32 sNearDemoteHoldLogFrame = 0u;
        static thread_local U32 sNearDemoteHeldAvatarFrames = 0u;
        static thread_local U32 sNearDemoteReleases = 0u;
        sNearDemoteHeldAvatarFrames += nearDemoteHeldThisFrame;
        sNearDemoteReleases += nearDemoteReleasedThisFrame;
        if ((sNearDemoteHeldAvatarFrames > 0u || sNearDemoteReleases > 0u) &&
            (sNearDemoteHoldLogFrame == 0u || frameNum - sNearDemoteHoldLogFrame >= 600u))
        {
            LL_INFOS("Firedodo") << "D3D12AvatarNearDemoteHold frame=" << frameNum << " heldNow=" << nearDemoteHeldThisFrame
                << " heldAvatarFrames=" << sNearDemoteHeldAvatarFrames << " released=" << sNearDemoteReleases
                << " lastAvatar=" << lastNearDemoteHoldAvatar << LL_ENDL;
            sNearDemoteHoldLogFrame = frameNum;
            sNearDemoteHeldAvatarFrames = 0u;
            sNearDemoteReleases = 0u;
        }
        // Round 25: near repair wakes and skipped checks since the last line (Round 26: and the
        // parts not flagged because their faces without a vertex buffer are hidden).
        if ((sNearRepairStats.wakes > 0u || sNearRepairStats.softSkips > 0u || sNearRepairStats.backoffSkips > 0u ||
             sNearRepairStats.hiddenParts > 0u) &&
            (sNearRepairStats.lastLogFrame == 0u || frameNum < sNearRepairStats.lastLogFrame ||
             frameNum - sNearRepairStats.lastLogFrame >= 600u))
        {
            LL_INFOS("Firedodo") << "D3D12NearRepairSummary frame=" << frameNum << " wakes=" << sNearRepairStats.wakes
                << " missingWakes=" << sNearRepairStats.missingWakes << " retryWakes=" << sNearRepairStats.retryWakes
                << " softSkips=" << sNearRepairStats.softSkips << " backoffSkips=" << sNearRepairStats.backoffSkips
                << " hiddenParts=" << sNearRepairStats.hiddenParts
                << " droppedWakeLogs=" << sNearRepairStats.droppedWakeLogs << LL_ENDL;
            const U32 wakeLogWindowFrame = sNearRepairStats.wakeLogWindowFrame;
            const U32 wakeLogLines = sNearRepairStats.wakeLogLines;
            sNearRepairStats = NearRepairStats{};
            sNearRepairStats.lastLogFrame = frameNum;
            sNearRepairStats.wakeLogWindowFrame = wakeLogWindowFrame;
            sNearRepairStats.wakeLogLines = wakeLogLines;
        }
        noteColdBakeUploadDemand(frameNum, std::any_of(sBakeCandidateDecIndices.begin(), sBakeCandidateDecIndices.end(),
            [&](const auto idx) { return !sRoFrameAvatarDecisions[idx].hasActiveCompleteImpostor; }));
        const auto tAvatarScheduling = rosterPhaseNow();
        sFas18Telemetry.impostorIncompleteMeshSlotCountLastFrame.store(
            incompleteMeshSlotCountThisFrame, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.active.store(
            hybridDistantImpostorsActive ? 1u : 0u, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.seatCap.store(
            hybridDistantSeatCap, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.impostorCount.store(
            hybridImpostorsEmittedThisFrame, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.keep3DBakingCount.store(
            hybridKeep3DBakingThisFrame, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.classicKeep3DBakingCount.store(
            classicKeep3DBakingThisFrame, std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.autoRegEnabled.store(
            (generatedLodMode && !gHeadlessClient && hybridCfg.enabled && hybridCfg.autoRegulatorEnabled && dynamicCrowdSeatCap == 0u) ? 1u : 0u,
            std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.regulatedSeatCap.store(
            sHybridImpostorCtrl.regulatedSeatCap(), std::memory_order_relaxed);
        const double telemetryGpuEmaMs =
            generatedLodMode ? hybridDecision.gpuEmaMs : classicPressureDecision.gpuEmaMs;
        const double telemetryHarvEmaMs =
            generatedLodMode ? hybridDecision.harvestEmaMs : classicPressureDecision.harvestEmaMs;
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.gpuEmaTenthsMs.store(
            static_cast<U32>(std::clamp(telemetryGpuEmaMs * 10.0, 0.0, 65000.0)),
            std::memory_order_relaxed);
        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.harvEmaTenthsMs.store(
            static_cast<U32>(std::clamp(telemetryHarvEmaMs * 10.0, 0.0, 65000.0)),
            std::memory_order_relaxed);
        if ((hybridDistantImpostorsActive != prevHybridActive) ||
            hybridDecision.autoRegChanged ||
            (hybridDistantImpostorsActive && (frameNum % 300u) == 0u))
        {
            LL_INFOS("Firedodo") << "[D3D12HybridImpostor] frame=" << frameNum
                << " active=" << (hybridDistantImpostorsActive ? 1 : 0)
                << " seatCap=" << hybridDistantSeatCap
                << " desiredCap=" << hybridDecision.desiredSeatCap
                << " effMaxNonImp=" << effectiveMaxNonImpostors
                << " minDistM=" << hybridDecision.minDistMeters
                << " activeCrowd=" << sActive3DCrowdCountThisFrame
                << " impEmit=" << hybridImpostorsEmittedThisFrame
                << " keep3DBaking=" << hybridKeep3DBakingThisFrame
                << " coldNeed=" << coldUnbakedImpostorNeededCount
                << " autoRegPress=" << (hybridDecision.autoRegUnderPressure ? 1 : 0)
                << " gpuEmaMs=" << hybridDecision.gpuEmaMs
                << " harvEmaMs=" << hybridDecision.harvestEmaMs
                << " totHarvMs=" << hybridLastHarvMs << LL_ENDL;
        }

        // Round 132: Route distant/overflow avatars to Animated Merged 3D Proxies BEFORE
        // sColdUnbakedOverflowDecIndices, packerPostCold, evaluatePreStep2aAsyncHold,
        // sBakeCandidateDecIndices, and propagateAttachedAnimeshSuppression!
        // Running here eliminates:
        //   1. Legacy 8-frame round-robin impostor bake strobe & leaked atlas slots
        //   2. Enqueue/strip/cancel RiggedAsyncPacker livelock on unbuilt overflow avatars
        //   3. Dumping bare Linden bodies with pending meshes into 3D main view
        //   4. Blinking during Proxy <-> 3D camera transitions
        if (animatedProxyModeOn)
        {
            sBakeCandidateDecIndices.clear();
            auto& proxyMgrTouch = firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance();
            const std::size_t decCntProxy = sRoFrameAvatarDecisions.size();
            for (std::size_t di = 1u; di < decCntProxy; ++di)
            {
                auto& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || dec.isInvisible || dec.isCloudUnready ||
                    dec.avatarp == nullptr || dec.avatarp->isControlAvatar())
                {
                    continue;
                }
                if (dec.isJellyDoll)
                {
                    // Animated Proxy mode disables 2D impostor baking, so complexity-capped / muted /
                    // non-friend / RLV silhouette avatars must render directly as solid-color 3D silhouettes.
                    dec.suppress3DInMainView = false;
                    dec.emitImpostorBillboard = false;
                    dec.isBakingImpostorThisFrame = false;
                    dec.hasValidGpuImpostor = false;
                    dec.ditherCoverage3D = 255u;
                    dec.ditherCoverageImpostor = 0u;
                    continue;
                }
                const bool hasReadyProxy =
                    (di < sFrameHasReadyProxyEarly.size()) && (sFrameHasReadyProxyEarly[di] != 0u);
                dec.hasReadyAnimatedProxy = hasReadyProxy;
                // Round 143: Propagate settled proxy state off-frustum for ownerHierarchy & slice eviction.
                if (dec.culledOffFrustum)
                {
                    if (hasReadyProxy && (dec.wantAnimatedProxyCandidate || dec.emitImpostorBillboard ||
                                          dec.suppress3DInMainView || dec.isBakingImpostorThisFrame))
                    {
                        dec.useAnimatedProxy = true; dec.suppress3DInMainView = true; dec.ditherCoverage3D = 0u;
                        dec.emitImpostorBillboard = false; dec.isBakingImpostorThisFrame = false;
                        dec.hasValidGpuImpostor = false; dec.preBakeUnsuppressThisFrame = false;
                    }
                    continue;
                }
                // Round 134: Route proxy candidates/suppressed avatars to Animated Merged 3D Proxies.
                if (dec.wantAnimatedProxyCandidate ||
                    dec.emitImpostorBillboard ||
                    dec.suppress3DInMainView ||
                    dec.isBakingImpostorThisFrame)
                {
                    dec.useAnimatedProxy = true;
                    dec.emitImpostorBillboard = false;
                    dec.isBakingImpostorThisFrame = false;
                    dec.hasValidGpuImpostor = false;
                    const auto* wakeEntry = hasReadyProxy
                        ? proxyMgrTouch.lookupOrCreateEntryMainThread(dec.avLocalId, 0u, false)
                        : nullptr;
                    const bool needIncompleteProxyWake =
                        (wakeEntry != nullptr) &&
                        wakeEntry->builtWithIncompleteVbos &&
                        (wakeEntry->incompleteUpgradeCount < 3u) &&
                        (wakeEntry->lastCaptureAttemptFrame == 0u ||
                         frameNum < wakeEntry->lastCaptureAttemptFrame ||
                         (frameNum - wakeEntry->lastCaptureAttemptFrame) >= 60u);
                    dec.preBakeUnsuppressThisFrame = !hasReadyProxy || needIncompleteProxyWake;
                    if (hasReadyProxy)
                    {
                        dec.suppress3DInMainView = true;
                        dec.ditherCoverage3D = 0u;
                    }
                    else if (hadMainAvatarDrawsLastFrame(dec, frameNum) || hasPreviousMainAvatarMesh(dec, frameNum))
                    {
                        dec.suppress3DInMainView = false;
                        dec.ditherCoverage3D = 255u;
                    }
                    else
                    {
                        dec.suppress3DInMainView = true;
                        dec.ditherCoverage3D = 0u;
                    }
                }
                else if (hasReadyProxy)
                {
                    // Round 140/141: Keep cached proxy + Low fallback alive (>512f idle touch, <900f evict).
                    const auto* existingLiveProxy =
                        proxyMgrTouch.lookupOrCreateEntryMainThread(dec.avLocalId, 0u, false);
                    if (existingLiveProxy != nullptr &&
                        frameNum > existingLiveProxy->lastTouchedFrame &&
                        (frameNum - existingLiveProxy->lastTouchedFrame) > 512u)
                    {
                        (void)proxyMgrTouch.lookupOrCreateEntryMainThread(dec.avLocalId, frameNum, false);
                    }
                }
            }
            // Round 134: Never admit cold arriving Animated Proxy avatars through sColdUnbakedOverflowDecIndices
            // into full-3D RiggedBindArena upload — eliminates arrival RiggedArenaCompact storms & blinks!
            std::erase_if(sColdUnbakedOverflowDecIndices, [&](std::uint16_t idx) noexcept {
                return idx < sRoFrameAvatarDecisions.size() &&
                       sRoFrameAvatarDecisions[idx].useAnimatedProxy;
            });
        }

        if (!gHeadlessClient)
        {
            static thread_local U32 sBudgetDiagWinFrames = 0u;
            static thread_local U32 sBudgetDiagWinVertCappedFrames = 0u;
            ++sBudgetDiagWinFrames;
            if (crowdBudgetDiag.vertBudgetReduced)
            {
                ++sBudgetDiagWinVertCappedFrames;
            }
            if ((frameNum % 300u) == 0u)
            {
                const char* capRule = "seat-cap";
                if (!limitNonImpostors)
                {
                    capRule = "unlimited";
                }
                else if (!crowdBudgetDiag.vertLoopRan)
                {
                    capRule = "small-crowd";
                }
                else if (effectiveMaxNonImpostors > maxNonImpostors ||
                         protected3DCount > crowdBudgetDiag.postVertCap)
                {
                    capRule = crowdBudgetDiag.vertBudgetReduced ? "near-protect+vert-cap" : "near-protect";
                }
                else if (crowdBudgetDiag.vertBudgetReduced)
                {
                    capRule = (crowdBudgetDiag.postVertCap <= kMinGuaranteed3DCrowdAvatars)
                        ? "vert-budget-floor"
                        : "vert-budget";
                }

                U32 d3Total = 0u;
                U32 d3InCap = 0u;
                U32 d3NearProtOver = 0u;
                U32 d3DemoteHold = 0u;
                U32 d3Hyst = 0u;
                U32 d3WaitProxy = 0u;
                U32 d3Friend = 0u;
                U32 d3NearProtAll = 0u;
                U32 proxyReadyCnt = 0u;
                U32 proxyColdHideCnt = 0u;
                U32 otherSupCnt = 0u;
                U32 animeshCnt = 0u;
                for (const std::uint16_t di : sCrowdRankIndices)
                {
                    if (di == 0u || di >= sRoFrameAvatarDecisions.size())
                    {
                        continue;
                    }
                    const auto& dec = sRoFrameAvatarDecisions[di];
                    if (dec.avatarp == nullptr || dec.avatarp->isControlAvatar())
                    {
                        ++animeshCnt;
                        continue;
                    }
                    if (dec.useAnimatedProxy)
                    {
                        if (dec.suppress3DInMainView)
                        {
                            if (dec.hasReadyAnimatedProxy) ++proxyReadyCnt;
                            else ++proxyColdHideCnt;
                        }
                        else
                        {
                            ++d3Total;
                            ++d3WaitProxy;
                            if (dec.selfProximityFloorExempt) ++d3NearProtAll;
                        }
                    }
                    else if (!dec.suppress3DInMainView)
                    {
                        ++d3Total;
                        if (dec.selfProximityFloorExempt) ++d3NearProtAll;
                        const bool isFriendEx =
                            (complexityRenderMode > LLVOAvatar::AV_RENDER_LIMIT_BY_COMPLEXITY) &&
                            dec.avatarp->isBuddy();
                        const auto sideIt = sAvatarPolicySideCache.find({dec.uuidLo, dec.uuidHi});
                        const bool heldByNearDemote =
                            (sideIt != sAvatarPolicySideCache.end()) && (sideIt->second.nearDemoteSince != 0u);
                        if (!limitNonImpostors)
                        {
                            ++d3InCap;
                        }
                        else if (isFriendEx && dec.crowdRank >= effectiveMaxNonImpostors)
                        {
                            ++d3Friend;
                        }
                        else if (dec.selfProximityFloorExempt)
                        {
                            if (dec.crowdRank < crowdBudgetDiag.postVertCap) ++d3InCap;
                            else ++d3NearProtOver;
                        }
                        else if (dec.crowdRank < effectiveMaxNonImpostors)
                        {
                            ++d3InCap;
                        }
                        else if (heldByNearDemote)
                        {
                            ++d3DemoteHold;
                        }
                        else
                        {
                            ++d3Hyst;
                        }
                    }
                    else
                    {
                        ++otherSupCnt;
                    }
                }
                const U32 protExhBits =
                    (crowdBudgetDiag.protectedEntryExhausted ? 1u : 0u) |
                    (crowdBudgetDiag.protectedRetainExhausted ? 2u : 0u);
                LL_INFOS("Firedodo") << "[D3D12Crowd3DBudget] frame=" << frameNum
                    << " ranked=" << sActive3DCrowdCountThisFrame
                    << " maxCap=" << maxNonImpostors
                    << " effCap=" << effectiveMaxNonImpostors
                    << " rule=" << capRule
                    << " vertAdmit=" << crowdBudgetDiag.admittedByVertBudget
                    << " vertCap=" << crowd3DVertCap
                    << " vertUsed=" << crowdBudgetDiag.running3DRiggedVerts
                    << " nearProt=" << protected3DCount << "/" << crowdBudgetDiag.rawProtectedCount
                    << " nearProtVerts=" << crowdBudgetDiag.runningProtectedChargeVerts
                    << "/" << effectiveProtectedOuterNearVertBudget
                    << " protExh=" << protExhBits
                    << " full3D=" << d3Total
                    << " (inCap=" << d3InCap
                    << ",nearProtOver=" << d3NearProtOver
                    << ",demoteHold=" << d3DemoteHold
                    << ",hyst=" << d3Hyst
                    << ",waitProxy=" << d3WaitProxy
                    << ",friend=" << d3Friend
                    << ",nearProtAll=" << d3NearProtAll << ")"
                    << " proxy=" << proxyReadyCnt
                    << " (coldHide=" << proxyColdHideCnt
                    << ",otherSup=" << otherSupCnt
                    << ",animesh=" << animeshCnt << ")"
                    << " winVertCapped=" << sBudgetDiagWinVertCappedFrames << "/" << sBudgetDiagWinFrames
                    << LL_ENDL;
                sBudgetDiagWinFrames = 0u;
                sBudgetDiagWinVertCappedFrames = 0u;
            }
        }

        if (!sColdUnbakedOverflowDecIndices.empty())
        {
            std::sort(
                sColdUnbakedOverflowDecIndices.begin(),
                sColdUnbakedOverflowDecIndices.end(),
                [](std::uint16_t ia, std::uint16_t ib) noexcept {
                    return sRoFrameAvatarDecisions[ia].crowdRank < sRoFrameAvatarDecisions[ib].crowdRank;
                });
            const bool vertBudgetCapped = (effectiveMaxNonImpostors < maxNonImpostors);
            const bool arenaNearFull = isColdAvatarRiggedArenaNearFull();
            const std::size_t maxColdAdmit = vertBudgetCapped ? 2u : 4u;
            std::size_t admittedColdCnt = 0u;
            for (std::size_t k = 0u; k < sColdUnbakedOverflowDecIndices.size() && admittedColdCnt < maxColdAdmit; ++k)
            {
                auto& cDec = sRoFrameAvatarDecisions[sColdUnbakedOverflowDecIndices[k]];
                if (vertBudgetCapped && cDec.distSq > 225.0f)
                {
                    continue;
                }
                // Round 10/11: Do not dump distant unbaked overflow avatars whose mesh attachments are
                // still pending/unloaded/missing face VBOs (or while RiggedBindArena is >85% utilized)
                // into 3D main view as bare Linden system bodies; keep them suppressed until ready.
                if (cDec.avatarp != nullptr && cDec.distSq > (12.0f * 12.0f))
                {
                    bool hasPendingOrUnbuiltMesh =
                        arenaNearFull ||
                        cDec.avatarp->hasPendingAttachedMeshes() ||
                        hasUnboundPendingWorldAttachment(*cDec.avatarp);
                    if (!hasPendingOrUnbuiltMesh)
                    {
                        for (const auto& attPair : cDec.avatarp->mAttachmentPoints)
                        {
                            const LLViewerJointAttachment* attPt = attPair.second;
                            if (!attPt || attPt->getIsHUDAttachment()) continue;
                            for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                            {
                                if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment() ||
                                    attRoot->getPCode() != LL_PCODE_VOLUME) continue;
                                const LLVOVolume* v = fastAsVolume(attRoot.get());
                                if (v && v->isMesh())
                                {
                                    const LLDrawable* d = attRoot->mDrawable.get();
                                    if (!v->getVolume() || !v->getVolume()->isMeshAssetLoaded() ||
                                        !d || d->isDead() || d->getNumFaces() <= 0)
                                    {
                                        hasPendingOrUnbuiltMesh = true;
                                        break;
                                    }
                                }
                            }
                            if (hasPendingOrUnbuiltMesh) break;
                        }
                    }
                    if (hasPendingOrUnbuiltMesh)
                    {
                        continue;
                    }
                }
                cDec.suppress3DInMainView = false;
                cDec.ditherCoverage3D = 255u;
                if (cDec.avLocalId != 0u)
                {
                    sFrameAdmittedUploadAvatarIds.insert(cDec.avLocalId);
                }
                ++admittedColdCnt;
            }
        }

        // Round 9: Reconcile async rigged-pack transitions AFTER sColdUnbakedOverflowDecIndices
        // finalizes suppress3DInMainView so admitted unbaked cold-overflow avatars can complete
        // and commit their background-packed batch instead of hitting a per-frame enqueue/cancel livelock.
        if (asyncRiggedPackAllowedForRemote)
        {
            auto& packerPostCold = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                const auto& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready ||
                    dec.hasValidGpuImpostor || dec.avLocalId == 0u ||
                    (dec.avatarp && dec.avatarp->isControlAvatar()))
                {
                    continue;
                }
                CrowdAvatarImpostorRecord& rec = getFrameAvatarRec(di);
                if (!rec.wasImpostorMode)
                {
                    continue;
                }
                if (dec.suppress3DInMainView || dec.culledOffFrustum)
                {
                    rec.hasAsyncTransitionHoldStart = false;
                    rec.asyncTransitionHoldStartFrame = 0u;
                    packerPostCold.cancelAvatarTransition(dec.avLocalId);
                }
                else if (packerPostCold.isInImpostorTransition(dec.avLocalId, sRiggedBindArenaGeneration))
                {
                    if (!rec.hasAsyncTransitionHoldStart || frameNum < rec.asyncTransitionHoldStartFrame)
                    {
                        rec.hasAsyncTransitionHoldStart = true;
                        rec.asyncTransitionHoldStartFrame = frameNum;
                    }
                    else if ((frameNum - rec.asyncTransitionHoldStartFrame) >= 90u)
                    {
                        packerPostCold.cancelAvatarTransition(dec.avLocalId);
                        rec.hasAsyncTransitionHoldStart = false;
                        rec.asyncTransitionHoldStartFrame = 0u;
                    }
                }
                else
                {
                    rec.hasAsyncTransitionHoldStart = false;
                    rec.asyncTransitionHoldStartFrame = 0u;
                }
            }
        }

        // Bug 1, 2 & 3 fix: Pre-Step-2a atomic async-pack hold & ready-batch admission.
        // Evaluates BEFORE Step-2a runs so unrigged attachments are NEVER emitted on top of a
        // 2D impostor billboard, while keeping transitioning avatars OUT of sSuppressedAvatarSnapshot
        // (so pipeline.cpp updates their VBOs/LODs) and NEVER overwriting rec.wasImpostorMode = true.
        static thread_local FiredodoFlatStampSet<U32, 256u> sPreStep2aAsyncHeldAvIds;
        sPreStep2aAsyncHeldAvIds.clear();
        auto hasQueuedRiggedDrawableRebuild = [&](const LLVOAvatar* avatarp) noexcept -> bool {
            if (!avatarp || avatarp->isDead()) return false;
            bool foundQueued = false;
            auto checkObj = [&](const LLViewerObject* attObj) noexcept {
                if (foundQueued || !attObj || attObj->isDead() || attObj->isHUDAttachment() ||
                    attObj->getPCode() != LL_PCODE_VOLUME)
                {
                    return;
                }
                const LLVOVolume* vov = fastAsVolume(const_cast<LLViewerObject*>(attObj));
                const LLDrawable* d = attObj->mDrawable.get();
                if (!vov || !d || d->isDead() || d->isState(LLDrawable::FORCE_INVISIBLE))
                {
                    return;
                }
                if ((vov->isRiggedMesh() || d->isState(LLDrawable::RIGGED)) &&
                    d->isState(LLDrawable::REBUILD_VOLUME | LLDrawable::REBUILD_GEOMETRY))
                {
                    foundQueued = true;
                }
            };
            static thread_local std::vector<const LLViewerObject*> sRebuildCheckStack;
            for (const auto& attPair : avatarp->mAttachmentPoints)
            {
                if (foundQueued) break;
                if (!attPair.second || attPair.second->getIsHUDAttachment()) continue;
                for (const LLPointer<LLViewerObject>& attRoot : attPair.second->mAttachedObjects)
                {
                    if (foundQueued) break;
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                    if constexpr (kCacheAttachmentOwnerHierarchy)
                    {
                        if (attRoot->getChildren().empty())
                        {
                            checkObj(attRoot.get());
                            continue;
                        }
                        auto foundBr = sAttachmentBranches.find(attRoot.get());
                        if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                        {
                            const auto& brNodes = foundBr->second.nodes;
                            for (std::size_t ni = 0u; ni < brNodes.size() && !foundQueued;)
                            {
                                const LLViewerObject* brObj = brNodes[ni].object;
                                if (!brObj || brObj->isDead() || brObj->isHUDAttachment())
                                {
                                    ni = brNodes[ni].end;
                                    continue;
                                }
                                checkObj(brObj);
                                ++ni;
                            }
                            continue;
                        }
                    }
                    sRebuildCheckStack.clear();
                    sRebuildCheckStack.push_back(attRoot.get());
                    while (!sRebuildCheckStack.empty() && !foundQueued)
                    {
                        const LLViewerObject* curAtt = sRebuildCheckStack.back();
                        sRebuildCheckStack.pop_back();
                        checkObj(curAtt);
                        for (const LLPointer<LLViewerObject>& childObj : curAtt->getChildren())
                        {
                            if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                            {
                                sRebuildCheckStack.push_back(childObj.get());
                            }
                        }
                    }
                }
            }
            return foundQueued;
        };
        auto avatarNeedsColdAsyncRiggedPack = [&](
            const LLVOAvatar* avatarp,
            U32 avLocalId,
            bool& outAnyRebuildQueued) noexcept -> bool {
            outAnyRebuildQueued = false;
            if (!avatarp || avatarp->isDead() || avLocalId == 0u) return false;
            struct HotRiggedFaceKey
            {
                std::uint64_t vboSerial = 0u;
                std::uint32_t vboEpoch = 0u;
                std::uint32_t vStart = 0u;
                std::uint32_t vCount = 0u;
                bool operator==(const HotRiggedFaceKey& o) const noexcept
                {
                    return vboSerial == o.vboSerial &&
                           vboEpoch == o.vboEpoch &&
                           vStart == o.vStart &&
                           vCount == o.vCount;
                }
            };
            struct HotRiggedFaceKeyHash
            {
                std::size_t operator()(const HotRiggedFaceKey& k) const noexcept
                {
                    std::uint64_t h = k.vboSerial;
                    h ^= static_cast<std::uint64_t>(k.vboEpoch) * 0x9e3779b97f4a7c15ULL;
                    h ^= (static_cast<std::uint64_t>(k.vStart) << 32u) | static_cast<std::uint64_t>(k.vCount);
                    h ^= h >> 33u;
                    h *= 0xff51afd7ed558ccdULL;
                    h ^= h >> 33u;
                    return static_cast<std::size_t>(h);
                }
            };
            static thread_local std::unordered_set<HotRiggedFaceKey, HotRiggedFaceKeyHash> sHotKeySet;
            sHotKeySet.clear();
            auto itOwn = sRiggedOwnerSliceKeys.find(avLocalId);
            if (itOwn != sRiggedOwnerSliceKeys.end())
            {
                sHotKeySet.reserve(itOwn->second.size());
                for (const std::uint64_t sKey : itOwn->second)
                {
                    auto itSl = sRiggedSliceCache.find(sKey);
                    if (itSl == sRiggedSliceCache.end()) continue;
                    const D3D12CachedRiggedSlice& rSl = itSl->second;
                    if (rSl.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                        rSl.emittedIndexCount >= 3u &&
                        rSl.vboSerial != 0u)
                    {
                        sHotKeySet.insert(HotRiggedFaceKey{
                            rSl.vboSerial, rSl.vboEpoch, rSl.vStart, riggedSliceSourceVertexCount(rSl)});
                    }
                }
            }
            bool anyColdRiggedFace = false;
            auto inspectObj = [&](const LLViewerObject* attObj) noexcept {
                if ((anyColdRiggedFace && outAnyRebuildQueued) ||
                    !attObj || attObj->isDead() || attObj->isHUDAttachment() ||
                    attObj->getPCode() != LL_PCODE_VOLUME)
                {
                    return;
                }
                const LLVOVolume* vov = fastAsVolume(const_cast<LLViewerObject*>(attObj));
                const LLDrawable* d = attObj->mDrawable.get();
                if (!vov || !d || d->isDead() || d->isState(LLDrawable::FORCE_INVISIBLE))
                {
                    return;
                }
                const bool objIsRig = vov->isRiggedMesh() || d->isState(LLDrawable::RIGGED);
                if (objIsRig && d->isState(LLDrawable::REBUILD_VOLUME | LLDrawable::REBUILD_GEOMETRY))
                {
                    outAnyRebuildQueued = true;
                    anyColdRiggedFace = true;
                }
                if (anyColdRiggedFace) return;
                if (vov->isMesh() && (vov->getVolume() == nullptr || !vov->getVolume()->isMeshAssetLoaded()))
                {
                    return;
                }
                const auto& faceList = d->getFaces();
                for (S32 fi = 0; fi < static_cast<S32>(faceList.size()); ++fi)
                {
                    const LLFace* f = faceList[fi];
                    if (!f || !f->hasGeometry()) continue;
                    const bool faceIsRig = objIsRig || f->mSkinInfo.notNull() || f->isState(LLFace::RIGGED);
                    if (!faceIsRig) continue;
                    const LLVertexBuffer* vb = f->getVertexBuffer();
                    const U32 vCnt = f->getGeomCount();
                    const U32 iCnt = f->getIndicesCount();
                    // Round 26: a hidden face never gets a vertex buffer and is never packed; it
                    // made every promotion of a mesh body with alpha cuts a cold transition.
                    if (!vb && isAttachmentFaceIntentionallyHidden(attObj, f, fi)) continue;
                    if (!vb || vCnt < 3u || iCnt < 3u)
                    {
                        anyColdRiggedFace = true;
                        return;
                    }
                    std::uint64_t vbSer = 0u;
                    std::uint32_t vbEp = 0u;
                    firedodoQueryVertexBufferSerialAndEpoch(vb, vbSer, vbEp);
                    const U32 vSt = f->getGeomStart();
                    const bool matchedHot =
                        (vbSer != 0u) &&
                        !sHotKeySet.empty() &&
                        (sHotKeySet.find(HotRiggedFaceKey{vbSer, vbEp, vSt, vCnt}) != sHotKeySet.end());
                    if (!matchedHot)
                    {
                        anyColdRiggedFace = true;
                        return;
                    }
                }
            };
            static thread_local std::vector<const LLViewerObject*> sColdCheckStack;
            for (const auto& attPair : avatarp->mAttachmentPoints)
            {
                if (anyColdRiggedFace && outAnyRebuildQueued) break;
                if (!attPair.second || attPair.second->getIsHUDAttachment()) continue;
                for (const LLPointer<LLViewerObject>& attRoot : attPair.second->mAttachedObjects)
                {
                    if (anyColdRiggedFace && outAnyRebuildQueued) break;
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                    if constexpr (kCacheAttachmentOwnerHierarchy)
                    {
                        if (attRoot->getChildren().empty())
                        {
                            inspectObj(attRoot.get());
                            continue;
                        }
                        auto foundBr = sAttachmentBranches.find(attRoot.get());
                        if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                        {
                            const auto& brNodes = foundBr->second.nodes;
                            for (std::size_t ni = 0u; ni < brNodes.size() && !(anyColdRiggedFace && outAnyRebuildQueued);)
                            {
                                const LLViewerObject* brObj = brNodes[ni].object;
                                if (!brObj || brObj->isDead() || brObj->isHUDAttachment())
                                {
                                    ni = brNodes[ni].end;
                                    continue;
                                }
                                inspectObj(brObj);
                                ++ni;
                            }
                            continue;
                        }
                    }
                    sColdCheckStack.clear();
                    sColdCheckStack.push_back(attRoot.get());
                    while (!sColdCheckStack.empty() && !(anyColdRiggedFace && outAnyRebuildQueued))
                    {
                        const LLViewerObject* curAtt = sColdCheckStack.back();
                        sColdCheckStack.pop_back();
                        inspectObj(curAtt);
                        for (const LLPointer<LLViewerObject>& childObj : curAtt->getChildren())
                        {
                            if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                            {
                                sColdCheckStack.push_back(childObj.get());
                            }
                        }
                    }
                }
            }
            return anyColdRiggedFace;
        };
        if (asyncRiggedPackAllowedForRemote)
        {
            auto& asyncPackerPre = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
            U32 plannedCommitVerts = 0u;
            U32 plannedCommitIndices = 0u;
            U64 plannedCommitBytes = 0u;
            U32 frameRigDiscoveryStarts = 0u;
            auto evaluatePreStep2aAsyncHold = [&](std::size_t di) {
                auto& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready ||
                    dec.culledOffFrustum || dec.avLocalId == 0u ||
                    (dec.avatarp && dec.avatarp->isControlAvatar()))
                {
                    return;
                }
                if (dec.suppress3DInMainView || (!dec.resume3D && !asyncPackerPre.hasAnyActiveTransitionOrBatch()))
                {
                    return;
                }
                const bool hasReadyProxyFallback =
                    animatedProxyModeOn && !dec.useAnimatedProxy && dec.hasReadyAnimatedProxy;
                if ((!dec.hasValidGpuImpostor && !hasReadyProxyFallback) || hasPreviousMainAvatarMesh(dec, frameNum))
                {
                    // A queued batch can belong to a live mesh even if a cached tile
                    // exists. Keep its previous 3D draws until upload is admitted.
                    if (asyncPackerPre.hasActiveBatch(dec.avLocalId, sRiggedBindArenaGeneration))
                    {
                        if (asyncPackerPre.hasPendingBatch(dec.avLocalId, sRiggedBindArenaGeneration, frameNum))
                        {
                            noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "rig-pack-pending");
                            asyncPackerPre.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                            sPreStep2aAsyncHeldAvIds.insert(dec.avLocalId);
                            dec.deferredAsyncRigUpload = true;
                            // Round 46/140: when an avatar has no impostor fallback and was already
                            // drawn in 3D, keep its existing 3D slices visible instead of hiding it;
                            // if it has a ready Animated Proxy fallback, hold it on the live proxy!
                            if (hasReadyProxyFallback)
                            {
                                dec.useAnimatedProxy = true;
                                dec.emitImpostorBillboard = false;
                                dec.ditherCoverageImpostor = 0u;
                                dec.suppress3DInMainView = true;
                                dec.ditherCoverage3D = 0u;
                            }
                            else if (dec.hasValidGpuImpostor || !hasPreviousMainAvatarMesh(dec, frameNum))
                            {
                                dec.suppress3DInMainView = true;
                                dec.ditherCoverage3D = 0u;
                            }
                        }
                        else if (asyncPackerPre.isBatchReady(dec.avLocalId, sRiggedBindArenaGeneration))
                        {
                            U32 batchVerts = 0u;
                            U32 batchIndices = 0u;
                            if (asyncPackerPre.getReadyBatchTotals(
                                    dec.avLocalId, sRiggedBindArenaGeneration, batchVerts, batchIndices) &&
                                canAdmitRiggedBatchCommit(
                                    dec.avatarp,
                                    batchVerts,
                                    batchIndices,
                                    plannedCommitVerts,
                                    plannedCommitIndices,
                                    plannedCommitBytes))
                            {
                                const U64 batchBytes =
                                    static_cast<U64>(batchVerts) * sizeof(GpuRiggedBindVertex64) +
                                    static_cast<U64>(batchIndices) * sizeof(U32);
                                plannedCommitVerts += batchVerts;
                                plannedCommitIndices += batchIndices;
                                plannedCommitBytes += batchBytes;
                                sFrameAdmittedUploadAvatarIds.insert(dec.avLocalId);
                                sPreStep2aAsyncHeldAvIds.insert(dec.avLocalId);
                                asyncPackerPre.markCommitAdmittedForFrame(dec.avLocalId, frameNum);
                            }
                            else
                            {
                                noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "rig-upload-budget");
                                (void)asyncPackerPre.transitionPhase(dec.avLocalId, sRiggedBindArenaGeneration, frameNum);
                                asyncPackerPre.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                                sPreStep2aAsyncHeldAvIds.insert(dec.avLocalId);
                                dec.deferredAsyncRigUpload = true;
                                if (hasReadyProxyFallback)
                                {
                                    dec.useAnimatedProxy = true;
                                    dec.emitImpostorBillboard = false;
                                    dec.ditherCoverageImpostor = 0u;
                                    dec.suppress3DInMainView = true;
                                    dec.ditherCoverage3D = 0u;
                                }
                                else if (dec.hasValidGpuImpostor || !hasPreviousMainAvatarMesh(dec, frameNum))
                                {
                                    dec.suppress3DInMainView = true;
                                    dec.ditherCoverage3D = 0u;
                                }
                            }
                        }
                        else
                        {
                            asyncPackerPre.cancelAvatarTransition(dec.avLocalId);
                        }
                    }
                    else
                    {
                        asyncPackerPre.cancelAvatarTransition(dec.avLocalId);
                    }
                    return;
                }
                CrowdAvatarImpostorRecord& rec = getFrameAvatarRec(di);
                const bool slotValid =
                    !hasReadyProxyFallback &&
                    (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                     rec.activeEpoch != 0u &&
                     firedodoQueryD3D12AvatarImpostorSlotValid(rec.activeSlot, rec.activeEpoch));
                if (!hasReadyProxyFallback && !slotValid)
                {
                    asyncPackerPre.cancelAvatarTransition(dec.avLocalId);
                    return;
                }
                auto holdOnImpostorPreStep2a = [&](bool markDeferredNow, const char* reason, bool proxyDiscovery = false) {
                    noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, reason);
                    if (hasReadyProxyFallback)
                    {
                        dec.useAnimatedProxy = true;
                        dec.proxyDiscoveryHold = proxyDiscovery;
                        dec.suppress3DInMainView = true;
                        dec.emitImpostorBillboard = false;
                        dec.ditherCoverage3D = 0u;
                        dec.ditherCoverageImpostor = 0u;
                    }
                    else
                    {
                        dec.impostorAtlasSlot = rec.activeSlot;
                        dec.impostorAtlasEpoch = rec.activeEpoch;
                        dec.suppress3DInMainView = true;
                        dec.emitImpostorBillboard = true;
                        dec.ditherCoverage3D = 0u;
                        dec.ditherCoverageImpostor = 255u;
                    }
                    sPreStep2aAsyncHeldAvIds.insert(dec.avLocalId);
                    if (markDeferredNow)
                    {
                        asyncPackerPre.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                    }
                };
                auto phase = asyncPackerPre.transitionPhase(dec.avLocalId, sRiggedBindArenaGeneration, frameNum);
                if (dec.resume3D && phase == firedodo_rigged_async_pack::ImpostorTransitionPhase::None)
                {
                    bool anyRebuildQueued = false;
                    if (avatarNeedsColdAsyncRiggedPack(dec.avatarp, dec.avLocalId, anyRebuildQueued))
                    {
                        asyncPackerPre.beginImpostorTransition(
                            dec.avLocalId, sRiggedBindArenaGeneration, frameNum, anyRebuildQueued);
                        phase = asyncPackerPre.transitionPhase(dec.avLocalId, sRiggedBindArenaGeneration, frameNum);
                    }
                }
                if (phase == firedodo_rigged_async_pack::ImpostorTransitionPhase::WakeHold)
                {
                    holdOnImpostorPreStep2a(true, "rig-rebuild", false);
                }
                else if (phase == firedodo_rigged_async_pack::ImpostorTransitionPhase::PendingDiscovery)
                {
                    // Round 141: LLPipeline::updateGeom() is time-sliced (4 ms) and often takes
                    // 2-6 frames to rebuild 40-100 attachment drawables after exiting settled Animated
                    // Proxy suppression. Keep holding on the live Animated Proxy (bounded <= 12f)
                    // while rigged drawables still have queued rebuilds or missing non-hidden VBOs,
                    // instead of running empty PendingDiscovery on Frame N+1 and blinking at 2-4 m!
                    bool holdWakeForPendingRebuild = false;
                    if (hasReadyProxyFallback && dec.avatarp != nullptr)
                    {
                        const bool withinRebuildHoldCap =
                            !rec.hasAsyncTransitionHoldStart ||
                            (frameNum >= rec.asyncTransitionHoldStartFrame &&
                             (frameNum - rec.asyncTransitionHoldStartFrame) < 12u);
                        if (withinRebuildHoldCap)
                        {
                            if (hasQueuedRiggedDrawableRebuild(dec.avatarp))
                            {
                                holdWakeForPendingRebuild = true;
                            }
                            else
                            {
                                auto hasUnbuiltRiggedFace = [&]() noexcept -> bool {
                                    static thread_local std::vector<const LLViewerObject*> sUnbuiltCheckStack;
                                    auto checkObjUnbuilt = [](const LLViewerObject* attObj) noexcept -> bool {
                                        if (!attObj || attObj->isDead() || attObj->isHUDAttachment() ||
                                            attObj->getPCode() != LL_PCODE_VOLUME)
                                        {
                                            return false;
                                        }
                                        const LLVOVolume* vov = fastAsVolume(const_cast<LLViewerObject*>(attObj));
                                        const LLDrawable* d = attObj->mDrawable.get();
                                        if (!vov || !d || d->isDead() || d->isState(LLDrawable::FORCE_INVISIBLE))
                                        {
                                            return false;
                                        }
                                        const bool objIsRig = vov->isRiggedMesh() || d->isState(LLDrawable::RIGGED);
                                        if (!objIsRig || !vov->isMesh())
                                        {
                                            return false;
                                        }
                                        const LLVolume* vol = vov->getVolume();
                                        if (!vol || !vol->isMeshAssetLoaded())
                                        {
                                            return false;
                                        }
                                        const auto& faceList = d->getFaces();
                                        if (faceList.empty() && vol->getNumVolumeFaces() > 0)
                                        {
                                            return true;
                                        }
                                        for (S32 fi = 0; fi < static_cast<S32>(faceList.size()); ++fi)
                                        {
                                            const LLFace* f = faceList[fi];
                                            if (!f || !f->hasGeometry()) continue;
                                            if (f->getVertexBuffer() != nullptr && f->getGeomCount() >= 3u &&
                                                f->getIndicesCount() >= 3u)
                                            {
                                                continue;
                                            }
                                            if (isAttachmentFaceIntentionallyHidden(attObj, f, fi)) continue;
                                            return true;
                                        }
                                        return false;
                                    };
                                    for (const auto& attPair : dec.avatarp->mAttachmentPoints)
                                    {
                                        if (!attPair.second || attPair.second->getIsHUDAttachment()) continue;
                                        for (const LLPointer<LLViewerObject>& attRoot : attPair.second->mAttachedObjects)
                                        {
                                            if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                                            if constexpr (kCacheAttachmentOwnerHierarchy)
                                            {
                                                if (attRoot->getChildren().empty())
                                                {
                                                    if (checkObjUnbuilt(attRoot.get())) return true;
                                                    continue;
                                                }
                                                auto foundBr = sAttachmentBranches.find(attRoot.get());
                                                if (foundBr != sAttachmentBranches.end() &&
                                                    foundBr->second.rootId == attRoot->getID())
                                                {
                                                    const auto& brNodes = foundBr->second.nodes;
                                                    for (std::size_t ni = 0u; ni < brNodes.size();)
                                                    {
                                                        const LLViewerObject* brObj = brNodes[ni].object;
                                                        if (!brObj || brObj->isDead() || brObj->isHUDAttachment())
                                                        {
                                                            ni = brNodes[ni].end;
                                                            continue;
                                                        }
                                                        if (checkObjUnbuilt(brObj)) return true;
                                                        ++ni;
                                                    }
                                                    continue;
                                                }
                                            }
                                            sUnbuiltCheckStack.clear();
                                            sUnbuiltCheckStack.push_back(attRoot.get());
                                            while (!sUnbuiltCheckStack.empty())
                                            {
                                                const LLViewerObject* curAtt = sUnbuiltCheckStack.back();
                                                sUnbuiltCheckStack.pop_back();
                                                if (checkObjUnbuilt(curAtt)) return true;
                                                for (const LLPointer<LLViewerObject>& childObj : curAtt->getChildren())
                                                {
                                                    if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                                                    {
                                                        sUnbuiltCheckStack.push_back(childObj.get());
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    return false;
                                };
                                holdWakeForPendingRebuild = hasUnbuiltRiggedFace();
                            }
                        }
                    }
                    if (holdWakeForPendingRebuild)
                    {
                        asyncPackerPre.beginImpostorTransition(
                            dec.avLocalId, sRiggedBindArenaGeneration, frameNum, true);
                        holdOnImpostorPreStep2a(true, "rig-rebuild", false);
                    }
                    else if (!gHeadlessClient && frameRigDiscoveryStarts >= 1u)
                    {
                        // Paket E: Pace simultaneous Proxy/Impostor -> 3D discovery snapshots to
                        // 1 avatar/frame in interactive mode so walking into a 67-avatar cluster
                        // does not copy 50-100 MB of raw VBO slabs on the main thread in one frame
                        // (holds remaining avatars seamlessly on their live Animated Proxy/Impostor).
                        asyncPackerPre.beginImpostorTransition(
                            dec.avLocalId, sRiggedBindArenaGeneration, frameNum, true);
                        holdOnImpostorPreStep2a(true, "rig-discovery-paced", false);
                    }
                    else
                    {
                        ++frameRigDiscoveryStarts;
                        // Suppress Step-2a unrigged draws on discovery frame; Step-2bAv runs rigged
                        // discovery and lockstep compaction keeps ONLY the 2D impostor or live Animated Proxy visible.
                        holdOnImpostorPreStep2a(false, "rig-discovery", true);
                    }
                }
                else if (phase == firedodo_rigged_async_pack::ImpostorTransitionPhase::PackingOrCommitting)
                {
                    if (asyncPackerPre.hasPendingBatch(dec.avLocalId, sRiggedBindArenaGeneration, frameNum))
                    {
                        holdOnImpostorPreStep2a(true, "rig-pack-pending");
                    }
                    else if (asyncPackerPre.isBatchReady(dec.avLocalId, sRiggedBindArenaGeneration))
                    {
                        U32 batchVerts = 0u;
                        U32 batchIndices = 0u;
                        if (asyncPackerPre.getReadyBatchTotals(
                                dec.avLocalId, sRiggedBindArenaGeneration, batchVerts, batchIndices) &&
                            canAdmitRiggedBatchCommit(
                                dec.avatarp,
                                batchVerts,
                                batchIndices,
                                plannedCommitVerts,
                                plannedCommitIndices,
                                plannedCommitBytes))
                        {
                            const U64 batchBytes =
                                static_cast<U64>(batchVerts) * sizeof(GpuRiggedBindVertex64) +
                                static_cast<U64>(batchIndices) * sizeof(U32);
                            plannedCommitVerts += batchVerts;
                            plannedCommitIndices += batchIndices;
                            plannedCommitBytes += batchBytes;
                            sFrameAdmittedUploadAvatarIds.insert(dec.avLocalId);
                            sPreStep2aAsyncHeldAvIds.insert(dec.avLocalId);
                            asyncPackerPre.markCommitAdmittedForFrame(dec.avLocalId, frameNum);
                        }
                        else
                        {
                            holdOnImpostorPreStep2a(true, "rig-upload-budget");
                        }
                    }
                    else
                    {
                        asyncPackerPre.cancelAvatarTransition(dec.avLocalId);
                    }
                }
            };
            // Age priority follows a near promotion through its final GPU upload.
            for (const std::uint16_t rankedDecIdx : sPromotionOrder)
            {
                evaluatePreStep2aAsyncHold(rankedDecIdx);
            }
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                const auto& dec = sRoFrameAvatarDecisions[di];
                if (!dec.isSelf && dec.avLocalId != 0u &&
                    !sPreStep2aAsyncHeldAvIds.contains(dec.avLocalId) &&
                    asyncPackerPre.isInImpostorTransition(dec.avLocalId, sRiggedBindArenaGeneration))
                {
                    evaluatePreStep2aAsyncHold(di);
                }
            }
        }

        if (!sBakeCandidateDecIndices.empty())
        {
            std::sort(
                sBakeCandidateDecIndices.begin(),
                sBakeCandidateDecIndices.end(),
                [](std::uint16_t ia, std::uint16_t ib) noexcept {
                    const auto& a = sRoFrameAvatarDecisions[ia];
                    const auto& b = sRoFrameAvatarDecisions[ib];
                    if (a.bakePriorityScore != b.bakePriorityScore) return a.bakePriorityScore > b.bakePriorityScore;
                    if (a.distSq != b.distSq) return a.distSq < b.distSq;
                    return a.uuidLo < b.uuidLo;
                });
            const bool allowArrivalBakeBurst = (sRiggedArrivalBurstFrames <= 64u);
            const U32 maxCameraAngleRebakes =
                firedodo_d3d12_avatar_impostor::computeMaxCameraAngleRebakesPerFrame(
                    !gHeadlessClient, coldUnbakedImpostorNeededCount);
            const U32 maxSteadyImpostorRebakes = maxCameraAngleRebakes;
            const U32 classicMaxBakes =
                firedodo_d3d12_hybrid_impostor::classicArrivalMaxBakesPerFrame(
                    !gHeadlessClient,
                    generatedLodMode,
                    sActive3DCrowdCountThisFrame,
                    coldUnbakedImpostorNeededCount,
                    hybridCfg.classicKeep3DWhileBakingEnabled);
            const U32 baseMaxBakesThisFrame =
                firedodo_d3d12_hybrid_impostor::applyHybridArrivalMaxBakesBoost(
                    classicMaxBakes,
                    !gHeadlessClient,
                    hybridDistantImpostorsActive,
                    coldUnbakedImpostorNeededCount,
                    hybridCfg.classicKeep3DWhileBakingEnabled);
            const U32 maxBakesThisFrame = std::max(baseMaxBakesThisFrame, maxCameraAngleRebakes);
            if (!gHeadlessClient && (!generatedLodMode || hybridDistantImpostorsActive) &&
                hybridCfg.classicKeep3DWhileBakingEnabled &&
                sActive3DCrowdCountThisFrame >= 12u &&
                coldUnbakedImpostorNeededCount >= firedodo_d3d12_hybrid_impostor::kClassicArrivalColdThreshold)
            {
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.classicArrivalBoostFrames.fetch_add(
                    1u, std::memory_order_relaxed);
            }
            constexpr U64 kMaxSteadyBakeRiggedVertsPerFrame = 260000u;
            U32 scheduledBakes = 0u;
            U32 scheduledPreBakeWakes = 0u;
            U32 scheduledSteadyRebakes = 0u;
            U32 scheduledAngleRebakes = 0u;
            U64 scheduledBakeRiggedVerts = 0u;
            // Round 23: staging seats in use (see holdsStagedFirstBakeSeat); fewer when the rigged
            // arena is nearly full, where any additional staged outfit forces evictions.
            const U32 maxStagedFirstBakeSeats =
                isColdAvatarRiggedArenaNearFull() ? 2u : kMaxConcurrentStagedFirstBakes;
            U32 stagedFirstBakeSeatsUsed = 0u;
            U32 stagedFirstBakesQueued = 0u;
            for (std::size_t si = 1u; si < sRoFrameAvatarDecisions.size(); ++si)
            {
                const auto& seatDec = sRoFrameAvatarDecisions[si];
                if (opensStagedFirstBake(seatDec) && holdsStagedFirstBakeSeat(seatDec, frameNum))
                {
                    ++stagedFirstBakeSeatsUsed;
                }
            }
            static U32 nextBakeEpoch = 0u;
            for (std::uint16_t decIdx : sBakeCandidateDecIndices)
            {
                if (scheduledBakes >= maxBakesThisFrame)
                {
                    break;
                }
                auto& dec = sRoFrameAvatarDecisions[decIdx];
                if (dec.avLocalId != 0u && sPreStep2aAsyncHeldAvIds.contains(dec.avLocalId))
                {
                    continue;
                }
                if (dec.hasValidGpuImpostor && scheduledSteadyRebakes >= maxSteadyImpostorRebakes)
                {
                    continue;
                }
                if (dec.bakeReasonCameraAngleOnly && scheduledAngleRebakes >= maxCameraAngleRebakes)
                {
                    continue;
                }
                CrowdAvatarImpostorRecord& rec = getFrameAvatarRec(decIdx);
                if (dec.inUploadCapBackoff || rec.uploadCapBackoffUntilFrame > frameNum)
                {
                    continue;
                }
                if (asyncRiggedPackAllowedForRemote &&
                    dec.avLocalId != 0u &&
                    firedodo_rigged_async_pack::RiggedAsyncPacker::instance().hasPendingBatch(
                        dec.avLocalId, sRiggedBindArenaGeneration, frameNum))
                {
                    continue;
                }
                const U64 bakeVertBudgetCap = (!dec.hasValidGpuImpostor && coldUnbakedImpostorNeededCount > 0u)
                    ? static_cast<U64>(kMaxRiggedBindUploadVertsPerFrame)
                    : ((dec.bakeReasonCameraAngleOnly && !gHeadlessClient && coldUnbakedImpostorNeededCount == 0u)
                           ? 780000ull
                           : kMaxSteadyBakeRiggedVertsPerFrame);
                if (!allowArrivalBakeBurst &&
                    scheduledBakes > 0u &&
                    (scheduledBakeRiggedVerts + static_cast<U64>(rec.cachedRiggedVertCount)) >
                        bakeVertBudgetCap)
                {
                    continue;
                }
                // Round 23: a new staged first bake needs a free seat; it otherwise keeps its place
                // in the first-coverage order (its waiting age keeps growing) for a later frame.
                if (opensStagedFirstBake(dec) && !holdsStagedFirstBakeSeat(dec, frameNum))
                {
                    if (stagedFirstBakeSeatsUsed >= maxStagedFirstBakeSeats)
                    {
                        ++stagedFirstBakesQueued;
                        continue;
                    }
                    ++stagedFirstBakeSeatsUsed;
                }
                const bool skipAngleOnlyPreBakeWake =
                    firedodo_d3d12_avatar_impostor::shouldSkipAngleOnlyPreBakeWake(
                        dec.bakeReasonCameraAngleOnly,
                        dec.hasActiveCompleteImpostor,
                        rec.rejectedIncompleteEpoch,
                        rec.lastObservedUnreadyTextures,
                        rec.lastObservedIncompleteMesh,
                        rec.uploadCapAbortStreak) ||
                    firedodo_d3d12_avatar_impostor::shouldSkipInteractiveDirectAngleWake(
                        !gHeadlessClient,
                        dec.bakeReasonCameraAngleOnly,
                        dec.hasValidGpuImpostor,
                        rec.rejectedIncompleteEpoch,
                        rec.rejectedIncompleteMesh,
                        rec.uploadCapAbortStreak);
                const bool wasSuppressedPrevFrame =
                    !skipAngleOnlyPreBakeWake &&
                    (dec.avatarp != nullptr) && firedodoIsAvatarD3D12Suppressed3D(dec.avatarp->getID());
                firedodo_d3d12_avatar_impostor::PreBakeUnsuppressState preBakeState{rec.preBakeUnsuppressFrame};
                const auto preBakeDecision = firedodo_d3d12_avatar_impostor::evaluatePreBakeUnsuppress(
                    wasSuppressedPrevFrame, dec.isJellyDoll, frameNum, preBakeState);
                rec.preBakeUnsuppressFrame = preBakeState.unsuppressFrame;
                if (preBakeDecision ==
                    firedodo_d3d12_avatar_impostor::PreBakeWakeDecision::UnsuppressAndDeferOneFrame)
                {
                    const U32 classicMaxPreBakeWakes =
                        firedodo_d3d12_hybrid_impostor::classicArrivalMaxPreBakeWakes(
                            !gHeadlessClient,
                            generatedLodMode,
                            allowArrivalBakeBurst,
                            coldUnbakedImpostorNeededCount,
                            hybridCfg.classicKeep3DWhileBakingEnabled);
                    const U32 maxPreBakeWakes =
                        firedodo_d3d12_hybrid_impostor::applyHybridArrivalMaxPreBakeWakesBoost(
                            classicMaxPreBakeWakes,
                            !gHeadlessClient,
                            hybridDistantImpostorsActive,
                            coldUnbakedImpostorNeededCount,
                            hybridCfg.classicKeep3DWhileBakingEnabled);
                    if (scheduledPreBakeWakes < maxPreBakeWakes)
                    {
                        dec.preBakeUnsuppressThisFrame = true;
                        ++scheduledPreBakeWakes;
                    }
                    else
                    {
                        rec.preBakeUnsuppressFrame = 0u;
                    }
                    continue;
                }
                // A zero-draw GPU job may never publish. Retire its timed-out pending
                // reservation before allocating the retry, even if the atlas is full.
                if (rec.pendingSlot < kFiredodoAvatarImpostorMaxSlots)
                {
                    sCrowdImpostorTracker.releaseSlot(rec.pendingSlot);
                    rec.pendingSlot = 0xFFFFFFFFu;
                    rec.pendingEpoch = 0u;
                    rec.hasPendingBakeCameraBasis = false;
                    rec.pendingBakeWasCameraAngleOnly = false;
                }
                const U32 targetSlot = sCrowdImpostorTracker.allocateSlot(
                    dec.uuidLo, dec.uuidHi, frameNum, rec.activeSlot);
                if (targetSlot >= kFiredodoAvatarImpostorMaxSlots)
                {
                    continue;
                }
                if (dec.hasValidGpuImpostor)
                {
                    ++scheduledSteadyRebakes;
                }
                // A late bake for a recycled slot must not satisfy another avatar's first bake.
                if (++nextBakeEpoch == 0u) ++nextBakeEpoch;
                rec.desiredEpoch = nextBakeEpoch;
                rec.pendingSlot = targetSlot;
                rec.pendingEpoch = rec.desiredEpoch;
                rec.pendingScheduledFrame = frameNum;
                sReservedImpostorBakeOrder.push_back(decIdx);
                dec.isBakingImpostorThisFrame = true;
                dec.bakeTargetSlot = targetSlot;
                dec.bakeTargetEpoch = rec.pendingEpoch;
                if (dec.bakeReasonCameraAngleOnly)
                {
                    ++scheduledAngleRebakes;
                    firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesScheduled.fetch_add(
                        1u, std::memory_order_relaxed);
                }
                if (dec.bakeReasonIncompleteMesh)
                {
                    sFas18Telemetry.impostorIncompleteBakeRebakesTotal.fetch_add(1u, std::memory_order_relaxed);
                }
                scheduledBakeRiggedVerts += static_cast<U64>(rec.cachedRiggedVertCount);
                ++scheduledBakes;
                if (avatarProfile) ++avatarProfile->bakesScheduled;
            }
            // Round 76: Dedicated reserved interactive camera-angle rebake pass.
            // Prevents 1-7 stuck distant coldNeed avatars or 40+ incomplete-tex retries from
            // starving live camera orbiting to 0 angle rebakes/frame. Strictly 0 in headless W21.
            const U32 reservedAngleTarget =
                firedodo_d3d12_avatar_impostor::computeReservedInteractiveAngleRebakes(
                    !gHeadlessClient, coldUnbakedImpostorNeededCount);
            if (reservedAngleTarget > 0u &&
                scheduledAngleRebakes < reservedAngleTarget &&
                scheduledBakes < kFiredodoAvatarImpostorMaxBakesPerFrame)
            {
                U64 reservedAngleVerts = 0u;
                for (std::uint16_t decIdx : sBakeCandidateDecIndices)
                {
                    if (scheduledAngleRebakes >= reservedAngleTarget ||
                        scheduledBakes >= kFiredodoAvatarImpostorMaxBakesPerFrame)
                    {
                        break;
                    }
                    auto& dec = sRoFrameAvatarDecisions[decIdx];
                    if (!dec.bakeReasonCameraAngleOnly ||
                        dec.isBakingImpostorThisFrame ||
                        dec.preBakeUnsuppressThisFrame)
                    {
                        continue;
                    }
                    if (dec.avLocalId != 0u && sPreStep2aAsyncHeldAvIds.contains(dec.avLocalId))
                    {
                        continue;
                    }
                    CrowdAvatarImpostorRecord& rec = getFrameAvatarRec(decIdx);
                    if (dec.inUploadCapBackoff || rec.uploadCapBackoffUntilFrame > frameNum)
                    {
                        continue;
                    }
                    if (asyncRiggedPackAllowedForRemote &&
                        dec.avLocalId != 0u &&
                        firedodo_rigged_async_pack::RiggedAsyncPacker::instance().hasPendingBatch(
                            dec.avLocalId, sRiggedBindArenaGeneration, frameNum))
                    {
                        continue;
                    }
                    if (scheduledAngleRebakes > 0u &&
                        (reservedAngleVerts + static_cast<U64>(rec.cachedRiggedVertCount)) > 780000ull)
                    {
                        continue;
                    }
                    const bool skipAngleOnlyPreBakeWake =
                        firedodo_d3d12_avatar_impostor::shouldSkipAngleOnlyPreBakeWake(
                            dec.bakeReasonCameraAngleOnly,
                            dec.hasActiveCompleteImpostor,
                            rec.rejectedIncompleteEpoch,
                            rec.lastObservedUnreadyTextures,
                            rec.lastObservedIncompleteMesh,
                            rec.uploadCapAbortStreak) ||
                        firedodo_d3d12_avatar_impostor::shouldSkipInteractiveDirectAngleWake(
                            !gHeadlessClient,
                            dec.bakeReasonCameraAngleOnly,
                            dec.hasValidGpuImpostor,
                            rec.rejectedIncompleteEpoch,
                            rec.rejectedIncompleteMesh,
                            rec.uploadCapAbortStreak);
                    const bool wasSuppressedPrevFrame =
                        !skipAngleOnlyPreBakeWake &&
                        (dec.avatarp != nullptr) && firedodoIsAvatarD3D12Suppressed3D(dec.avatarp->getID());
                    firedodo_d3d12_avatar_impostor::PreBakeUnsuppressState preBakeState{rec.preBakeUnsuppressFrame};
                    const auto preBakeDecision = firedodo_d3d12_avatar_impostor::evaluatePreBakeUnsuppress(
                        wasSuppressedPrevFrame, dec.isJellyDoll, frameNum, preBakeState);
                    rec.preBakeUnsuppressFrame = preBakeState.unsuppressFrame;
                    if (preBakeDecision ==
                        firedodo_d3d12_avatar_impostor::PreBakeWakeDecision::UnsuppressAndDeferOneFrame)
                    {
                        if (scheduledPreBakeWakes < 4u)
                        {
                            dec.preBakeUnsuppressThisFrame = true;
                            ++scheduledPreBakeWakes;
                        }
                        else
                        {
                            rec.preBakeUnsuppressFrame = 0u;
                        }
                        continue;
                    }
                    if (rec.pendingSlot < kFiredodoAvatarImpostorMaxSlots)
                    {
                        sCrowdImpostorTracker.releaseSlot(rec.pendingSlot);
                        rec.pendingSlot = 0xFFFFFFFFu;
                        rec.pendingEpoch = 0u;
                        rec.hasPendingBakeCameraBasis = false;
                        rec.pendingBakeWasCameraAngleOnly = false;
                    }
                    const U32 targetSlot = sCrowdImpostorTracker.allocateSlot(
                        dec.uuidLo, dec.uuidHi, frameNum, rec.activeSlot);
                    if (targetSlot >= kFiredodoAvatarImpostorMaxSlots)
                    {
                        continue;
                    }
                    if (++nextBakeEpoch == 0u) ++nextBakeEpoch;
                    rec.desiredEpoch = nextBakeEpoch;
                    rec.pendingSlot = targetSlot;
                    rec.pendingEpoch = rec.desiredEpoch;
                    rec.pendingScheduledFrame = frameNum;
                    sReservedImpostorBakeOrder.push_back(decIdx);
                    dec.isBakingImpostorThisFrame = true;
                    dec.bakeTargetSlot = targetSlot;
                    dec.bakeTargetEpoch = rec.pendingEpoch;
                    ++scheduledAngleRebakes;
                    ++scheduledSteadyRebakes;
                    firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesScheduled.fetch_add(
                        1u, std::memory_order_relaxed);
                    reservedAngleVerts += static_cast<U64>(rec.cachedRiggedVertCount);
                    scheduledBakeRiggedVerts += static_cast<U64>(rec.cachedRiggedVertCount);
                    ++scheduledBakes;
                    if (avatarProfile) ++avatarProfile->bakesScheduled;
                }
            }
            static thread_local U32 sLastStagingCapLogFrame = 0u;
            if (stagedFirstBakesQueued > 0u &&
                (sLastStagingCapLogFrame == 0u || frameNum - sLastStagingCapLogFrame >= 300u))
            {
                sLastStagingCapLogFrame = frameNum;
                LL_INFOS("Firedodo") << "D3D12FirstBakeStagingCap frame=" << frameNum
                    << " seats=" << stagedFirstBakeSeatsUsed << " maxSeats=" << maxStagedFirstBakeSeats
                    << " queuedSeen=" << stagedFirstBakesQueued << " scheduled=" << scheduledBakes
                    << " maxBakes=" << maxBakesThisFrame << LL_ENDL;
            }
        }

        // Bug 5 fix: Propagate ctrlOwnerAv's suppress3DInMainView and transition/bake status
        // to attached Animesh (LLControlAvatar with ctrlOwnerAv != nullptr) so animated Bento
        // wings/tails/pets NEVER render in 3D on top of an impostor or deferred owner.
        auto propagateAttachedAnimeshSuppression = [&]() {
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                auto& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || !dec.avatarp || !dec.avatarp->isControlAvatar())
                {
                    continue;
                }
                LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(dec.avatarp);
                LLVOAvatar* ctrlOwnerAv = ctrlAv ? ctrlAv->getAttachedAvatar() : nullptr;
                if (!ctrlOwnerAv || ctrlOwnerAv->isSelf())
                {
                    continue;
                }
                const FrameAvatarDecisionEntry* ownerDecPtr = nullptr;
                for (std::size_t oi = 1u; oi < sRoFrameAvatarDecisions.size(); ++oi)
                {
                    if (sRoFrameAvatarDecisions[oi].avatarp == ctrlOwnerAv)
                    {
                        ownerDecPtr = &sRoFrameAvatarDecisions[oi];
                        break;
                    }
                }
                if (ownerDecPtr != nullptr)
                {
                    const FrameAvatarDecisionEntry& ownerDec = *ownerDecPtr;
                    const bool ownerSuppressed =
                        ownerDec.isInvisible ||
                        ownerDec.isJellyDoll ||
                        ownerDec.isCloudUnready ||
                        ownerDec.culledOffFrustum ||
                        (ownerDec.suppress3DInMainView && !ownerDec.useAnimatedProxy);
                    if (ownerSuppressed)
                    {
                        dec.suppress3DInMainView = true;
                        dec.emitImpostorBillboard = false;
                        dec.ditherCoverage3D = 0u;
                        dec.ditherCoverageImpostor = 0u;
                        dec.hasCompleteReadyImpostor = ownerDec.hasCompleteReadyImpostor;
                        dec.hasActiveCompleteImpostor = ownerDec.hasActiveCompleteImpostor;
                        dec.preBakeUnsuppressThisFrame = ownerDec.preBakeUnsuppressThisFrame;
                    }
                    if (dec.avLocalId != 0u &&
                        (ownerDec.isBakingImpostorThisFrame ||
                         ownerDec.preBakeUnsuppressThisFrame ||
                         (ownerDec.avLocalId != 0u && sPreStep2aAsyncHeldAvIds.contains(ownerDec.avLocalId))))
                    {
                        sPreStep2aAsyncHeldAvIds.insert(dec.avLocalId);
                    }
                }
                else if (ctrlOwnerAv->isDead() || firedodoIsAvatarD3D12Suppressed3D(ctrlOwnerAv->getID()))
                {
                    dec.suppress3DInMainView = true;
                    dec.emitImpostorBillboard = false;
                    dec.ditherCoverage3D = 0u;
                    dec.ditherCoverageImpostor = 0u;
                }
            }
        };
        propagateAttachedAnimeshSuppression();

        // Publish lock-free 3D-suppressed avatar snapshot for cross-TU CPU skinning/LOD skip queries (#361).
        {
            constexpr float kDistantCloudSuppressMinDistSq = 1024.0f; // > 32m
            constexpr std::uint32_t kMaxDistantCloudStreamSlotsPerFrame = 12u;
            static thread_local std::size_t sDistantCloudStreamCursor = 1u;
            std::array<std::size_t, kMaxDistantCloudStreamSlotsPerFrame> activeCloudStreamDis{};
            std::uint32_t activeCloudStreamCount = 0u;
            const std::size_t decCount = sRoFrameAvatarDecisions.size();
            if (decCount > 1u)
            {
                const std::size_t nonSelfCount = decCount - 1u;
                const std::size_t cursor =
                    (sDistantCloudStreamCursor >= 1u && sDistantCloudStreamCursor < decCount)
                        ? sDistantCloudStreamCursor
                        : 1u;
                for (std::size_t step = 0u;
                     step < nonSelfCount && activeCloudStreamCount < kMaxDistantCloudStreamSlotsPerFrame;
                     ++step)
                {
                    const std::size_t probeDi = 1u + ((cursor - 1u + step) % nonSelfCount);
                    const auto& probeDec = sRoFrameAvatarDecisions[probeDi];
                    if (probeDec.isCloudUnready &&
                        !probeDec.isSelf &&
                        probeDec.avatarp != nullptr &&
                        probeDec.distSq > kDistantCloudSuppressMinDistSq)
                    {
                        activeCloudStreamDis[activeCloudStreamCount++] = probeDi;
                        sDistantCloudStreamCursor = 1u + (probeDi % nonSelfCount);
                    }
                }
            }

            // (Round 132: Animated Avatar Proxy routing moved before sColdUnbakedOverflowDecIndices /
            //  packerPostCold / evaluatePreStep2aAsyncHold / propagateAttachedAnimeshSuppression above.)

            std::uint32_t supWriteIdx = 0u;
            sSuppressedAvatarSnapshot.beginWriteBuffer(supWriteIdx);
            std::uint32_t proxySupWriteIdx = 0u;
            sSettledAnimatedProxySnapshot.beginWriteBuffer(proxySupWriteIdx);
            auto& proxyMgrSnap = firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance();
            std::uint32_t suppressedCnt = 0u;
            for (std::size_t di = 1u; di < decCount; ++di)
            {
                const auto& dec = sRoFrameAvatarDecisions[di];
                const bool heldForAsyncTransition =
                    (dec.avLocalId != 0u && sPreStep2aAsyncHeldAvIds.contains(dec.avLocalId));
                bool isStaggeredCloudStreamSlot = false;
                if (dec.isCloudUnready && dec.distSq > kDistantCloudSuppressMinDistSq)
                {
                    for (std::uint32_t si = 0u; si < activeCloudStreamCount; ++si)
                    {
                        if (activeCloudStreamDis[si] == di)
                        {
                            isStaggeredCloudStreamSlot = true;
                            break;
                        }
                    }
                }
                const bool distantCloudSuppress =
                    dec.isCloudUnready &&
                    dec.distSq > kDistantCloudSuppressMinDistSq &&
                    !isStaggeredCloudStreamSlot;
                const bool settledOffFrustumSuppress =
                    dec.culledOffFrustum &&
                    dec.avatarp != nullptr &&
                    dec.avatarp->isFullyLoaded() &&
                    !dec.isCloudUnready;
                const bool canSuppressCpuUpdate =
                    dec.isInvisible || dec.isJellyDoll || distantCloudSuppress ||
                    settledOffFrustumSuppress ||
                    (!dec.useAnimatedProxy &&
                     (dec.hasCompleteReadyImpostor || dec.hasActiveCompleteImpostor) &&
                     (dec.culledOffFrustum || dec.suppress3DInMainView));
                if (!dec.isSelf &&
                    dec.avatarp != nullptr &&
                    !dec.isBakingImpostorThisFrame &&
                    !dec.preBakeUnsuppressThisFrame &&
                    !dec.continuingUploadCapBake &&
                    !heldForAsyncTransition &&
                    canSuppressCpuUpdate)
                {
                    sSuppressedAvatarSnapshot.insertIntoWriteBuffer(supWriteIdx, dec.avatarp->getID());
                    ++suppressedCnt;
                }
                // Round 135/148: Publish settled Animated Proxies (1/32 staggered pending-mesh audit once clean).
                if (animatedProxyModeOn &&
                    dec.useAnimatedProxy &&
                    dec.hasReadyAnimatedProxy &&
                    dec.suppress3DInMainView &&
                    !dec.proxyDiscoveryHold &&
                    !dec.resume3D &&
                    !dec.isSelf &&
                    !dec.isInvisible &&
                    !dec.isJellyDoll &&
                    !dec.isCloudUnready &&
                    !dec.culledOffFrustum &&
                    !heldForAsyncTransition &&
                    !dec.isBakingImpostorThisFrame &&
                    !dec.preBakeUnsuppressThisFrame &&
                    !dec.continuingUploadCapBake &&
                    dec.avatarp != nullptr &&
                    !dec.avatarp->isControlAvatar() &&
                    dec.avatarp->isFullyLoaded())
                {
                    const auto sideIt = sAvatarPolicySideCache.find(
                        firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi});
                    const bool settledCrossfadeAtProxy =
                        (sideIt == sAvatarPolicySideCache.end()) ||
                        !sideIt->second.proxyCrossfadeInit ||
                        (sideIt->second.proxyCrossfade3DCov == 0u);
                    const auto* pEntry = proxyMgrSnap.lookupOrCreateEntryMainThread(dec.avLocalId, 0u, false);
                    if (settledCrossfadeAtProxy &&
                        pEntry != nullptr &&
                        pEntry->readyProxy != nullptr &&
                        pEntry->readyProxy->materialCount > 0u &&
                        !pEntry->buildInFlight &&
                        !pEntry->builtWithIncompleteVbos &&
                        pEntry->lastCapturedOutfitSig != 0u &&
                        pEntry->cachedOutfitSig == pEntry->lastCapturedOutfitSig &&
                        dec.attachmentDirtyEpoch == pEntry->lastCheckedDirtyEpoch &&
                        ((((frameNum + static_cast<U32>(di)) & 31u) != 0u) || !dec.avatarp->hasPendingAttachedMeshes()))
                    {
                        sSettledAnimatedProxySnapshot.insertIntoWriteBuffer(proxySupWriteIdx, dec.avatarp->getID());
                    }
                }
            }
            for (const LLUUID& farAvId : sBeyondFarSuppressedAvIds)
            {
                sSuppressedAvatarSnapshot.insertIntoWriteBuffer(supWriteIdx, farAvId);
                ++suppressedCnt;
            }
            sSuppressedAvatarSnapshot.publishWriteBuffer(supWriteIdx, static_cast<std::uint64_t>(frameNum));
            sSettledAnimatedProxySnapshot.publishWriteBuffer(proxySupWriteIdx, static_cast<std::uint64_t>(frameNum));
            if (avatarProfile) avatarProfile->suppressions += suppressedCnt;
            sFas18Telemetry.suppressed3DAvatarsSkippedCpuUpdateLastFrame.store(
                suppressedCnt, std::memory_order_relaxed);
            sFas18Telemetry.suppressed3DAvatarsSkippedCpuUpdateTotal.fetch_add(
                suppressedCnt, std::memory_order_relaxed);
        }

        const auto tAvatarWake = rosterPhaseNow();
        // Wake promoted avatars after publishing the new visibility, before skin palette prep.
        constexpr double kMaxLiveAvatarWakeMs = 3.0;
        const U32 effectiveLiveAvatarWakeCap = std::max<U32>(kMaxLiveAvatarWakesPerFrame, 6u);
        for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
        {
            const auto& dec = sRoFrameAvatarDecisions[di];
            if (dec.resume3D && !dec.culledOffFrustum && dec.avatarp != nullptr && !dec.avatarp->isControlAvatar())
            {
                sWakeResumeIndices.push_back(di);
            }
        }
        std::sort(
            sWakeResumeIndices.begin(),
            sWakeResumeIndices.end(),
            [](std::size_t a, std::size_t b) noexcept {
                const auto& left = sRoFrameAvatarDecisions[a];
                const auto& right = sRoFrameAvatarDecisions[b];
                const bool leftNeedsPromotion = left.resume3D && left.selfProximityFloorExempt;
                const bool rightNeedsPromotion = right.resume3D && right.selfProximityFloorExempt;
                if (leftNeedsPromotion != rightNeedsPromotion) return leftNeedsPromotion;
                if (leftNeedsPromotion)
                {
                    return firedodo_d3d12_avatar_impostor::nearPromotionOrderBefore(
                        firedodo_d3d12_avatar_impostor::NearPromotionOrderKey{
                            firedodo_d3d12_avatar_impostor::isCameraCoreZoom3DAvatar(left.culledOffFrustum, left.distSq),
                            left.distSq,
                            sNearPromotionAge[a],
                            left.crowdRank},
                        firedodo_d3d12_avatar_impostor::NearPromotionOrderKey{
                            firedodo_d3d12_avatar_impostor::isCameraCoreZoom3DAvatar(right.culledOffFrustum, right.distSq),
                            right.distSq,
                            sNearPromotionAge[b],
                            right.crowdRank});
                }
                return left.rankDistSq < right.rankDistSq;
            });
        bool anyPostResumeWakeHold = false;
        U32 wakesDone = 0u;
        const auto tWakeBudgetStart = !gHeadlessClient ? ClubClock::now() : ClubClock::time_point{};
        for (const std::size_t di : sWakeResumeIndices)
        {
            auto& dec = sRoFrameAvatarDecisions[di];
            const bool promotingFromImpostor = dec.resume3D && !hasPreviousMainAvatarMesh(dec, frameNum);
            if (!gHeadlessClient && wakesDone >= 1u)
            {
                const double wakeSpentMs = std::chrono::duration<double, std::milli>(
                    ClubClock::now() - tWakeBudgetStart).count();
                if (wakesDone >= effectiveLiveAvatarWakeCap || wakeSpentMs >= kMaxLiveAvatarWakeMs)
                {
                    if (!promotingFromImpostor)
                    {
                        auto& side = sAvatarPolicySideCache[firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi}];
                        side.lastNearRepairCheckFrame = 0u;
                        noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "repair-wake-budget");
                        ++frameAvatarWakesDeferred;
                        continue;
                    }
                    CrowdAvatarImpostorRecord& rec = getFrameAvatarRec(di);
                    if (animatedProxyModeOn && dec.hasReadyAnimatedProxy)
                    {
                        noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "promotion-wake-budget");
                        dec.resume3D = false;
                        rec.wasImpostorMode = true;
                        dec.useAnimatedProxy = true;
                        dec.proxyDiscoveryHold = false;
                        dec.suppress3DInMainView = true;
                        dec.emitImpostorBillboard = false;
                        dec.ditherCoverage3D = 0u;
                        dec.ditherCoverageImpostor = 0u;
                        anyPostResumeWakeHold = true;
                        ++frameAvatarWakesDeferred;
                        continue;
                    }
                    if (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                        rec.activeEpoch != 0u &&
                        firedodoQueryD3D12AvatarImpostorSlotValid(rec.activeSlot, rec.activeEpoch))
                    {
                        noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "promotion-wake-budget");
                        dec.resume3D = false;
                        rec.wasImpostorMode = true;
                        dec.impostorAtlasSlot = rec.activeSlot;
                        dec.impostorAtlasEpoch = rec.activeEpoch;
                        dec.suppress3DInMainView = true;
                        dec.emitImpostorBillboard = true;
                        dec.ditherCoverage3D = 0u;
                        dec.ditherCoverageImpostor = 255u;
                        anyPostResumeWakeHold = true;
                        ++frameAvatarWakesDeferred;
                        continue;
                    }
                }
            }
            if (!promotingFromImpostor)
            {
                auto& side = sAvatarPolicySideCache[firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi}];
                side.lastNearRepairWakeFrame = frameNum;
                noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "near-rig-repair");
            }
            else
            {
                noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "promoted-to-3d");
            }
            dec.avatarp->resumeD3D12Avatar3D(dec.distMeters, dec.rankDistSq <= kUrgentCrowdDistanceSq);
            if (!promotingFromImpostor)
            {
                // Round 25: remember the parts this near repair wake was queued for.
                commitNearRepairWake(
                    sAvatarPolicySideCache[firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi}],
                    dec.avatarp, dec.avLocalId, dec.distMeters, frameNum);
            }
            ++wakesDone;
            if (avatarProfile) ++avatarProfile->avatarWakes;
            if (avatarProfile && dec.rankDistSq <= kUrgentCrowdDistanceSq) ++avatarProfile->urgentWakes;
            const bool canHoldWakeOnProxy = animatedProxyModeOn && dec.hasReadyAnimatedProxy;
            // Round 141: Also hold on the live Animated Proxy during D3D12NearRepairWake when
            // resumeD3D12Avatar3D() just dirtied rigged VBOs and the avatar either lacks a complete
            // previous 3D mesh or has >= 8 missing rigged parts (eliminates 2-4 m near-rig-repair blinks!).
            const bool holdNearRepairOnProxy =
                !promotingFromImpostor && canHoldWakeOnProxy &&
                (!hasPreviousMainAvatarMesh(dec, frameNum) ||
                 sAvatarPolicySideCache[firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi}]
                     .nearRepairPending.missingParts >= 8u);
            if (asyncRiggedPackAllowedForRemote &&
                !dec.isSelf && !dec.isJellyDoll && !dec.isInvisible && !dec.isCloudUnready &&
                ((promotingFromImpostor && (dec.hasValidGpuImpostor || canHoldWakeOnProxy)) ||
                 holdNearRepairOnProxy) &&
                dec.avLocalId != 0u &&
                hasQueuedRiggedDrawableRebuild(dec.avatarp))
            {
                // resumeD3D12Avatar3D() just dirtied rigged VBO/LOD rebuilds that execute in
                // frame N+1's updateGeom(). Hold 1 frame on the clean 2D impostor or live Animated Proxy
                // BEFORE Step-2a so we enqueue final post-rebuild VBOs on frame N+1 with zero stale repacks.
                if (canHoldWakeOnProxy)
                {
                    noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "rig-rebuild");
                    auto& asyncPackerWake = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
                    asyncPackerWake.beginImpostorTransition(
                        dec.avLocalId, sRiggedBindArenaGeneration, frameNum, true);
                    asyncPackerWake.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                    dec.useAnimatedProxy = true;
                    dec.proxyDiscoveryHold = false;
                    dec.suppress3DInMainView = true;
                    dec.emitImpostorBillboard = false;
                    dec.ditherCoverage3D = 0u;
                    dec.ditherCoverageImpostor = 0u;
                    sPreStep2aAsyncHeldAvIds.insert(dec.avLocalId);
                    anyPostResumeWakeHold = true;
                }
                else
                {
                    CrowdAvatarImpostorRecord& rec = getFrameAvatarRec(di);
                    if (rec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                        rec.activeEpoch != 0u &&
                        firedodoQueryD3D12AvatarImpostorSlotValid(rec.activeSlot, rec.activeEpoch))
                    {
                        noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "rig-rebuild");
                        auto& asyncPackerWake = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
                        asyncPackerWake.beginImpostorTransition(
                            dec.avLocalId, sRiggedBindArenaGeneration, frameNum, true);
                        asyncPackerWake.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                        dec.impostorAtlasSlot = rec.activeSlot;
                        dec.impostorAtlasEpoch = rec.activeEpoch;
                        dec.suppress3DInMainView = true;
                        dec.emitImpostorBillboard = true;
                        dec.ditherCoverage3D = 0u;
                        dec.ditherCoverageImpostor = 255u;
                        sPreStep2aAsyncHeldAvIds.insert(dec.avLocalId);
                        anyPostResumeWakeHold = true;
                    }
                }
            }
        }
        for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
        {
            auto& dec = sRoFrameAvatarDecisions[di];
            if (!dec.resume3D && dec.preBakeUnsuppressThisFrame && !dec.culledOffFrustum &&
                dec.avatarp != nullptr && !dec.avatarp->isControlAvatar())
            {
                const auto& side = sAvatarPolicySideCache[firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi}];
                if (side.lastNearRepairWakeFrame == frameNum) continue;
                // R146: Rate-limit cold-VBO wakes for unbuilt/partial Animated Proxies to once
                // per 45 frames so distant avatars build attachment VBOs without saturating wakesDone.
                firedodo_d3d12_avatar_proxy::AvatarProxyRuntimeEntry* proxyWakeEntry = nullptr;
                if (dec.useAnimatedProxy && dec.avLocalId != 0u)
                {
                    proxyWakeEntry = firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                        .lookupOrCreateEntryMainThread(dec.avLocalId, frameNum, true);
                    if (proxyWakeEntry != nullptr &&
                        proxyWakeEntry->lastWakeAttemptFrame != 0u &&
                        frameNum >= proxyWakeEntry->lastWakeAttemptFrame &&
                        (frameNum - proxyWakeEntry->lastWakeAttemptFrame) < 45u)
                    {
                        continue;
                    }
                }
                const double preWakeSpentMs = (!gHeadlessClient && wakesDone >= 1u)
                    ? std::chrono::duration<double, std::milli>(ClubClock::now() - tWakeBudgetStart).count()
                    : 0.0;
                if (!gHeadlessClient &&
                    (wakesDone >= kMaxLiveAvatarWakesPerFrame ||
                     (wakesDone >= 1u && preWakeSpentMs >= kMaxLiveAvatarWakeMs)))
                {
                    dec.preBakeUnsuppressThisFrame = false;
                    getFrameAvatarRec(di).preBakeUnsuppressFrame = 0u;
                    ++frameAvatarWakesDeferred;
                    continue;
                }
                dec.avatarp->resumeD3D12Avatar3D(dec.distMeters, false);
                if (proxyWakeEntry != nullptr)
                {
                    proxyWakeEntry->lastWakeAttemptFrame = frameNum;
                }
                ++wakesDone;
            }
        }
        if (anyPostResumeWakeHold)
        {
            propagateAttachedAnimeshSuppression();
        }

        // Fynd 8: Smooth 7-frame complementary 4x4 Bayer crossfade between Full 3D and ready
        // Animated 3D Proxies. Runs AFTER all promotion-wake-budget, rig-rebuild, and animesh
        // holds so held transitions stay 100% solid Proxy until 3D is actually ready to draw.
        if (animatedProxyModeOn)
        {
            const std::size_t cfDecCount = sRoFrameAvatarDecisions.size();
            for (std::size_t di = 1u; di < cfDecCount; ++di)
            {
                auto& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || dec.avatarp == nullptr || dec.avatarp->isControlAvatar())
                {
                    continue;
                }
                auto& side = sAvatarPolicySideCache[firedodo_step2a_cache::AvatarUuidKey{dec.uuidLo, dec.uuidHi}];
                const bool targetIsProxy = dec.useAnimatedProxy && dec.suppress3DInMainView;
                const bool asyncHeldNow =
                    (dec.avLocalId != 0u && sPreStep2aAsyncHeldAvIds.contains(dec.avLocalId));
                const bool instantSnap =
                    !dec.hasReadyAnimatedProxy ||
                    dec.isInvisible ||
                    dec.isJellyDoll ||
                    dec.isCloudUnready ||
                    dec.culledOffFrustum ||
                    dec.proxyDiscoveryHold ||
                    dec.defer3DReentryOneFrame ||
                    asyncHeldNow ||
                    frameCameraTeleportCut32m ||
                    gHeadlessClient ||
                    !side.proxyCrossfadeInit;
                const std::uint8_t nextCov =
                    firedodo_d3d12_avatar_proxy::stepProxyCrossfadeCoverage(
                        side.proxyCrossfade3DCov, targetIsProxy, instantSnap);
                side.proxyCrossfade3DCov = nextCov;
                side.proxyCrossfadeInit = true;
                if (nextCov >= 1u && nextCov <= 254u)
                {
                    dec.proxyCrossfadeActive = true;
                    dec.suppress3DInMainView = false;
                    dec.ditherCoverage3D = nextCov;
                    dec.ditherCoverageImpostor = static_cast<std::uint8_t>(255u - nextCov);
                }
                else
                {
                    dec.proxyCrossfadeActive = false;
                }
            }
        }

        const auto tAvatarReplayReset = rosterPhaseNow();
        if (sRoFrameAvatarBakeReplays.size() < sRoFrameAvatarDecisions.size())
        {
            sRoFrameAvatarBakeReplays.resize(sRoFrameAvatarDecisions.size());
        }
        for (std::size_t ri = 0u; ri < sRoFrameAvatarDecisions.size(); ++ri)
        {
            sRoFrameAvatarBakeReplays[ri].clear();
        }

        {
            // Round 28c: one skin cadence per avatar and frame, after ranks, policy (near 3D and
            // throttle) and wakes. Every site that skins a part of the avatar or prepares its joint
            // palette reads it, so the body, the hair and other attachments refresh on the same
            // frames. [D3D12SkinCadence] every 300 frames: drawn avatar-frames by cadence 1/2/4/8.
            // Round 29: and the unrigged attachment poses held between refreshes (step2a calls
            // holdUnriggedAttachmentPoses after this prepass).
            namespace skin = firedodo_d3d12_avatar_skin_cadence;
            const bool forceFullRateSkinning = skin::fullRateSkinningRequested();
            const bool animatedProxyActive = firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled();
            if (animatedProxyActive)
            {
                firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                    .beginActiveProxyPeriodFrameMainThread();
            }
            static std::uint64_t sSkinCadencePaletteSkipsSeen = 0u;
            // Track smoothed viewer FPS for time-based proxy skeleton cadence (target Hz instead
            // of fixed frame skips, so low FPS never drops proxies to 3-7 Hz slideshows).
            static thread_local double sPrevCadenceElapsedSec = 0.0;
            static thread_local double sEmaFrameDtSec = 1.0 / 60.0;
            if (curSceneElapsedSec > sPrevCadenceElapsedSec && sPrevCadenceElapsedSec > 0.0)
            {
                const double dtSec = std::clamp(curSceneElapsedSec - sPrevCadenceElapsedSec, 1.0 / 360.0, 0.25);
                sEmaFrameDtSec = sEmaFrameDtSec * 0.90 + dtSec * 0.10;
            }
            sPrevCadenceElapsedSec = curSceneElapsedSec;
            const float smoothedViewerFps = static_cast<float>(1.0 / std::max(sEmaFrameDtSec, 1.0 / 360.0));
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                FrameAvatarDecisionEntry& dec = sRoFrameAvatarDecisions[di];
                skin::Input skinIn;
                skinIn.self = dec.isSelf;
                skinIn.forceFullRate = forceFullRateSkinning;
                skinIn.near3D = dec.avatarp != nullptr && dec.avatarp->isD3D12Near3D();
                skinIn.distSq = dec.distSq;
                skinIn.throttleFrames = dec.throttleFrames;
                skinIn.crowdRank = dec.crowdRank;
                skinIn.active3DCrowd = sActive3DCrowdCountThisFrame;
                skinIn.decisionCount = sRoFrameAvatarDecisions.size();
                LLControlAvatar* skinCtrlAv =
                    (dec.avatarp != nullptr && dec.avatarp->isControlAvatar())
                    ? dynamic_cast<LLControlAvatar*>(dec.avatarp)
                    : nullptr;
                LLVOAvatar* skinCtrlOwnerAv = skinCtrlAv ? skinCtrlAv->getAttachedAvatar() : nullptr;
                const bool isNearStandaloneAnimeshSkin =
                    skinCtrlAv != nullptr &&
                    !dec.culledOffFrustum &&
                    dec.distSq <= skin::kAnimeshFullRateDistSq &&
                    (skinCtrlOwnerAv == nullptr);
                if (isNearStandaloneAnimeshSkin)
                {
                    skinIn.near3D = true;
                    skinIn.throttleFrames = 1u;
                    skinIn.crowdRank = 0u;
                }
                dec.skinCadence = skin::cadence(skinIn);
                if (splitRegEnabled && splitCpuCadenceLevel > 0u && !dec.isSelf && !dec.culledOffFrustum)
                {
                    const float avDx = dec.renderCenterWorld[0] - camOriginArr[0];
                    const float avDy = dec.renderCenterWorld[1] - camOriginArr[1];
                    const float avDz = dec.renderCenterWorld[2] - camOriginArr[2];
                    const float invDist = 1.0f / std::max(0.5f, dec.distMeters);
                    const float camCenterDot =
                        (avDx * camFwdArr[0] + avDy * camFwdArr[1] + avDz * camFwdArr[2]) * invDist;
                    const float viewH = ctx.cam
                        ? static_cast<float>(std::max<S32>(ctx.cam->getViewHeightInPixels(), 480))
                        : 1080.0f;
                    const float viewFovY = ctx.cam
                        ? std::max(0.1f, ctx.cam->getView())
                        : 1.04719755f;
                    const float estScreenHeightPx =
                        (2.0f * std::max(0.5f, dec.halfHeight) * invDist) *
                        viewH / std::max(0.25f, 2.0f * std::tan(0.5f * viewFovY));
                    dec.skinCadence = firedodo_d3d12_split_crowd_regulator::applyCpuCadencePressure(
                        dec.skinCadence,
                        splitCpuCadenceLevel,
                        estScreenHeightPx,
                        camCenterDot,
                        dec.isSelf,
                        skinIn.near3D,
                        dec.useAnimatedProxy);
                }
                if (animatedProxyActive &&
                    dec.useAnimatedProxy &&
                    dec.hasReadyAnimatedProxy &&
                    dec.suppress3DInMainView &&
                    !dec.proxyDiscoveryHold &&
                    !dec.resume3D &&
                    !(dec.avLocalId != 0u && sPreStep2aAsyncHeldAvIds.contains(dec.avLocalId)) &&
                    !dec.culledOffFrustum &&
                    dec.avatarp != nullptr)
                {
                    const std::uint64_t uuidHash = dec.uuidLo ^ (dec.uuidHi * 0x9E3779B97F4A7C15ULL);
                    // Time-based skeleton cadence (20/15/10 Hz normal, 15/11/8 Hz under CPU pressure)
                    // paired with bone-palette interpolation on intermediate frames keeps proxy motion
                    // fluid across 20-120 FPS while preserving objUpd.av CPU savings at high FPS.
                    const U32 proxyTargetCadence =
                        firedodo_d3d12_avatar_proxy::computeTimeBasedProxyCadence(
                            smoothedViewerFps,
                            dec.distSq,
                            splitRegEnabled ? splitCpuCadenceLevel : 0u);
                    dec.skinCadence = proxyTargetCadence;
                    const int targetPeriod = static_cast<int>(proxyTargetCadence);
                    firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                        .noteActiveProxyPeriodMainThread((uuidHash != 0u) ? uuidHash : 1u, targetPeriod);
                }
                if (skinCtrlAv != nullptr && skinCtrlOwnerAv == nullptr)
                {
                    skin::AnimeshCadenceInput animIn{};
                    animIn.isControlAvatar = true;
                    animIn.isAttachedToAvatar = false;
                    animIn.suppressed3D = dec.suppress3DInMainView;
                    animIn.visuallyMuted = dec.isInvisible || dec.isJellyDoll;
                    animIn.culledOffFrustum = dec.culledOffFrustum;
                    animIn.distSq = dec.distSq;
                    dec.skinCadence = skin::resolveAnimeshSkinCadence(animIn, dec.skinCadence);
                }
                dec.fullRateSkinning = dec.skinCadence <= 1u;
                dec.skinStagger = skin::avatarStagger(reinterpret_cast<std::uintptr_t>(dec.avatarp), dec.avLocalId);
            }
            // R117 (BUG-02): Sync attached animesh skin cadence & stagger to their wearer (1u for self)
            // after all wearer cadences are computed, then record the [D3D12SkinCadence] window stats.
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                FrameAvatarDecisionEntry& dec = sRoFrameAvatarDecisions[di];
                if (dec.avatarp != nullptr && dec.avatarp->isControlAvatar())
                {
                    LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(dec.avatarp);
                    LLVOAvatar* ctrlOwnerAv = ctrlAv ? ctrlAv->getAttachedAvatar() : nullptr;
                    if (ctrlOwnerAv != nullptr)
                    {
                        U32 ownerCadence = 1u;
                        if (!ctrlOwnerAv->isSelf())
                        {
                            for (std::size_t oi = 1u; oi < sRoFrameAvatarDecisions.size(); ++oi)
                            {
                                if (sRoFrameAvatarDecisions[oi].avatarp == ctrlOwnerAv)
                                {
                                    ownerCadence = sRoFrameAvatarDecisions[oi].skinCadence;
                                    dec.skinStagger = sRoFrameAvatarDecisions[oi].skinStagger;
                                    break;
                                }
                            }
                        }
                        skin::AnimeshCadenceInput animIn{};
                        animIn.isControlAvatar = true;
                        animIn.isAttachedToAvatar = true;
                        animIn.attachedOwnerIsSelf = ctrlOwnerAv->isSelf();
                        animIn.suppressed3D = dec.suppress3DInMainView;
                        animIn.visuallyMuted = dec.isInvisible || dec.isJellyDoll;
                        animIn.culledOffFrustum = dec.culledOffFrustum;
                        animIn.distSq = dec.distSq;
                        animIn.ownerSkinCadence = ownerCadence;
                        dec.skinCadence = skin::resolveAnimeshSkinCadence(animIn, dec.skinCadence);
                        dec.fullRateSkinning = dec.skinCadence <= 1u;
                    }
                }
                if (!dec.isSelf && !dec.isInvisible && !dec.isCloudUnready && !dec.culledOffFrustum &&
                    !dec.suppress3DInMainView)
                {
                    ++sSkinCadenceWindow.avatarFrames;
                    ++sSkinCadenceWindow.byCadence[skin::cadenceBucket(dec.skinCadence)];
                    skin::Input rankCheckIn{};
                    rankCheckIn.self = dec.isSelf;
                    rankCheckIn.crowdRank = dec.crowdRank;
                    rankCheckIn.active3DCrowd = sActive3DCrowdCountThisFrame;
                    if (!dec.fullRateSkinning && skin::isCrowdRankThrottled(rankCheckIn))
                    {
                        ++sSkinCadenceWindow.rankThrottled;
                    }
                }
            }
            ++sSkinCadenceWindow.frames;
            if (forceFullRateSkinning)
            {
                ++sSkinCadenceWindow.forcedFrames;
            }
            if (sSkinCadenceWindow.frames >= 300u)
            {
                const std::uint64_t paletteSkips =
                    sP23ThrottledPaletteUpdatesSkippedTotal.load(std::memory_order_relaxed);
                LL_INFOS("Firedodo") << "[D3D12SkinCadence] fr=" << frameNum
                                     << " frames=" << sSkinCadenceWindow.frames
                                     << " avatarFrames=" << sSkinCadenceWindow.avatarFrames
                                     << " byCadence=" << sSkinCadenceWindow.byCadence[0] << "/"
                                     << sSkinCadenceWindow.byCadence[1] << "/" << sSkinCadenceWindow.byCadence[2]
                                     << "/" << sSkinCadenceWindow.byCadence[3]
                                     << " rankThrottled=" << sSkinCadenceWindow.rankThrottled
                                     << " forcedFrames=" << sSkinCadenceWindow.forcedFrames
                                     << " paletteSkips=" << (paletteSkips - sSkinCadencePaletteSkipsSeen)
                                     << " poseHolds=" << sSkinCadenceWindow.poseHolds
                                     << " poseSnapshots=" << sSkinCadenceWindow.poseSnapshots
                                     << " poseLive=" << sSkinCadenceWindow.poseLive
                                     << " poseRestoreSkips=" << sSkinCadenceWindow.poseRestoreSkips
                                     << " poseHoldOffFrames=" << sSkinCadenceWindow.poseHoldOffFrames << LL_ENDL;
                sSkinCadencePaletteSkipsSeen = paletteSkips;
                sSkinCadenceWindow = skin::Window{};
            }
        }

        if (generatedLodMode)
        {
            // Round 28: one generated LOD level per other avatar from its screen error at its
            // distance and last frame's slice triangles. Culled or suppressed avatars keep their
            // level. Round 28b: the screen error limit of avatars that are not near moves in fixed
            // global steps; near avatars (a quarter of the view height or more) keep 2 px.
            const float genFovY = cam ? cam->getView() : 0.0f;
            const float genViewHeightPx = cam ? static_cast<float>(cam->getViewHeightInPixels()) : 0.0f;
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                FrameAvatarDecisionEntry& dec = sRoFrameAvatarDecisions[di];
                if (dec.isSelf || !dec.avatarp || dec.avatarp->isDead() || dec.avatarp->isControlAvatar())
                {
                    continue;
                }
                // Screen pixels per meter at the avatar: the projected height of one meter.
                const float pxPerMeter = firedodo_d3d12_avatar_census::projectedHeightPx(
                    0.5f, dec.distMeters, genFovY, genViewHeightPx);
                dec.generatedLodLevel = firedodo_d3d12_avatar_generated_lod::selectAvatarLevel(
                    dec.avLocalId, pxPerMeter, genViewHeightPx, frameNum,
                    !dec.culledOffFrustum && !dec.suppress3DInMainView,
                    dec.distMeters);
            }
            const bool genLodGpuUnderPressure =
                (hybridDecision.active && hybridDecision.autoRegUnderPressure) ||
                splitRegGpuUnderPressure;
            const bool genLodGpuRecovered =
                !genLodGpuUnderPressure &&
                (!splitRegEnabled || splitRegGpuRecovered) &&
                (!hybridDecision.active || hybridDecision.gpuEmaMs <= 0.0 ||
                 hybridDecision.gpuEmaMs <=
                     (hybridCfg.targetGpuMs * firedodo_d3d12_hybrid_impostor::kAutoRegRecoverGpuRatio));
            firedodo_d3d12_avatar_generated_lod::setFrameGpuPressureSignal(
                genLodGpuUnderPressure, genLodGpuRecovered);
            firedodo_d3d12_avatar_generated_lod::endAvatarSelection(frameNum);
        }

        const auto tAvatarDecisionEnd = rosterPhaseNow();
        // Round 27 (measurement round): reads the roster and the mesh headers, changes nothing.
        runAvatarMeshCensus(frameNum, cam);
        if (avatarProfile)
        {
            avatarProfile->avatarDecisionTime = tAvatarDecisionEnd - tAvatarRoster;
            avatarProfile->rosterTime = tAvatarRank - tAvatarRoster;
            avatarProfile->rankTime = tAvatarBudget - tAvatarRank;
            avatarProfile->budgetTime = tAvatarPolicy - tAvatarBudget;
            avatarProfile->policyTime = tAvatarScheduling - tAvatarPolicy;
            avatarProfile->schedulingTime = tAvatarWake - tAvatarScheduling;
            avatarProfile->wakeTime = tAvatarReplayReset - tAvatarWake;
            avatarProfile->replayResetTime = tAvatarDecisionEnd - tAvatarReplayReset;
            avatarProfile->avatarDecisions = static_cast<U32>(sRoFrameAvatarDecisions.size() - 1u);
            avatarProfile->rankedAvatars = sActive3DCrowdCountThisFrame;
        }
        if (!gHeadlessClient)
        {
            const double totalRosterMs = std::chrono::duration<double, std::milli>(
                tAvatarDecisionEnd - tAvatarRoster).count();
            static U32 sLastSlowAvatarRosterLogFrame = 0u;
            if (totalRosterMs > 4.0 &&
                (sLastSlowAvatarRosterLogFrame == 0u || frameNum >= sLastSlowAvatarRosterLogFrame + 120u))
            {
                sLastSlowAvatarRosterLogFrame = frameNum;
                auto durMs = [](ClubClock::time_point a, ClubClock::time_point b) noexcept -> double {
                    return std::chrono::duration<double, std::milli>(b - a).count();
                };
                auto spanMs = [](ClubClock::duration d) noexcept -> double {
                    return std::chrono::duration<double, std::milli>(d).count();
                };
                LL_INFOS("Firedodo")
                    << "[D3D12AvatarRosterSlow] fr=" << frameNum
                    << " tot=" << totalRosterMs
                    << " roster=" << durMs(tAvatarRoster, tAvatarRank)
                    << " rank=" << durMs(tAvatarRank, tAvatarBudget)
                    << " budget=" << durMs(tAvatarBudget, tAvatarPolicy)
                    << " policy=" << durMs(tAvatarPolicy, tAvatarScheduling)
                    << " polSub(sig=" << spanMs(policySigDur)
                    << ",app=" << spanMs(policyAppDur)
                    << ",rez=" << spanMs(policyRezDur)
                    << ",asy=" << spanMs(policyAsyncDur)
                    << ",pos=" << spanMs(policyPoseDur)
                    << ",tex=" << spanMs(policyTexDur)
                    << ",maxAv=" << maxAvPolicyMs
                    << ",maxObj=" << maxAvAttObjs
                    << ",appDef=" << appRefBudgetDeferred << ")"
                    << " sched=" << durMs(tAvatarScheduling, tAvatarWake)
                    << " wake=" << durMs(tAvatarWake, tAvatarReplayReset)
                    << " av=" << (sRoFrameAvatarDecisions.size() - 1u)
                    << " wakes=" << wakesDone
                    << " appRef=" << totalAppearanceRefreshesThisFrame
                    << " texRdy=" << totalReadyTexScansThisFrame
                    << LL_ENDL;
            }
        }

        // Populate flat attachment-owner hash table for ALL avatars (both rigged & unrigged attachments + bridges).
        struct OwnerCachedRootSnap
        {
            const LLViewerObject* rootObj = nullptr;
            std::uint16_t decIdx = 0u;
            bool isSinglePrim = false;
            AttachmentBranchCheckNode singleNode{};
        };
        struct OwnerAvatarCacheEntry
        {
            const LLVOAvatar* avatarp = nullptr;
            U32 avLocalId = 0u;
            std::uint64_t uuidLo = 0u;
            std::uint64_t uuidHi = 0u;
            std::uint64_t mappingHash = 14695981039346656037ULL;
            std::vector<OwnerCachedRootSnap> roots;
            std::vector<AttachmentBranchCheckFace> singlePrimFaces;
            std::vector<const void*> visitedObjPtrs;
            std::vector<std::pair<std::uint64_t, std::uint64_t>> uuids;
            std::vector<U32> objLocalIds;
            std::vector<const void*> matPtrs;
            std::vector<const void*> vboPtrs;
            std::vector<LLViewerJointAttachment*> activeAttPts;
            std::size_t activeRootCount = 0u;
            std::uint64_t cachedAttPtsDigest = 14695981039346656037ULL;
            U32 cachedSinglePrimRoots = 0u;
            U32 cachedMultiPrimRoots = 0u;
            U32 cachedMultiPrimObjs = 0u;
            bool hasCachedAttPts = false;
            bool populated = false;

            void clearKeys() noexcept
            {
                mappingHash = 14695981039346656037ULL;
                visitedObjPtrs.clear();
                uuids.clear();
                objLocalIds.clear();
                matPtrs.clear();
                vboPtrs.clear();
            }
            void mixKeyHash(std::uint64_t v) noexcept
            {
                mappingHash = (mappingHash ^ v) * 1099511628211ULL;
            }
            void recordVisitedObj(const void* p)
            {
                visitedObjPtrs.push_back(p);
                mixKeyHash(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p)));
            }
            void recordUuid(std::uint64_t lo, std::uint64_t hi)
            {
                if ((lo | hi) == 0u) return;
                uuids.emplace_back(lo, hi);
                mixKeyHash(lo ^ (hi * 0x9e3779b97f4a7c15ULL));
            }
            void recordLocalId(U32 id)
            {
                if (id == 0u) return;
                objLocalIds.push_back(id);
                mixKeyHash(static_cast<std::uint64_t>(id));
            }
            void recordMatPtr(const void* p)
            {
                if (!p) return;
                if (matPtrs.empty() || matPtrs.back() != p)
                {
                    matPtrs.push_back(p);
                }
                mixKeyHash(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p)));
            }
            void recordVboPtr(const void* p)
            {
                if (!p) return;
                if (vboPtrs.empty() || vboPtrs.back() != p)
                {
                    vboPtrs.push_back(p);
                }
                mixKeyHash(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p)));
            }
        };

        const LLMatrix4* lastCanonicalRenderMatrix = nullptr;
        std::uint16_t lastCanonicalRenderOwner = 0u;
        std::uint8_t lastCanonicalRenderAttachPt = 0u;
        const LLSpatialBridge* lastCanonicalSpatialBridge = nullptr;
        std::uint16_t lastCanonicalSpatialBridgeOwner = 0u;
        std::uint8_t lastCanonicalSpatialBridgeAttachPt = 0u;
        const LLVertexBuffer* lastCanonicalVb = nullptr;
        std::uint16_t lastCanonicalVbOwner = 0u;
        auto attachmentPointIdOfObject = [](const LLViewerObject* obj) noexcept -> std::uint8_t {
            if (!obj || obj->isDead()) return 0u;
            const LLViewerObject* rootObj = static_cast<const LLViewerObject*>(obj->getRootEdit());
            if (!rootObj || rootObj->isDead()) rootObj = obj;
            const S32 rawId = ATTACHMENT_ID_FROM_STATE(rootObj->getAttachmentState());
            return (rawId > 0 && rawId <= 255) ? static_cast<std::uint8_t>(rawId) : 0u;
        };
        auto registerAttachmentDrawableForOwner = [&](
            LLDrawable* d,
            std::uint16_t decIdx,
            bool canonical = false,
            OwnerAvatarCacheEntry* keySink = nullptr,
            std::uint8_t attachPoint = 0u) noexcept {
            if (!d || d->isDead() || decIdx == 0u) return;
            const auto* renderMatrix = &d->getRenderMatrix();
            const auto* worldMatrix = &d->getWorldMatrix();
            // Linked siblings often resolve to their parent's render matrix. The
            // canonical pass processes all attachments of one owner consecutively.
            if (!kCacheAttachmentOwnerHierarchy || !canonical || lastCanonicalRenderOwner != decIdx ||
                lastCanonicalRenderMatrix != renderMatrix || lastCanonicalRenderAttachPt != attachPoint)
            {
                sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.matPtrSlots, renderMatrix, decIdx, attachPoint);
                if (keySink) keySink->recordMatPtr(renderMatrix);
            }
            if (kCacheAttachmentOwnerHierarchy && canonical)
            {
                lastCanonicalRenderMatrix = renderMatrix;
                lastCanonicalRenderOwner = decIdx;
                lastCanonicalRenderAttachPt = attachPoint;
            }
            if (!kCacheAttachmentOwnerHierarchy || worldMatrix != renderMatrix)
            {
                sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.matPtrSlots, worldMatrix, decIdx, attachPoint);
                if (keySink) keySink->recordMatPtr(worldMatrix);
            }
            if (LLSpatialBridge* sb = d->getSpatialBridge())
            {
                if (!kCacheAttachmentOwnerHierarchy || !canonical || lastCanonicalSpatialBridgeOwner != decIdx ||
                    lastCanonicalSpatialBridge != sb || lastCanonicalSpatialBridgeAttachPt != attachPoint)
                {
                    const auto* sbRm = &sb->getRenderMatrix();
                    const auto* sbWm = &sb->getWorldMatrix();
                    sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.matPtrSlots, sbRm, decIdx, attachPoint);
                    sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.matPtrSlots, sbWm, decIdx, attachPoint);
                    if (keySink)
                    {
                        keySink->recordMatPtr(sbRm);
                        keySink->recordMatPtr(sbWm);
                    }
                    if (sb->mDrawable != nullptr)
                    {
                        const auto* sbdRm = &sb->mDrawable->getRenderMatrix();
                        const auto* sbdWm = &sb->mDrawable->getWorldMatrix();
                        sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.matPtrSlots, sbdRm, decIdx, attachPoint);
                        sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.matPtrSlots, sbdWm, decIdx, attachPoint);
                        if (keySink)
                        {
                            keySink->recordMatPtr(sbdRm);
                            keySink->recordMatPtr(sbdWm);
                        }
                    }
                    if (kCacheAttachmentOwnerHierarchy && canonical)
                    {
                        lastCanonicalSpatialBridge = sb;
                        lastCanonicalSpatialBridgeOwner = decIdx;
                        lastCanonicalSpatialBridgeAttachPt = attachPoint;
                    }
                }
            }
            if (d->isSpatialBridge())
            {
                LLSpatialBridge* selfSb = static_cast<LLSpatialBridge*>(d);
                if (selfSb->mDrawable != nullptr)
                {
                    const auto* selfRm = &selfSb->mDrawable->getRenderMatrix();
                    const auto* selfWm = &selfSb->mDrawable->getWorldMatrix();
                    sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.matPtrSlots, selfRm, decIdx, attachPoint);
                    sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.matPtrSlots, selfWm, decIdx, attachPoint);
                    if (keySink)
                    {
                        keySink->recordMatPtr(selfRm);
                        keySink->recordMatPtr(selfWm);
                    }
                }
            }
            const LLVertexBuffer* previousVb = (kCacheAttachmentOwnerHierarchy && canonical && lastCanonicalVbOwner == decIdx)
                ? lastCanonicalVb
                : nullptr;
            for (LLFace* f : d->getFaces())
            {
                if (f != nullptr)
                {
                    if (LLVertexBuffer* fVb = f->getVertexBuffer())
                    {
                        // Faces of a drawable (and sibling drawables of the same owner) commonly share VBOs.
                        if (!kCacheAttachmentOwnerHierarchy || fVb != previousVb)
                        {
                            sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.vboPtrSlots, fVb, decIdx);
                            if (keySink) keySink->recordVboPtr(fVb);
                            previousVb = fVb;
                        }
                    }
                }
            }
            if (kCacheAttachmentOwnerHierarchy && canonical && previousVb != nullptr)
            {
                lastCanonicalVb = previousVb;
                lastCanonicalVbOwner = decIdx;
            }
        };
        auto registerAttachmentObjectForOwner = [&](
            LLViewerObject* attObj,
            std::uint16_t decIdx,
            bool canonical = false,
            OwnerAvatarCacheEntry* keySink = nullptr,
            std::uint8_t attachPoint = 0u) noexcept {
            if ((!kCacheAttachmentOwnerHierarchy || !canonical) &&
                (!attObj || attObj->isDead() || attObj->isHUDAttachment() || decIdx == 0u)) return;
            if (canonical)
            {
                sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.visitedObjPtrSlots, attObj, decIdx);
                if (keySink) keySink->recordVisitedObj(attObj);
            }
            const LLUUID& objId = attObj->getID();
            if (objId.notNull())
            {
                std::uint64_t uLo = 0u, uHi = 0u;
                std::memcpy(&uLo, objId.mData, 8u);
                std::memcpy(&uHi, objId.mData + 8u, 8u);
                if ((uLo | uHi) != 0u)
                {
                    sRoFrameAttachmentOwners.insertUuidPrehashed(
                        uLo, uHi, RoFrameAttachmentOwnerTable::hashUuid(uLo, uHi), decIdx, attObj);
                    if (keySink) keySink->recordUuid(uLo, uHi);
                }
            }
            const U32 localObjId = static_cast<U32>(attObj->getLocalID());
            if (localObjId != 0u)
            {
                sRoFrameAttachmentOwners.insertU32(sRoFrameAttachmentOwners.objLocalIdSlots, localObjId, decIdx);
                if (keySink) keySink->recordLocalId(localObjId);
            }
            if (attObj->mDrawable.notNull())
            {
                const std::uint8_t effAttachPt = (attachPoint != 0u) ? attachPoint : attachmentPointIdOfObject(attObj);
                registerAttachmentDrawableForOwner(attObj->mDrawable.get(), decIdx, canonical, keySink, effAttachPt);
            }
        };
        static thread_local std::vector<LLViewerObject*> sOwnerAttStack;
        tSubBeforeOwner = subPhaseNow();
        tOwnerHierarchy = clubNow();

        static thread_local std::vector<OwnerAvatarCacheEntry> sOwnerAvatarCaches;
        static thread_local S32 sOwnerTableNumObjects = -1;
        static thread_local std::uint64_t sOwnerTableBridgeRevision = 0u;
        static thread_local std::uint64_t sLastFullOwnerMappingHash = 0u;

        auto eraseAvatarKeysFromOwnerTable = [&](const OwnerAvatarCacheEntry& cache, std::uint16_t decIdx) noexcept {
            const U32 gen = sRoFrameAttachmentOwners.curGen;
            constexpr std::size_t kMaxPr = RoFrameAttachmentOwnerTable::kMaxProbe;
            auto erasePtrArr = [&](auto& arr, const std::vector<const void*>& ptrs) noexcept {
                for (const void* p : ptrs)
                {
                    const std::uintptr_t key = reinterpret_cast<std::uintptr_t>(p);
                    if (key == 0u) continue;
                    firedodo_step2a_cache::eraseLinearProbeOwnerSlot(
                        arr,
                        gen,
                        RoFrameAttachmentOwnerTable::hashPtr(key),
                        decIdx,
                        kMaxPr,
                        [key](const RoFrameAttachmentOwnerTable::PtrSlot& s) noexcept { return s.key == key; },
                        [](const RoFrameAttachmentOwnerTable::PtrSlot& s) noexcept { return s.key == 0u; },
                        [](const RoFrameAttachmentOwnerTable::PtrSlot& s) noexcept {
                            return RoFrameAttachmentOwnerTable::hashPtr(s.key);
                        },
                        [](RoFrameAttachmentOwnerTable::PtrSlot& s) noexcept {
                            s.key = 0u;
                            s.gen = 0u;
                            s.decIdx = 0u;
                            s.attachPoint = 0u;
                        });
                }
            };
            erasePtrArr(sRoFrameAttachmentOwners.visitedObjPtrSlots, cache.visitedObjPtrs);
            erasePtrArr(sRoFrameAttachmentOwners.matPtrSlots, cache.matPtrs);
            erasePtrArr(sRoFrameAttachmentOwners.vboPtrSlots, cache.vboPtrs);
            for (const U32 lid : cache.objLocalIds)
            {
                if (lid == 0u) continue;
                firedodo_step2a_cache::eraseLinearProbeOwnerSlot(
                    sRoFrameAttachmentOwners.objLocalIdSlots,
                    gen,
                    RoFrameAttachmentOwnerTable::hashU32(lid),
                    decIdx,
                    kMaxPr,
                    [lid](const RoFrameAttachmentOwnerTable::U32Slot& s) noexcept { return s.key == lid; },
                    [](const RoFrameAttachmentOwnerTable::U32Slot& s) noexcept { return s.key == 0u; },
                    [](const RoFrameAttachmentOwnerTable::U32Slot& s) noexcept {
                        return RoFrameAttachmentOwnerTable::hashU32(s.key);
                    },
                    [](RoFrameAttachmentOwnerTable::U32Slot& s) noexcept {
                        s.key = 0u;
                        s.gen = 0u;
                        s.decIdx = 0u;
                    });
            }
            for (const auto& uu : cache.uuids)
            {
                if ((uu.first | uu.second) == 0u) continue;
                firedodo_step2a_cache::eraseLinearProbeOwnerSlot(
                    sRoFrameAttachmentOwners.uuidSlots,
                    gen,
                    RoFrameAttachmentOwnerTable::hashUuid(uu.first, uu.second),
                    decIdx,
                    kMaxPr,
                    [uu](const RoFrameAttachmentOwnerTable::UuidSlot& s) noexcept {
                        return s.lo == uu.first && s.hi == uu.second;
                    },
                    [](const RoFrameAttachmentOwnerTable::UuidSlot& s) noexcept {
                        return (s.lo | s.hi) == 0u;
                    },
                    [](const RoFrameAttachmentOwnerTable::UuidSlot& s) noexcept {
                        return RoFrameAttachmentOwnerTable::hashUuid(s.lo, s.hi);
                    },
                    [](RoFrameAttachmentOwnerTable::UuidSlot& s) noexcept {
                        s.lo = 0u;
                        s.hi = 0u;
                        s.objPtr = nullptr;
                        s.gen = 0u;
                        s.decIdx = 0u;
                    });
            }
        };

        auto eraseAvatarIdentityFromOwnerTable = [&](const OwnerAvatarCacheEntry& cache, std::uint16_t decIdx) noexcept {
            const U32 gen = sRoFrameAttachmentOwners.curGen;
            constexpr std::size_t kMaxPr = RoFrameAttachmentOwnerTable::kMaxProbe;
            if (cache.avatarp != nullptr)
            {
                const std::uintptr_t key = reinterpret_cast<std::uintptr_t>(cache.avatarp);
                firedodo_step2a_cache::eraseLinearProbeOwnerSlot(
                    sRoFrameAttachmentOwners.avPtrSlots,
                    gen,
                    RoFrameAttachmentOwnerTable::hashPtr(key),
                    decIdx,
                    kMaxPr,
                    [key](const RoFrameAttachmentOwnerTable::PtrSlot& s) noexcept { return s.key == key; },
                    [](const RoFrameAttachmentOwnerTable::PtrSlot& s) noexcept { return s.key == 0u; },
                    [](const RoFrameAttachmentOwnerTable::PtrSlot& s) noexcept {
                        return RoFrameAttachmentOwnerTable::hashPtr(s.key);
                    },
                    [](RoFrameAttachmentOwnerTable::PtrSlot& s) noexcept {
                        s.key = 0u;
                        s.gen = 0u;
                        s.decIdx = 0u;
                    });
            }
            if ((cache.uuidLo | cache.uuidHi) != 0u)
            {
                const std::uint64_t uLo = cache.uuidLo;
                const std::uint64_t uHi = cache.uuidHi;
                firedodo_step2a_cache::eraseLinearProbeOwnerSlot(
                    sRoFrameAttachmentOwners.uuidSlots,
                    gen,
                    RoFrameAttachmentOwnerTable::hashUuid(uLo, uHi),
                    decIdx,
                    kMaxPr,
                    [uLo, uHi](const RoFrameAttachmentOwnerTable::UuidSlot& s) noexcept {
                        return s.lo == uLo && s.hi == uHi;
                    },
                    [](const RoFrameAttachmentOwnerTable::UuidSlot& s) noexcept {
                        return (s.lo | s.hi) == 0u;
                    },
                    [](const RoFrameAttachmentOwnerTable::UuidSlot& s) noexcept {
                        return RoFrameAttachmentOwnerTable::hashUuid(s.lo, s.hi);
                    },
                    [](RoFrameAttachmentOwnerTable::UuidSlot& s) noexcept {
                        s.lo = 0u;
                        s.hi = 0u;
                        s.objPtr = nullptr;
                        s.gen = 0u;
                        s.decIdx = 0u;
                    });
            }
            if (cache.avLocalId != 0u)
            {
                const U32 lid = cache.avLocalId;
                firedodo_step2a_cache::eraseLinearProbeOwnerSlot(
                    sRoFrameAttachmentOwners.avLocalIdSlots,
                    gen,
                    RoFrameAttachmentOwnerTable::hashU32(lid),
                    decIdx,
                    kMaxPr,
                    [lid](const RoFrameAttachmentOwnerTable::U32Slot& s) noexcept { return s.key == lid; },
                    [](const RoFrameAttachmentOwnerTable::U32Slot& s) noexcept { return s.key == 0u; },
                    [](const RoFrameAttachmentOwnerTable::U32Slot& s) noexcept {
                        return RoFrameAttachmentOwnerTable::hashU32(s.key);
                    },
                    [](RoFrameAttachmentOwnerTable::U32Slot& s) noexcept {
                        s.key = 0u;
                        s.gen = 0u;
                        s.decIdx = 0u;
                    });
            }
        };

        auto captureCheckNode = [](
            const LLViewerObject* obj,
            std::vector<AttachmentBranchCheckFace>& outFaces) noexcept -> AttachmentBranchCheckNode {
            AttachmentBranchCheckNode cn{};
            cn.object = obj;
            const bool deadOrHud = (!obj || obj->isDead() || obj->isHUDAttachment());
            if (deadOrHud)
            {
                cn.flags = 1u;
                return cn;
            }
            cn.localId = static_cast<U32>(obj->getLocalID());
            cn.numChildren = static_cast<std::uint32_t>(obj->getChildren().size());
            const LLDrawable* d = obj->mDrawable.get();
            cn.drawable = d;
            if (d != nullptr && !d->isDead())
            {
                cn.flags |= 2u;
                cn.drawableParent = d->isRoot() ? nullptr : d->getParent();
                const LLSpatialBridge* sb = const_cast<LLDrawable*>(d)->getSpatialBridge();
                cn.spatialBridge = sb;
                if (sb != nullptr)
                {
                    cn.sbParent = sb->isRoot() ? nullptr : sb->getParent();
                    cn.sbDrawable = sb->mDrawable;
                    cn.sbDrawableParent =
                        (cn.sbDrawable != nullptr && !cn.sbDrawable->isRoot()) ? cn.sbDrawable->getParent() : nullptr;
                }
                if (d->isSpatialBridge())
                {
                    cn.flags |= 4u;
                    const auto* selfSb = static_cast<const LLSpatialBridge*>(d);
                    cn.selfSbDrawable = selfSb->mDrawable;
                    cn.selfSbDrawableParent =
                        (cn.selfSbDrawable != nullptr && !cn.selfSbDrawable->isRoot())
                            ? cn.selfSbDrawable->getParent()
                            : nullptr;
                }
                const auto& faceVec = d->getFaces();
                cn.faceBindingStamp = d->getOwnerFaceBindingStamp();
                cn.numFaces = static_cast<S32>(faceVec.size());
                cn.faceOffset = static_cast<std::uint32_t>(outFaces.size());
                for (LLFace* f : faceVec)
                {
                    outFaces.push_back({f, f ? f->getVertexBuffer() : nullptr});
                }
            }
            return cn;
        };

        auto verifyCheckNode = [&](AttachmentBranchCheckNode& cn,
            const AttachmentBranchCheckFace* faceBase) noexcept -> bool {
            const LLViewerObject* obj = cn.object;
            const bool deadOrHud = (!obj || obj->isDead() || obj->isHUDAttachment());
            if (deadOrHud != ((cn.flags & 1u) != 0u)) return false;
            if (deadOrHud) return true;
            if (static_cast<U32>(obj->getLocalID()) != cn.localId) return false;
            if (static_cast<std::uint32_t>(obj->getChildren().size()) != cn.numChildren) return false;
            const LLDrawable* d = obj->mDrawable.get();
            if (d != cn.drawable) return false;
            const bool dAlive = (d != nullptr && !d->isDead());
            if (dAlive != ((cn.flags & 2u) != 0u)) return false;
            if (!dAlive) return true;
            if ((d->isRoot() ? nullptr : d->getParent()) != cn.drawableParent) return false;
            const LLSpatialBridge* sb = const_cast<LLDrawable*>(d)->getSpatialBridge();
            if (sb != cn.spatialBridge) return false;
            if (sb != nullptr)
            {
                if ((sb->isRoot() ? nullptr : sb->getParent()) != cn.sbParent) return false;
                const LLDrawable* sbDrw = sb->mDrawable;
                if (sbDrw != cn.sbDrawable) return false;
                if (((sbDrw != nullptr && !sbDrw->isRoot()) ? sbDrw->getParent() : nullptr) != cn.sbDrawableParent)
                {
                    return false;
                }
            }
            const bool isSelfBr = d->isSpatialBridge();
            if (isSelfBr != ((cn.flags & 4u) != 0u)) return false;
            if (isSelfBr)
            {
                const auto* selfSb = static_cast<const LLSpatialBridge*>(d);
                const LLDrawable* selfDrw = selfSb->mDrawable;
                if (selfDrw != cn.selfSbDrawable) return false;
                if (((selfDrw != nullptr && !selfDrw->isRoot()) ? selfDrw->getParent() : nullptr) !=
                    cn.selfSbDrawableParent)
                {
                    return false;
                }
            }
            const auto& faceVec = d->getFaces();
            if (static_cast<S32>(faceVec.size()) != cn.numFaces) return false;
            const U64 currentStamp = useOwnerFaceBindingStamp ? d->getOwnerFaceBindingStamp() : 0u;
            const bool probeTarget = ownerFaceBindingProbe && ownerFaceBindingProbe->target == d;
            if (currentStamp != 0u && currentStamp == cn.faceBindingStamp)
            {
                if (profileClubScene) clubOwnerFaceValidation.skippedFaces += static_cast<U32>(cn.numFaces);
                if (probeTarget) ownerFaceBindingProbe->skippedFaces = static_cast<U32>(cn.numFaces);
                return true;
            }
            if (probeTarget) ownerFaceBindingProbe->stampMiss = useOwnerFaceBindingStamp;
            if (profileClubScene && useOwnerFaceBindingStamp)
            {
                ++clubOwnerFaceValidation.stampMisses;
            }
            LLFace* const* liveFaces = faceVec.data();
            const AttachmentBranchCheckFace* cf = faceBase + cn.faceOffset;
            for (S32 fi = 0; fi < cn.numFaces; ++fi)
            {
                const LLFace* lf = liveFaces[fi];
                if (lf != cf[fi].face || (lf != nullptr && lf->getVertexBuffer() != cf[fi].vb))
                {
                    if (profileClubScene)
                    {
                        clubOwnerFaceValidation.checkedFaces += static_cast<U32>(fi) + 1u;
                        ++clubOwnerFaceValidation.faceMismatches;
                        if (useOwnerFaceBindingStamp) ++clubOwnerFaceValidation.stampFallbacks;
                    }
                    if (probeTarget)
                    {
                        ownerFaceBindingProbe->checkedFaces = static_cast<U32>(fi) + 1u;
                        ownerFaceBindingProbe->faceMismatch = true;
                    }
                    return false;
                }
            }
            if (profileClubScene) clubOwnerFaceValidation.checkedFaces += static_cast<U32>(cn.numFaces);
            if (probeTarget) ownerFaceBindingProbe->checkedFaces = static_cast<U32>(cn.numFaces);
            if (currentStamp != 0u) cn.faceBindingStamp = currentStamp;
            return true;
        };

        // Pure read-only checkNode validator for ARCH C6 parallel incremental owner audit.
        auto verifyCheckNodeReadOnly = [useOwnerFaceBindingStamp](
            const AttachmentBranchCheckNode& cn,
            const AttachmentBranchCheckFace* faceBase) noexcept -> bool {
            const LLViewerObject* obj = cn.object;
            const bool deadOrHud = (!obj || obj->isDead() || obj->isHUDAttachment());
            if (deadOrHud != ((cn.flags & 1u) != 0u)) return false;
            if (deadOrHud) return true;
            if (static_cast<U32>(obj->getLocalID()) != cn.localId) return false;
            if (static_cast<std::uint32_t>(obj->getChildren().size()) != cn.numChildren) return false;
            const LLDrawable* d = obj->mDrawable.get();
            if (d != cn.drawable) return false;
            const bool dAlive = (d != nullptr && !d->isDead());
            if (dAlive != ((cn.flags & 2u) != 0u)) return false;
            if (!dAlive) return true;
            if ((d->isRoot() ? nullptr : d->getParent()) != cn.drawableParent) return false;
            const LLSpatialBridge* sb = const_cast<LLDrawable*>(d)->getSpatialBridge();
            if (sb != cn.spatialBridge) return false;
            if (sb != nullptr)
            {
                if ((sb->isRoot() ? nullptr : sb->getParent()) != cn.sbParent) return false;
                const LLDrawable* sbDrw = sb->mDrawable;
                if (sbDrw != cn.sbDrawable) return false;
                if (((sbDrw != nullptr && !sbDrw->isRoot()) ? sbDrw->getParent() : nullptr) != cn.sbDrawableParent)
                {
                    return false;
                }
            }
            const bool isSelfBr = d->isSpatialBridge();
            if (isSelfBr != ((cn.flags & 4u) != 0u)) return false;
            if (isSelfBr)
            {
                const auto* selfSb = static_cast<const LLSpatialBridge*>(d);
                const LLDrawable* selfDrw = selfSb->mDrawable;
                if (selfDrw != cn.selfSbDrawable) return false;
                if (((selfDrw != nullptr && !selfDrw->isRoot()) ? selfDrw->getParent() : nullptr) !=
                    cn.selfSbDrawableParent)
                {
                    return false;
                }
            }
            const auto& faceVec = d->getFaces();
            if (static_cast<S32>(faceVec.size()) != cn.numFaces) return false;
            const U64 currentStamp = useOwnerFaceBindingStamp ? d->getOwnerFaceBindingStamp() : 0u;
            if (currentStamp != 0u && currentStamp == cn.faceBindingStamp)
            {
                return true;
            }
            LLFace* const* liveFaces = faceVec.data();
            const AttachmentBranchCheckFace* cf = faceBase + cn.faceOffset;
            for (S32 fi = 0; fi < cn.numFaces; ++fi)
            {
                const LLFace* lf = liveFaces[fi];
                if (lf != cf[fi].face || (lf != nullptr && lf->getVertexBuffer() != cf[fi].vb))
                {
                    return false;
                }
            }
            return true;
        };

        auto cacheAttachmentBranch = [&](LLViewerObject* root) -> AttachmentBranch* {
            if (sAttachmentBranches.size() >= kMaxAttachmentBranches ||
                sAttachmentBranchNodes >= kMaxAttachmentBranchNodes)
            {
                return nullptr;
            }
            AttachmentBranch branch;
            branch.lastSeenFrame = frameNum;
            branch.rootId = root->getID();
            // An exit marker records the end of each subtree. HUD and dead ancestors
            // can then suppress their descendants during replay using current flags.
            struct WalkItem
            {
                LLViewerObject* object;
                std::size_t nodeIndex;
            };
            static thread_local std::vector<WalkItem> sWalk;
            sWalk.clear();
            sWalk.push_back({root, 0});
            const std::size_t remainingNodes = kMaxAttachmentBranchNodes - sAttachmentBranchNodes;
            while (!sWalk.empty())
            {
                const WalkItem item = sWalk.back();
                sWalk.pop_back();
                if (!item.object)
                {
                    branch.nodes[item.nodeIndex].end = branch.nodes.size();
                    continue;
                }
                if (branch.nodes.size() == remainingNodes) return nullptr;
                const std::size_t index = branch.nodes.size();
                AttachmentBranchNode node{};
                node.object = item.object;
                node.objPtrHash = RoFrameAttachmentOwnerTable::hashPtr(
                    reinterpret_cast<std::uintptr_t>(item.object));
                const LLUUID& objUuid = item.object->getID();
                std::memcpy(&node.uuidLo, objUuid.mData, 8u);
                std::memcpy(&node.uuidHi, objUuid.mData + 8u, 8u);
                if ((node.uuidLo | node.uuidHi) != 0u)
                {
                    node.uuidHash = RoFrameAttachmentOwnerTable::hashUuid(node.uuidLo, node.uuidHi);
                }
                node.cachedLocalId = static_cast<U32>(item.object->getLocalID());
                if (node.cachedLocalId != 0u)
                {
                    node.localIdHash = RoFrameAttachmentOwnerTable::hashU32(node.cachedLocalId);
                }
                branch.nodes.push_back(node);
                sWalk.push_back({nullptr, index});
                for (const auto& child : item.object->getChildren())
                {
                    if (child.notNull()) sWalk.push_back({child.get(), 0});
                }
            }
            sAttachmentBranchNodes += branch.nodes.size();
            return &sAttachmentBranches.emplace(root, std::move(branch)).first->second;
        };

        auto computeActiveAttPtsDigest = [](
            const std::vector<LLViewerJointAttachment*>& pts,
            std::size_t& outRootCount,
            bool& outIntact) noexcept -> std::uint64_t {
            outRootCount = 0u;
            outIntact = true;
            std::uint64_t h = 14695981039346656037ULL;
            for (LLViewerJointAttachment* attPt : pts)
            {
                if (!attPt || attPt->getIsHUDAttachment() || attPt->mAttachedObjects.empty())
                {
                    outIntact = false;
                    return 0u;
                }
                const std::size_t cnt = attPt->mAttachedObjects.size();
                outRootCount += cnt;
                h = (h ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(attPt))) * 1099511628211ULL;
                h = (h ^ static_cast<std::uint64_t>(cnt)) * 1099511628211ULL;
                for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                {
                    const LLViewerObject* rPtr = attRoot.get();
                    if (!rPtr || rPtr->isDead() || rPtr->isHUDAttachment())
                    {
                        outIntact = false;
                        return 0u;
                    }
                    h = (h ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(rPtr))) * 1099511628211ULL;
                }
            }
            return h;
        };

        auto appendAvatarAttPrimVbSummary = [](
            std::vector<AvatarAttPrimVbSummary>& outSummaries,
            LLViewerObject* attObj,
            bool& ioSummaryComplete) {
            if (!attObj || attObj->isDead() || attObj->isHUDAttachment() ||
                attObj->getLocalID() == 0u)
            {
                return;
            }
            if (attObj->getPCode() != LL_PCODE_VOLUME)
            {
                ioSummaryComplete = false;
                return;
            }
            const LLDrawable* d = attObj->mDrawable.get();
            if (!d || d->isDead())
            {
                ioSummaryComplete = false;
                return;
            }
            const std::uint64_t objKey64 = makeObjKey64(attObj);
            if (d->isState(LLDrawable::FORCE_INVISIBLE))
            {
                outSummaries.push_back(AvatarAttPrimVbSummary{
                    attObj,
                    d,
                    objKey64,
                    d->getOwnerFaceBindingStamp(),
                    nullptr,
                    0u,
                    0u,
                    0u,
                    0u});
                return;
            }
            const auto& faceVec = d->getFaces();
            if (objKey64 == 0u)
            {
                ioSummaryComplete = false;
                return;
            }
            if (faceVec.empty())
            {
                // Round 51/147: Sentinel (singleVb=nullptr, minVStart=0, maxVEnd=1) marks a provably
                // zero-geometry helper prim at faceBindingStamp (adding any face bumps the stamp),
                // allowing Step 2bAv to mark it handled in O(1) without clearing allPrimsHandled.
                outSummaries.push_back(AvatarAttPrimVbSummary{
                    attObj,
                    d,
                    objKey64,
                    d->getOwnerFaceBindingStamp(),
                    nullptr,
                    0u,
                    1u,
                    0u,
                    0u});
                return;
            }
            const LLVertexBuffer* singleVb = nullptr;
            U32 minVStart = UINT32_MAX;
            U32 maxVEnd = 0u;
            bool multiVb = false;
            bool anyNonNullVbFace = false;
            for (const LLFace* f : faceVec)
            {
                if (!f) continue;
                const U32 fPool = f->getPoolType();
                if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                    fPool == LLDrawPool::POOL_WATER ||
                    fPool == LLDrawPool::POOL_WL_SKY)
                {
                    continue;
                }
                const LLVertexBuffer* fVb = f->getVertexBuffer();
                if (fVb != nullptr)
                {
                    anyNonNullVbFace = true;
                }
                if (!f->hasGeometry()) continue;
                const U32 fVCount = f->getGeomCount();
                if (!fVb || fVCount < 3u || f->getIndicesCount() < 3u)
                {
                    continue;
                }
                const U32 fStart = f->getGeomStart();
                const U32 fEnd = fStart + fVCount - 1u;
                if (singleVb == nullptr)
                {
                    singleVb = fVb;
                    minVStart = fStart;
                    maxVEnd = fEnd;
                }
                else if (singleVb == fVb)
                {
                    if (fStart < minVStart) minVStart = fStart;
                    if (fEnd > maxVEnd) maxVEnd = fEnd;
                }
                else
                {
                    multiVb = true;
                    break;
                }
            }
            if (!multiVb && singleVb != nullptr && minVStart <= maxVEnd)
            {
                std::uint64_t vbSer = 0u;
                std::uint32_t vbEp = 0u;
                firedodoQueryVertexBufferSerialAndEpoch(singleVb, vbSer, vbEp);
                outSummaries.push_back(AvatarAttPrimVbSummary{
                    attObj,
                    d,
                    objKey64,
                    d->getOwnerFaceBindingStamp(),
                    singleVb,
                    minVStart,
                    maxVEnd,
                    vbSer,
                    vbEp});
            }
            else if (!multiVb && singleVb == nullptr && !anyNonNullVbFace)
            {
                // Round 147: Every non-water face has null VBO; assigning any VBO bumps faceBindingStamp.
                outSummaries.push_back(AvatarAttPrimVbSummary{
                    attObj,
                    d,
                    objKey64,
                    d->getOwnerFaceBindingStamp(),
                    nullptr,
                    0u,
                    1u,
                    0u,
                    0u});
            }
            else
            {
                // Round 51: Record multi-VB / partial-VB prims with singleVb=nullptr + minVStart=UINT32_MAX
                // instead of invalidating ioSummaryComplete for the entire avatar. Step 2bAv conservatively
                // leaves allPrimsHandled=false (never falsely claims coverage) while handledByPartialSummaryWalk
                // harvests ONLY these 1-2 unrendered prims and skips the full attachment tree walk.
                outSummaries.push_back(AvatarAttPrimVbSummary{
                    attObj,
                    d,
                    objKey64,
                    d->getOwnerFaceBindingStamp(),
                    nullptr,
                    UINT32_MAX,
                    0u,
                    0u,
                    0u});
            }
        };

        auto populateAvatarOwnerEntry = [&](
            std::size_t di,
            OwnerAvatarCacheEntry& avCache,
            ClubAttachmentOwnerProfile& outCounts,
            bool appendAttachmentPoints,
            bool& ioCanCacheSnapshot) {
            const std::uint16_t decIdx = static_cast<std::uint16_t>(di);
            const auto& dec = sRoFrameAvatarDecisions[di];
            LLVOAvatar* avatarp = dec.avatarp;
            if (di >= sOwnerAvatarPrimVbSummaries.size())
            {
                sOwnerAvatarPrimVbSummaries.resize(di + 1u);
            }
            if (di >= sOwnerAvatarPrimSummaryComplete.size())
            {
                sOwnerAvatarPrimSummaryComplete.resize(di + 1u, 0u);
            }
            auto& primVbSummaries = sOwnerAvatarPrimVbSummaries[di];
            primVbSummaries.clear();
            bool primSummaryComplete = true;
            sOwnerAvatarPrimSummaryComplete[di] = 0u;
            avCache.avatarp = avatarp;
            avCache.avLocalId = dec.avLocalId;
            avCache.uuidLo = dec.uuidLo;
            avCache.uuidHi = dec.uuidHi;
            avCache.clearKeys();
            avCache.roots.clear();
            avCache.singlePrimFaces.clear();
            avCache.activeAttPts.clear();
            avCache.activeRootCount = 0u;
            avCache.cachedAttPtsDigest = 14695981039346656037ULL;
            avCache.cachedSinglePrimRoots = 0u;
            avCache.cachedMultiPrimRoots = 0u;
            avCache.cachedMultiPrimObjs = 0u;
            avCache.hasCachedAttPts = true;
            avCache.populated = true;
            lastCanonicalRenderMatrix = nullptr;
            lastCanonicalRenderOwner = 0u;
            lastCanonicalRenderAttachPt = 0u;
            lastCanonicalSpatialBridge = nullptr;
            lastCanonicalSpatialBridgeOwner = 0u;
            lastCanonicalSpatialBridgeAttachPt = 0u;
            lastCanonicalVb = nullptr;
            lastCanonicalVbOwner = 0u;
            if (appendAttachmentPoints)
            {
                auto& attachments = sFrameAvatarAttachmentRanges[di];
                attachments = {sFrameActiveAvatarAttachmentPoints.size(), 0u, 0u};
            }
            if (!avatarp || avatarp->isDead()) return;
            for (const auto& attPair : avatarp->mAttachmentPoints)
            {
                LLViewerJointAttachment* attPt = attPair.second;
                if (!attPt || attPt->getIsHUDAttachment() || attPt->mAttachedObjects.empty()) continue;
                const std::uint8_t attPointId =
                    (attPair.first > 0 && attPair.first <= 255) ? static_cast<std::uint8_t>(attPair.first) : 0u;
                avCache.activeAttPts.push_back(attPt);
                avCache.activeRootCount += attPt->mAttachedObjects.size();
                if (appendAttachmentPoints)
                {
                    sFrameActiveAvatarAttachmentPoints.push_back(attPt);
                    auto& attachments = sFrameAvatarAttachmentRanges[di];
                    ++attachments.pointCount;
                    attachments.rootCount += attPt->mAttachedObjects.size();
                }
                for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                {
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                    const std::uint8_t rootAttachPt =
                        (attPointId != 0u) ? attPointId : attachmentPointIdOfObject(attRoot.get());
                    U32 visited = 0;
                    if constexpr (kCacheAttachmentOwnerHierarchy)
                    {
                        if (attRoot->getChildren().empty())
                        {
                            registerAttachmentObjectForOwner(attRoot.get(), decIdx, true, &avCache, rootAttachPt);
                            appendAvatarAttPrimVbSummary(primVbSummaries, attRoot.get(), primSummaryComplete);
                            ++outCounts.rootsRebuilt;
                            ++outCounts.hierarchyObjectsRebuilt;
                            ++avCache.cachedSinglePrimRoots;
                            attInvalidationTracker.registerSinglePrimRoot(attRoot.get(), dec.avLocalId);
                            OwnerCachedRootSnap rSnap{};
                            rSnap.rootObj = attRoot.get();
                            rSnap.decIdx = decIdx;
                            rSnap.isSinglePrim = true;
                            rSnap.singleNode = captureCheckNode(attRoot.get(), avCache.singlePrimFaces);
                            avCache.roots.push_back(rSnap);
                            continue;
                        }
                        auto found = sAttachmentBranches.find(attRoot.get());
                        if (found != sAttachmentBranches.end() && found->second.rootId != attRoot->getID())
                        {
                            sAttachmentBranchNodes -= found->second.nodes.size();
                            attInvalidationTracker.unregisterBranch(attRoot.get());
                            sAttachmentBranches.erase(found);
                            found = sAttachmentBranches.end();
                        }
                        const bool reused = found != sAttachmentBranches.end();
                        if (reused) found->second.lastSeenFrame = frameNum;
                        AttachmentBranch* branchPtr =
                            reused ? &found->second : cacheAttachmentBranch(attRoot.get());
                        if (branchPtr)
                        {
                            if (!reused)
                            {
                                static thread_local std::vector<const void*> sBranchRegPtrs;
                                sBranchRegPtrs.clear();
                                sBranchRegPtrs.reserve(branchPtr->nodes.size());
                                for (const auto& bn : branchPtr->nodes)
                                {
                                    sBranchRegPtrs.push_back(bn.object);
                                }
                                attInvalidationTracker.registerBranch(
                                    attRoot.get(),
                                    sBranchRegPtrs.data(),
                                    sBranchRegPtrs.size(),
                                    dec.avLocalId);
                            }
                            auto& nodes = branchPtr->nodes;
                            branchPtr->checkNodes.clear();
                            branchPtr->checkFaces.clear();
                            branchPtr->checkNodes.reserve(nodes.size());
                            const std::size_t nodeCount = nodes.size();
                            const AttachmentBranchNode* nodeData = nodes.data();
                            for (std::size_t i = 0u; i < nodeCount;)
                            {
                                if (i + 2u < nodeCount)
                                {
                                    _mm_prefetch(
                                        reinterpret_cast<const char*>(nodeData[i + 2u].object),
                                        _MM_HINT_T0);
                                }
                                const AttachmentBranchNode& node = nodeData[i];
                                LLViewerObject* obj = node.object;
                                branchPtr->checkNodes.push_back(captureCheckNode(obj, branchPtr->checkFaces));
                                if (obj->isDead() || obj->isHUDAttachment())
                                {
                                    i = node.end;
                                    continue;
                                }
                                if (i + 1u < nodeCount)
                                {
                                    if (const LLDrawable* nextD = nodeData[i + 1u].object->mDrawable.get())
                                    {
                                        _mm_prefetch(reinterpret_cast<const char*>(nextD), _MM_HINT_T0);
                                    }
                                }
                                sRoFrameAttachmentOwners.insertPtrPrehashed(
                                    sRoFrameAttachmentOwners.visitedObjPtrSlots, obj, node.objPtrHash, decIdx);
                                avCache.recordVisitedObj(obj);
                                sRoFrameAttachmentOwners.insertUuidPrehashed(
                                    node.uuidLo, node.uuidHi, node.uuidHash, decIdx, obj);
                                avCache.recordUuid(node.uuidLo, node.uuidHi);
                                const U32 liveLocalId = static_cast<U32>(obj->getLocalID());
                                if (liveLocalId != 0u)
                                {
                                    if (liveLocalId == node.cachedLocalId)
                                    {
                                        sRoFrameAttachmentOwners.insertU32Prehashed(
                                            sRoFrameAttachmentOwners.objLocalIdSlots,
                                            liveLocalId,
                                            node.localIdHash,
                                            decIdx);
                                    }
                                    else
                                    {
                                        sRoFrameAttachmentOwners.insertU32(
                                            sRoFrameAttachmentOwners.objLocalIdSlots,
                                            liveLocalId,
                                            decIdx);
                                    }
                                    avCache.recordLocalId(liveLocalId);
                                }
                                if (LLDrawable* d = obj->mDrawable.get())
                                {
                                    registerAttachmentDrawableForOwner(d, decIdx, true, &avCache, rootAttachPt);
                                    appendAvatarAttPrimVbSummary(primVbSummaries, obj, primSummaryComplete);
                                }
                                else if (obj->getLocalID() != 0u)
                                {
                                    primSummaryComplete = false;
                                }
                                ++visited;
                                ++i;
                            }
                            branchPtr->lastVisitedCount = visited;
                            branchPtr->checkValid = true;
                            OwnerCachedRootSnap rSnap{};
                            rSnap.rootObj = attRoot.get();
                            rSnap.decIdx = decIdx;
                            rSnap.isSinglePrim = false;
                            avCache.roots.push_back(rSnap);
                            ++avCache.cachedMultiPrimRoots;
                            avCache.cachedMultiPrimObjs += visited;
                            if (reused)
                            {
                                ++outCounts.rootsReused;
                                outCounts.hierarchyObjectsReused += visited;
                            }
                            else
                            {
                                ++outCounts.rootsRebuilt;
                                outCounts.hierarchyObjectsRebuilt += visited;
                            }
                            continue;
                        }
                    }
                    ioCanCacheSnapshot = false;
                    primSummaryComplete = false;
                    sOwnerAttStack.clear();
                    sOwnerAttStack.push_back(attRoot.get());
                    while (!sOwnerAttStack.empty())
                    {
                        LLViewerObject* curAtt = sOwnerAttStack.back();
                        sOwnerAttStack.pop_back();
                        registerAttachmentObjectForOwner(curAtt, decIdx, true, &avCache, rootAttachPt);
                        appendAvatarAttPrimVbSummary(primVbSummaries, curAtt, primSummaryComplete);
                        ++visited;
                        for (const LLPointer<LLViewerObject>& childObj : curAtt->getChildren())
                        {
                            if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                            {
                                sOwnerAttStack.push_back(childObj.get());
                            }
                        }
                    }
                    ++outCounts.rootsRebuilt;
                    outCounts.hierarchyObjectsRebuilt += visited;
                }
            }
            {
                std::size_t capRootCount = 0u;
                bool capIntact = false;
                avCache.cachedAttPtsDigest = computeActiveAttPtsDigest(avCache.activeAttPts, capRootCount, capIntact);
                avCache.activeRootCount = capRootCount;
                avCache.hasCachedAttPts = capIntact;
                sOwnerAvatarPrimSummaryComplete[di] = (primSummaryComplete && capIntact) ? 1u : 0u;
            }
        };

        auto isBridgeDrawableAlreadyCovered = [&](LLDrawable* bd, LLViewerObject* vobj) noexcept -> bool {
            if (!bd || !vobj) return true;
            const std::uint16_t ownerDec =
                sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.visitedObjPtrSlots, vobj);
            if (ownerDec == 0u)
            {
                return false;
            }
            if (bd == vobj->mDrawable.get())
            {
                return true;
            }
            if (sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, &bd->getRenderMatrix()) != ownerDec ||
                sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, &bd->getWorldMatrix()) != ownerDec)
            {
                return false;
            }
            if (LLSpatialBridge* sb = bd->getSpatialBridge())
            {
                if (sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, &sb->getRenderMatrix()) != ownerDec ||
                    sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, &sb->getWorldMatrix()) != ownerDec)
                {
                    return false;
                }
                if (sb->mDrawable != nullptr &&
                    (sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, &sb->mDrawable->getRenderMatrix()) != ownerDec ||
                     sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, &sb->mDrawable->getWorldMatrix()) != ownerDec))
                {
                    return false;
                }
            }
            if (bd->isSpatialBridge())
            {
                const auto* selfSb = static_cast<const LLSpatialBridge*>(bd);
                if (selfSb->mDrawable != nullptr &&
                    (sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, &selfSb->mDrawable->getRenderMatrix()) != ownerDec ||
                     sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, &selfSb->mDrawable->getWorldMatrix()) != ownerDec))
                {
                    return false;
                }
            }
            for (LLFace* f : bd->getFaces())
            {
                if (f != nullptr)
                {
                    if (LLVertexBuffer* fVb = f->getVertexBuffer())
                    {
                        if (sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.vboPtrSlots, fVb) != ownerDec)
                        {
                            return false;
                        }
                    }
                }
            }
            return true;
        };

        auto registerAttachmentDrawableForOwnerIdempotent = [&](
            LLDrawable* d,
            std::uint16_t decIdx,
            OwnerAvatarCacheEntry& keySink,
            std::uint8_t attachPoint = 0u) noexcept -> bool {
            if (!d || d->isDead() || decIdx == 0u) return false;
            bool changed = false;
            auto insertMatIfNew = [&](const void* matPtr) noexcept {
                if (matPtr)
                {
                    const bool missingOwner =
                        sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.matPtrSlots, matPtr) != decIdx;
                    const bool missingAttachPt =
                        (attachPoint != 0u) &&
                        (sRoFrameAttachmentOwners.findPtrAttachPoint(sRoFrameAttachmentOwners.matPtrSlots, matPtr) == 0u);
                    if (missingOwner || missingAttachPt)
                    {
                        sRoFrameAttachmentOwners.insertPtr(
                            sRoFrameAttachmentOwners.matPtrSlots, matPtr, decIdx, attachPoint);
                        if (missingOwner) keySink.recordMatPtr(matPtr);
                        changed = true;
                    }
                }
            };
            insertMatIfNew(&d->getRenderMatrix());
            insertMatIfNew(&d->getWorldMatrix());
            if (LLSpatialBridge* sb = d->getSpatialBridge())
            {
                insertMatIfNew(&sb->getRenderMatrix());
                insertMatIfNew(&sb->getWorldMatrix());
                if (sb->mDrawable != nullptr)
                {
                    insertMatIfNew(&sb->mDrawable->getRenderMatrix());
                    insertMatIfNew(&sb->mDrawable->getWorldMatrix());
                }
            }
            if (d->isSpatialBridge())
            {
                LLSpatialBridge* selfSb = static_cast<LLSpatialBridge*>(d);
                if (selfSb->mDrawable != nullptr)
                {
                    insertMatIfNew(&selfSb->mDrawable->getRenderMatrix());
                    insertMatIfNew(&selfSb->mDrawable->getWorldMatrix());
                }
            }
            for (LLFace* f : d->getFaces())
            {
                if (f != nullptr)
                {
                    if (LLVertexBuffer* fVb = f->getVertexBuffer())
                    {
                        if (sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.vboPtrSlots, fVb) != decIdx)
                        {
                            sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.vboPtrSlots, fVb, decIdx);
                            keySink.recordVboPtr(fVb);
                            changed = true;
                        }
                    }
                }
            }
            return changed;
        };

        auto registerAttachmentObjectForOwnerIdempotent = [&](
            LLViewerObject* attObj,
            std::uint16_t decIdx,
            OwnerAvatarCacheEntry& keySink,
            std::uint8_t attachPoint = 0u) noexcept -> bool {
            if (!attObj || attObj->isDead() || attObj->isHUDAttachment() || decIdx == 0u) return false;
            bool changed = false;
            if (sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.visitedObjPtrSlots, attObj) != decIdx)
            {
                sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.visitedObjPtrSlots, attObj, decIdx);
                keySink.recordVisitedObj(attObj);
                changed = true;
            }
            const LLUUID& objId = attObj->getID();
            const RoFrameAttachmentOwnerTable::UuidSlot* existingUuidSlot =
                objId.notNull() ? sRoFrameAttachmentOwners.findUuidSlot(objId) : nullptr;
            if (objId.notNull() &&
                (!existingUuidSlot || existingUuidSlot->decIdx != decIdx || existingUuidSlot->objPtr != attObj))
            {
                std::uint64_t uLo = 0u, uHi = 0u;
                std::memcpy(&uLo, objId.mData, 8u);
                std::memcpy(&uHi, objId.mData + 8u, 8u);
                if ((uLo | uHi) != 0u)
                {
                    sRoFrameAttachmentOwners.insertUuidPrehashed(
                        uLo, uHi, RoFrameAttachmentOwnerTable::hashUuid(uLo, uHi), decIdx, attObj);
                    keySink.recordUuid(uLo, uHi);
                    changed = true;
                }
            }
            const U32 localObjId = static_cast<U32>(attObj->getLocalID());
            if (localObjId != 0u &&
                sRoFrameAttachmentOwners.findU32(sRoFrameAttachmentOwners.objLocalIdSlots, localObjId) != decIdx)
            {
                sRoFrameAttachmentOwners.insertU32(sRoFrameAttachmentOwners.objLocalIdSlots, localObjId, decIdx);
                keySink.recordLocalId(localObjId);
                changed = true;
            }
            if (attObj->mDrawable.notNull())
            {
                const std::uint8_t effAttachPt = (attachPoint != 0u) ? attachPoint : attachmentPointIdOfObject(attObj);
                if (registerAttachmentDrawableForOwnerIdempotent(
                        attObj->mDrawable.get(), decIdx, keySink, effAttachPt))
                {
                    changed = true;
                }
            }
            return changed;
        };

        auto resolveBridgeDrawableOwnerAvatar = [](LLViewerObject* vobj) noexcept -> LLVOAvatar* {
            LLVOAvatar* ownerAv = vobj->getAvatar();
            if (!ownerAv)
            {
                for (LLViewerObject* p = static_cast<LLViewerObject*>(vobj->getParent());
                     p != nullptr;
                     p = static_cast<LLViewerObject*>(p->getParent()))
                {
                    if (p->isAvatar())
                    {
                        ownerAv = static_cast<LLVOAvatar*>(p);
                        break;
                    }
                    if (LLVOAvatar* pAv = p->getAvatar())
                    {
                        ownerAv = pAv;
                        break;
                    }
                }
                if (!ownerAv)
                {
                    LLViewerObject* rootEdit = vobj->getRootEdit();
                    if (rootEdit && !rootEdit->isDead())
                    {
                        ownerAv = rootEdit->getAvatar();
                    }
                }
            }
            return ownerAv;
        };

        const S32 curNumObjects = gObjectList.getNumObjects();
        const std::uint64_t curBridgeRevision = firedodo_step2a_cache::bridgePartitionRevision();
        bool reusedEntireOwnerTable = false;
        if constexpr (kCacheAttachmentOwnerHierarchy)
        {
            const std::size_t oldAvCount = sOwnerAvatarCaches.size();
            const std::size_t newAvCount = sRoFrameAvatarDecisions.size();
            if (!sOwnerTableSnapshotValid || sFrameOwnerFullRebuildRequired)
            {
                frameOwnerHierarchyMode = 4u;
            }
            else if (oldAvCount < 1u || newAvCount < 1u)
            {
                frameOwnerHierarchyMode = 3u;
            }
            if (sOwnerTableSnapshotValid &&
                !sFrameOwnerFullRebuildRequired &&
                oldAvCount >= 1u &&
                newAvCount >= 1u)
            {
                const std::size_t commonCount = std::min(oldAvCount, newAvCount);
                const std::size_t tailDepartedCount = (oldAvCount > newAvCount) ? (oldAvCount - newAvCount) : 0u;
                static thread_local std::vector<std::uint8_t> sSlotIdentityChangedMask;
                sSlotIdentityChangedMask.assign(std::max(oldAvCount, newAvCount), 0u);
                std::size_t identityChangedCount = tailDepartedCount;
                for (std::size_t di = 1u; di < commonCount; ++di)
                {
                    const auto& dec = sRoFrameAvatarDecisions[di];
                    const auto& snap = sOwnerAvatarCaches[di];
                    if (!snap.populated ||
                        dec.avatarp != snap.avatarp ||
                        !dec.avatarp ||
                        dec.avatarp->isDead() ||
                        dec.avLocalId != snap.avLocalId ||
                        dec.uuidLo != snap.uuidLo ||
                        dec.uuidHi != snap.uuidHi)
                    {
                        sSlotIdentityChangedMask[di] = 1u;
                        ++identityChangedCount;
                    }
                }
                const bool rosterCompatible = (identityChangedCount <= 16u);
                if (!rosterCompatible)
                {
                    frameOwnerHierarchyMode = 3u;
                }
                if (rosterCompatible)
                {
                    static thread_local std::vector<std::uint8_t> sDirtyAvatarMask;
                    sDirtyAvatarMask.assign(newAvCount, 0u);
                    std::size_t dirtyAvatarCount = 0u;
                    auto markAvatarDirty = [&](std::size_t di) noexcept {
                        if (di > 0u && di < newAvCount && sDirtyAvatarMask[di] == 0u)
                        {
                            sDirtyAvatarMask[di] = 1u;
                            ++dirtyAvatarCount;
                        }
                    };
                    for (std::size_t di = 1u; di < commonCount; ++di)
                    {
                        if (sSlotIdentityChangedMask[di] != 0u)
                        {
                            markAvatarDirty(di);
                        }
                    }
                    for (std::size_t di = oldAvCount; di < newAvCount; ++di)
                    {
                        markAvatarDirty(di);
                    }
                    for (const U32 dirtyAvId : sFrameDirtyOwnerAvatarLocalIds)
                    {
                        const std::uint16_t dIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(dirtyAvId);
                        if (dIdx != 0u && dIdx < newAvCount)
                        {
                            markAvatarDirty(dIdx);
                        }
                    }
                    if (!sFrameDirtyOwnerBranchRoots.empty())
                    {
                        for (std::size_t di = 1u; di < commonCount; ++di)
                        {
                            if (sDirtyAvatarMask[di] != 0u) continue;
                            for (const auto& rSnap : sOwnerAvatarCaches[di].roots)
                            {
                                if (std::find(
                                        sFrameDirtyOwnerBranchRoots.begin(),
                                        sFrameDirtyOwnerBranchRoots.end(),
                                        rSnap.rootObj) != sFrameDirtyOwnerBranchRoots.end())
                                {
                                    markAvatarDirty(di);
                                    break;
                                }
                            }
                        }
                    }

                    static thread_local std::vector<std::uint8_t> sFaceBindingVerifyMask;
                    sFaceBindingVerifyMask.assign(newAvCount, 0u);
                    if (sFrameAnyFaceBindingVerifyRequired)
                    {
                        for (std::size_t di = 1u; di < newAvCount; ++di)
                        {
                            const auto& dec = sRoFrameAvatarDecisions[di];
                            // Round 138/148: An untargeted face-binding epoch bump (ownerAvId==0)
                            // verifies visible live 3D avatars immediately, while settled Animated
                            // Proxies and off-frustum remote non-resuming avatars stay on their
                            // staggered audit unless explicitly targeted below or dirtied by tracker.
                            const bool isSettledProxySkipUntargetedVerify =
                                (dec.culledOffFrustum && !dec.isSelf && !dec.resume3D && !dec.isBakingImpostorThisFrame) ||
                                (animatedProxyModeOn &&
                                 dec.useAnimatedProxy &&
                                 dec.hasReadyAnimatedProxy &&
                                 dec.suppress3DInMainView &&
                                 !dec.isSelf &&
                                 !dec.resume3D &&
                                 !dec.proxyDiscoveryHold &&
                                 !dec.isBakingImpostorThisFrame &&
                                 !dec.preBakeUnsuppressThisFrame);
                            if (!isSettledProxySkipUntargetedVerify)
                            {
                                sFaceBindingVerifyMask[di] = 1u;
                            }
                        }
                    }
                    for (const U32 fbAvId : sFrameFaceBindingVerifyAvatarLocalIds)
                    {
                        const std::uint16_t dIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(fbAvId);
                        if (dIdx != 0u && dIdx < newAvCount)
                        {
                            sFaceBindingVerifyMask[dIdx] = 1u;
                        }
                    }

                    ClubAttachmentOwnerProfile reuseCounts{};
                    sFrameAvatarAttachmentRanges.resize(newAvCount);
                    sFrameActiveAvatarAttachmentPoints.clear();
                    const bool runParallelOwnerAudit =
                        !profileClubScene &&
                        ownerFaceBindingProbe == nullptr &&
                        newAvCount > 1u &&
                        firedodo_d3d12_cpu_c6::shouldParallelizeCrowdPhase(
                            firedodo_d3d12_cpu_c6::c6ParallelCrowdEnabled(),
                            newAvCount - 1u,
                            firedodo_d3d12_cpu_c6::kMinParallelOwnerAuditAvatars);
                    if (runParallelOwnerAudit)
                    {
                        struct ParallelOwnerAuditSlot
                        {
                            std::vector<LLViewerJointAttachment*> localActiveAttPts;
                            std::vector<AttachmentBranch*> touchedBranches;
                            std::size_t rootCount = 0u;
                            ClubAttachmentOwnerProfile counts{};
                            bool useCacheActiveAttPts = false;
                            bool markDirty = false;
                        };
                        static thread_local std::vector<ParallelOwnerAuditSlot> sParOwnerAuditSlots;
                        if (sParOwnerAuditSlots.size() < newAvCount)
                        {
                            sParOwnerAuditSlots.resize(newAvCount);
                        }
                        firedodo_d3d12_cpu_c6::sCpuC6Telemetry.ownerAuditParDispatches.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_cpu_c6::sCpuC6Telemetry.ownerAuditParAvatars.fetch_add(
                            static_cast<std::uint64_t>(newAvCount - 1u), std::memory_order_relaxed);
                        auto* const slotsPtr = sParOwnerAuditSlots.data();
                        const auto* const decisionsPtr = sRoFrameAvatarDecisions.data();
                        const std::uint8_t* const dirtyMaskPtr = sDirtyAvatarMask.data();
                        const std::uint8_t* const fbVerifyMaskPtr = sFaceBindingVerifyMask.data();
                        OwnerAvatarCacheEntry* const ownerCachesPtr = sOwnerAvatarCaches.data();
                        const auto* const branchesMapPtr = &sAttachmentBranches;
                        firedodo_d3d12_cutover::FiredodoD3D12MultiCorePool::instance().parallelFor(
                            newAvCount - 1u,
                            [slotsPtr,
                             decisionsPtr,
                             dirtyMaskPtr,
                             fbVerifyMaskPtr,
                             ownerCachesPtr,
                             branchesMapPtr,
                             oldAvCount,
                             frameNum,
                             &computeActiveAttPtsDigest,
                             &verifyCheckNodeReadOnly](std::size_t jobIdx) {
                                const std::size_t di = jobIdx + 1u;
                                const std::uint16_t decIdx = static_cast<std::uint16_t>(di);
                                const auto& dec = decisionsPtr[di];
                                LLVOAvatar* avatarp = dec.avatarp;
                                ParallelOwnerAuditSlot& slot = slotsPtr[di];
                                slot.localActiveAttPts.clear();
                                slot.touchedBranches.clear();
                                slot.rootCount = 0u;
                                slot.counts = {};
                                slot.useCacheActiveAttPts = false;
                                slot.markDirty = false;
                                if (!avatarp || avatarp->isDead())
                                {
                                    if (di < oldAvCount && !ownerCachesPtr[di].roots.empty())
                                    {
                                        slot.markDirty = true;
                                    }
                                    return;
                                }
                                const bool alreadyDirty = (dirtyMaskPtr[di] != 0u);
                                OwnerAvatarCacheEntry* avCachePtr =
                                    (!alreadyDirty && di < oldAvCount) ? &ownerCachesPtr[di] : nullptr;
                                firedodo_step2a_cache::OwnerAvatarAuditInput auditIn{};
                                auditIn.frameNum = frameNum;
                                auditIn.avatarIndex = static_cast<std::uint32_t>(di);
                                auditIn.alreadyDirty = alreadyDirty;
                                auditIn.hasFaceBindingProbe = false;
                                auditIn.hasFaceBindingMutation = (fbVerifyMaskPtr[di] != 0u);
                                auditIn.isSelf = dec.isSelf;
                                auditIn.suppress3DInMainView = dec.suppress3DInMainView;
                                auditIn.isBakingImpostor = dec.isBakingImpostorThisFrame;
                                auditIn.preBakeUnsuppress = dec.preBakeUnsuppressThisFrame;
                                auditIn.resume3D = dec.resume3D;
                                auditIn.isJellyDoll =
                                    dec.isJellyDoll && !(dec.hasValidGpuImpostor && dec.suppress3DInMainView);
                                auditIn.hasCachedActiveAttPts =
                                    (avCachePtr != nullptr && avCachePtr->hasCachedAttPts);
                                const auto auditDec =
                                    firedodo_step2a_cache::evaluateOwnerAvatarFastPathAudit(auditIn);
                                bool cachedAttPtsIntact = true;
                                if (!alreadyDirty && avCachePtr != nullptr && !auditDec.walkAttachmentPointMap)
                                {
                                    const bool canDeferSuppressedAttPtsDigest =
                                        dec.suppress3DInMainView &&
                                        !dec.isSelf &&
                                        !dec.isBakingImpostorThisFrame &&
                                        !dec.preBakeUnsuppressThisFrame &&
                                        !dec.resume3D &&
                                        !auditIn.isJellyDoll &&
                                        (((frameNum + static_cast<U32>(di)) & 7u) != 0u);
                                    bool cachedAttPtsMatched = canDeferSuppressedAttPtsDigest;
                                    if (!cachedAttPtsMatched)
                                    {
                                        std::size_t liveActiveRootCount = 0u;
                                        const std::uint64_t liveAttPtsDigest = computeActiveAttPtsDigest(
                                            avCachePtr->activeAttPts, liveActiveRootCount, cachedAttPtsIntact);
                                        cachedAttPtsMatched =
                                            cachedAttPtsIntact &&
                                            liveActiveRootCount == avCachePtr->activeRootCount &&
                                            liveAttPtsDigest == avCachePtr->cachedAttPtsDigest;
                                    }
                                    if (cachedAttPtsMatched)
                                    {
                                        slot.useCacheActiveAttPts = true;
                                        slot.rootCount = avCachePtr->activeRootCount;
                                        slot.counts.rootsRebuilt += avCachePtr->cachedSinglePrimRoots;
                                        slot.counts.hierarchyObjectsRebuilt += avCachePtr->cachedSinglePrimRoots;
                                        slot.counts.rootsReused += avCachePtr->cachedMultiPrimRoots;
                                        slot.counts.hierarchyObjectsReused += avCachePtr->cachedMultiPrimObjs;
                                        return;
                                    }
                                    cachedAttPtsIntact = false;
                                }
                                const bool verifyNodesNow = auditDec.verifyBranchNodes || !cachedAttPtsIntact;
                                std::size_t rootSnapIdx = 0u;
                                const AttachmentBranchCheckFace* singleFacesPtr =
                                    avCachePtr ? avCachePtr->singlePrimFaces.data() : nullptr;
                                bool avOk = !alreadyDirty;
                                if (avCachePtr)
                                {
                                    avCachePtr->activeAttPts.clear();
                                    avCachePtr->activeRootCount = 0u;
                                    avCachePtr->cachedSinglePrimRoots = 0u;
                                    avCachePtr->cachedMultiPrimRoots = 0u;
                                    avCachePtr->cachedMultiPrimObjs = 0u;
                                }
                                for (const auto& attPair : avatarp->mAttachmentPoints)
                                {
                                    LLViewerJointAttachment* attPt = attPair.second;
                                    if (!attPt || attPt->getIsHUDAttachment() || attPt->mAttachedObjects.empty())
                                    {
                                        continue;
                                    }
                                    slot.rootCount += attPt->mAttachedObjects.size();
                                    if (avCachePtr)
                                    {
                                        avCachePtr->activeAttPts.push_back(attPt);
                                        avCachePtr->activeRootCount += attPt->mAttachedObjects.size();
                                    }
                                    else
                                    {
                                        slot.localActiveAttPts.push_back(attPt);
                                    }
                                    if (!avOk) continue;
                                    for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                                    {
                                        if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment())
                                        {
                                            continue;
                                        }
                                        if (rootSnapIdx >= avCachePtr->roots.size())
                                        {
                                            avOk = false;
                                            break;
                                        }
                                        const OwnerCachedRootSnap& rSnap = avCachePtr->roots[rootSnapIdx++];
                                        if (rSnap.rootObj != attRoot.get() || rSnap.decIdx != decIdx)
                                        {
                                            avOk = false;
                                            break;
                                        }
                                        const bool nowSingle = attRoot->getChildren().empty();
                                        if (nowSingle != rSnap.isSinglePrim)
                                        {
                                            avOk = false;
                                            break;
                                        }
                                        if (nowSingle)
                                        {
                                            if (verifyNodesNow && !verifyCheckNodeReadOnly(rSnap.singleNode, singleFacesPtr))
                                            {
                                                avOk = false;
                                                break;
                                            }
                                            ++slot.counts.rootsRebuilt;
                                            ++slot.counts.hierarchyObjectsRebuilt;
                                            ++avCachePtr->cachedSinglePrimRoots;
                                        }
                                        else
                                        {
                                            auto itBr = branchesMapPtr->find(attRoot.get());
                                            AttachmentBranch* br =
                                                (itBr != branchesMapPtr->end())
                                                    ? const_cast<AttachmentBranch*>(&itBr->second)
                                                    : nullptr;
                                            if (!br || !br->checkValid || br->rootId != attRoot->getID())
                                            {
                                                avOk = false;
                                                break;
                                            }
                                            if (verifyNodesNow)
                                            {
                                                const std::size_t cnCount = br->checkNodes.size();
                                                const AttachmentBranchCheckNode* cnData = br->checkNodes.data();
                                                const AttachmentBranchCheckFace* cfData = br->checkFaces.data();
                                                for (std::size_t ni = 0u; ni < cnCount; ++ni)
                                                {
                                                    if (ni + 3u < cnCount)
                                                    {
                                                        _mm_prefetch(
                                                            reinterpret_cast<const char*>(cnData[ni + 3u].object),
                                                            _MM_HINT_T0);
                                                        if (cnData[ni + 2u].drawable != nullptr)
                                                        {
                                                            _mm_prefetch(
                                                                reinterpret_cast<const char*>(cnData[ni + 2u].drawable),
                                                                _MM_HINT_T0);
                                                        }
                                                    }
                                                    if (!verifyCheckNodeReadOnly(cnData[ni], cfData))
                                                    {
                                                        avOk = false;
                                                        break;
                                                    }
                                                }
                                                if (!avOk) break;
                                            }
                                            slot.touchedBranches.push_back(br);
                                            ++slot.counts.rootsReused;
                                            slot.counts.hierarchyObjectsReused += br->lastVisitedCount;
                                            ++avCachePtr->cachedMultiPrimRoots;
                                            avCachePtr->cachedMultiPrimObjs += br->lastVisitedCount;
                                        }
                                    }
                                }
                                slot.useCacheActiveAttPts = (avCachePtr != nullptr);
                                if (!alreadyDirty && avOk && avCachePtr && rootSnapIdx == avCachePtr->roots.size())
                                {
                                    std::size_t audRootCount = 0u;
                                    bool audIntact = false;
                                    avCachePtr->cachedAttPtsDigest = computeActiveAttPtsDigest(
                                        avCachePtr->activeAttPts, audRootCount, audIntact);
                                    avCachePtr->activeRootCount = audRootCount;
                                    avCachePtr->hasCachedAttPts = audIntact;
                                }
                                if (!alreadyDirty && (!avOk || (avCachePtr && rootSnapIdx != avCachePtr->roots.size())))
                                {
                                    slot.markDirty = true;
                                }
                            });
                        for (std::size_t di = 1u; di < newAvCount; ++di)
                        {
                            const ParallelOwnerAuditSlot& slot = sParOwnerAuditSlots[di];
                            auto& attachments = sFrameAvatarAttachmentRanges[di];
                            const auto& srcPts = slot.useCacheActiveAttPts
                                ? sOwnerAvatarCaches[di].activeAttPts
                                : slot.localActiveAttPts;
                            attachments = {sFrameActiveAvatarAttachmentPoints.size(), srcPts.size(), slot.rootCount};
                            if (!srcPts.empty())
                            {
                                sFrameActiveAvatarAttachmentPoints.insert(
                                    sFrameActiveAvatarAttachmentPoints.end(),
                                    srcPts.begin(),
                                    srcPts.end());
                            }
                            reuseCounts.rootsRebuilt += slot.counts.rootsRebuilt;
                            reuseCounts.hierarchyObjectsRebuilt += slot.counts.hierarchyObjectsRebuilt;
                            reuseCounts.rootsReused += slot.counts.rootsReused;
                            reuseCounts.hierarchyObjectsReused += slot.counts.hierarchyObjectsReused;
                            for (AttachmentBranch* br : slot.touchedBranches)
                            {
                                br->lastSeenFrame = frameNum;
                            }
                            if (slot.markDirty)
                            {
                                markAvatarDirty(di);
                            }
                        }
                    }
                    else
                    for (std::size_t di = 1u; di < newAvCount; ++di)
                    {
                        const std::uint16_t decIdx = static_cast<std::uint16_t>(di);
                        const auto& dec = sRoFrameAvatarDecisions[di];
                        LLVOAvatar* avatarp = dec.avatarp;
                        auto& attachments = sFrameAvatarAttachmentRanges[di];
                        attachments = {sFrameActiveAvatarAttachmentPoints.size(), 0u, 0u};
                        if (!avatarp || avatarp->isDead())
                        {
                            if (di < oldAvCount && !sOwnerAvatarCaches[di].roots.empty())
                            {
                                markAvatarDirty(di);
                            }
                            continue;
                        }
                        const bool alreadyDirty = (sDirtyAvatarMask[di] != 0u);
                        OwnerAvatarCacheEntry* avCachePtr = (!alreadyDirty && di < oldAvCount) ? &sOwnerAvatarCaches[di] : nullptr;
                        firedodo_step2a_cache::OwnerAvatarAuditInput auditIn{};
                        auditIn.frameNum = frameNum;
                        auditIn.avatarIndex = static_cast<std::uint32_t>(di);
                        auditIn.alreadyDirty = alreadyDirty;
                        auditIn.hasFaceBindingProbe = (ownerFaceBindingProbe != nullptr);
                        auditIn.hasFaceBindingMutation = (sFaceBindingVerifyMask[di] != 0u);
                        auditIn.isSelf = dec.isSelf;
                        auditIn.suppress3DInMainView = dec.suppress3DInMainView;
                        auditIn.isBakingImpostor = dec.isBakingImpostorThisFrame;
                        auditIn.preBakeUnsuppress = dec.preBakeUnsuppressThisFrame;
                        auditIn.resume3D = dec.resume3D;
                        auditIn.isJellyDoll = dec.isJellyDoll && !(dec.hasValidGpuImpostor && dec.suppress3DInMainView);
                        auditIn.hasCachedActiveAttPts = (avCachePtr != nullptr && avCachePtr->hasCachedAttPts);
                        const auto auditDec = firedodo_step2a_cache::evaluateOwnerAvatarFastPathAudit(auditIn);
                        bool cachedAttPtsIntact = true;
                        if (!alreadyDirty && avCachePtr != nullptr && !auditDec.walkAttachmentPointMap)
                        {
                            // Event-driven fast path: AttachmentOwnerInvalidationTracker catches
                            // attach/detach/child/death/face-binding mutations immediately, AND we
                            // validate the small cached activeAttPts mAttachedObjects digest in
                            // O(active_pts) every frame (or 1/8 staggered frames for settled suppressed proxies/impostors).
                            const bool canDeferSuppressedAttPtsDigest =
                                dec.suppress3DInMainView &&
                                !dec.isSelf &&
                                !dec.isBakingImpostorThisFrame &&
                                !dec.preBakeUnsuppressThisFrame &&
                                !dec.resume3D &&
                                !auditIn.isJellyDoll &&
                                ownerFaceBindingProbe == nullptr &&
                                (((frameNum + static_cast<U32>(di)) & 7u) != 0u);
                            bool cachedAttPtsMatched = canDeferSuppressedAttPtsDigest;
                            if (!cachedAttPtsMatched)
                            {
                                std::size_t liveActiveRootCount = 0u;
                                const std::uint64_t liveAttPtsDigest = computeActiveAttPtsDigest(
                                    avCachePtr->activeAttPts, liveActiveRootCount, cachedAttPtsIntact);
                                cachedAttPtsMatched =
                                    cachedAttPtsIntact &&
                                    liveActiveRootCount == avCachePtr->activeRootCount &&
                                    liveAttPtsDigest == avCachePtr->cachedAttPtsDigest;
                            }
                            if (cachedAttPtsMatched)
                            {
                                sFrameActiveAvatarAttachmentPoints.insert(
                                    sFrameActiveAvatarAttachmentPoints.end(),
                                    avCachePtr->activeAttPts.begin(),
                                    avCachePtr->activeAttPts.end());
                                attachments.pointCount = avCachePtr->activeAttPts.size();
                                attachments.rootCount = avCachePtr->activeRootCount;
                                reuseCounts.rootsRebuilt += avCachePtr->cachedSinglePrimRoots;
                                reuseCounts.hierarchyObjectsRebuilt += avCachePtr->cachedSinglePrimRoots;
                                reuseCounts.rootsReused += avCachePtr->cachedMultiPrimRoots;
                                reuseCounts.hierarchyObjectsReused += avCachePtr->cachedMultiPrimObjs;
                                continue;
                            }
                            cachedAttPtsIntact = false;
                        }
                        const bool verifyNodesNow = auditDec.verifyBranchNodes || !cachedAttPtsIntact;
                        std::size_t rootSnapIdx = 0u;
                        const AttachmentBranchCheckFace* singleFacesPtr = avCachePtr ? avCachePtr->singlePrimFaces.data() : nullptr;
                        bool avOk = !alreadyDirty;
                        if (avCachePtr)
                        {
                            avCachePtr->activeAttPts.clear();
                            avCachePtr->activeRootCount = 0u;
                            avCachePtr->cachedSinglePrimRoots = 0u;
                            avCachePtr->cachedMultiPrimRoots = 0u;
                            avCachePtr->cachedMultiPrimObjs = 0u;
                        }
                        for (const auto& attPair : avatarp->mAttachmentPoints)
                        {
                            LLViewerJointAttachment* attPt = attPair.second;
                            if (!attPt || attPt->getIsHUDAttachment() || attPt->mAttachedObjects.empty()) continue;
                            sFrameActiveAvatarAttachmentPoints.push_back(attPt);
                            ++attachments.pointCount;
                            attachments.rootCount += attPt->mAttachedObjects.size();
                            if (avCachePtr)
                            {
                                avCachePtr->activeAttPts.push_back(attPt);
                                avCachePtr->activeRootCount += attPt->mAttachedObjects.size();
                            }
                            if (!avOk) continue;
                            for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                            {
                                if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                                if (rootSnapIdx >= avCachePtr->roots.size())
                                {
                                    avOk = false;
                                    break;
                                }
                                OwnerCachedRootSnap& rSnap = avCachePtr->roots[rootSnapIdx++];
                                if (rSnap.rootObj != attRoot.get() || rSnap.decIdx != decIdx)
                                {
                                    avOk = false;
                                    break;
                                }
                                const bool nowSingle = attRoot->getChildren().empty();
                                if (nowSingle != rSnap.isSinglePrim)
                                {
                                    avOk = false;
                                    break;
                                }
                                if (nowSingle)
                                {
                                    if (verifyNodesNow && !verifyCheckNode(rSnap.singleNode, singleFacesPtr))
                                    {
                                        avOk = false;
                                        break;
                                    }
                                    ++reuseCounts.rootsRebuilt;
                                    ++reuseCounts.hierarchyObjectsRebuilt;
                                    ++avCachePtr->cachedSinglePrimRoots;
                                }
                                else
                                {
                                    auto itBr = sAttachmentBranches.find(attRoot.get());
                                    AttachmentBranch* br = (itBr != sAttachmentBranches.end()) ? &itBr->second : nullptr;
                                    if (!br || !br->checkValid || br->rootId != attRoot->getID())
                                    {
                                        avOk = false;
                                        break;
                                    }
                                    if (verifyNodesNow)
                                    {
                                        const std::size_t cnCount = br->checkNodes.size();
                                        AttachmentBranchCheckNode* cnData = br->checkNodes.data();
                                        const AttachmentBranchCheckFace* cfData = br->checkFaces.data();
                                        for (std::size_t ni = 0u; ni < cnCount; ++ni)
                                        {
                                            if (ni + 3u < cnCount)
                                            {
                                                _mm_prefetch(
                                                    reinterpret_cast<const char*>(cnData[ni + 3u].object),
                                                    _MM_HINT_T0);
                                                if (cnData[ni + 2u].drawable != nullptr)
                                                {
                                                    _mm_prefetch(
                                                        reinterpret_cast<const char*>(cnData[ni + 2u].drawable),
                                                        _MM_HINT_T0);
                                                }
                                            }
                                            if (!verifyCheckNode(cnData[ni], cfData))
                                            {
                                                avOk = false;
                                                break;
                                            }
                                        }
                                        if (!avOk) break;
                                    }
                                    br->lastSeenFrame = frameNum;
                                    ++reuseCounts.rootsReused;
                                    reuseCounts.hierarchyObjectsReused += br->lastVisitedCount;
                                    ++avCachePtr->cachedMultiPrimRoots;
                                    avCachePtr->cachedMultiPrimObjs += br->lastVisitedCount;
                                }
                            }
                        }
                        if (!alreadyDirty && avOk && avCachePtr && rootSnapIdx == avCachePtr->roots.size())
                        {
                            std::size_t audRootCount = 0u;
                            bool audIntact = false;
                            avCachePtr->cachedAttPtsDigest = computeActiveAttPtsDigest(
                                avCachePtr->activeAttPts, audRootCount, audIntact);
                            avCachePtr->activeRootCount = audRootCount;
                            avCachePtr->hasCachedAttPts = audIntact;
                        }
                        if (!alreadyDirty && (!avOk || (avCachePtr && rootSnapIdx != avCachePtr->roots.size())))
                        {
                            markAvatarDirty(di);
                        }
                    }

                    constexpr std::size_t kMaxIncrementalDirtyAvatars =
                        firedodo_d3d12_cpu_c6::kMaxIncrementalDirtyAvatarsC6;
                    if ((dirtyAvatarCount + tailDepartedCount) <= kMaxIncrementalDirtyAvatars)
                    {
                        bool canCacheIncremental = true;
                        bool anyMappingChanged = false;
                        if (dirtyAvatarCount > 0u || tailDepartedCount > 0u)
                        {
                            // Pass 1: erase ALL dirty/departing/swapped avatars' old keys and branches first so
                            // child-list edits, avatar departures, or transferred attachments never leave stale aliases.
                            for (std::size_t di = 1u; di < oldAvCount; ++di)
                            {
                                const bool slotRemoved = (di >= newAvCount);
                                const bool slotIdChanged = slotRemoved || (sSlotIdentityChangedMask[di] != 0u);
                                if (!slotRemoved && sDirtyAvatarMask[di] == 0u) continue;
                                if (sOwnerAvatarCaches[di].populated)
                                {
                                    eraseAvatarKeysFromOwnerTable(sOwnerAvatarCaches[di], static_cast<std::uint16_t>(di));
                                    attInvalidationTracker.unregisterAvatarSinglePrims(sOwnerAvatarCaches[di].avLocalId);
                                    for (const auto& rSnap : sOwnerAvatarCaches[di].roots)
                                    {
                                        if (!rSnap.isSinglePrim && rSnap.rootObj != nullptr)
                                        {
                                            auto itBr = sAttachmentBranches.find(rSnap.rootObj);
                                            if (itBr != sAttachmentBranches.end())
                                            {
                                                sAttachmentBranchNodes -= itBr->second.nodes.size();
                                                sAttachmentBranches.erase(itBr);
                                            }
                                            attInvalidationTracker.unregisterBranch(rSnap.rootObj);
                                        }
                                    }
                                    if (slotIdChanged)
                                    {
                                        eraseAvatarIdentityFromOwnerTable(
                                            sOwnerAvatarCaches[di], static_cast<std::uint16_t>(di));
                                        sOwnerAvatarCaches[di].populated = false;
                                        anyMappingChanged = true;
                                    }
                                }
                            }
                            if (newAvCount != oldAvCount)
                            {
                                sOwnerAvatarCaches.resize(newAvCount);
                            }
                            if (sOwnerAvatarPrimVbSummaries.size() != newAvCount)
                            {
                                sOwnerAvatarPrimVbSummaries.resize(newAvCount);
                            }
                            if (sOwnerAvatarPrimSummaryComplete.size() != newAvCount)
                            {
                                sOwnerAvatarPrimSummaryComplete.resize(newAvCount, 0u);
                            }
                            for (std::size_t di = 1u; di < newAvCount; ++di)
                            {
                                if (sDirtyAvatarMask[di] != 0u ||
                                    (di < oldAvCount && sSlotIdentityChangedMask[di] != 0u))
                                {
                                    sOwnerAvatarPrimVbSummaries[di].clear();
                                    sOwnerAvatarPrimSummaryComplete[di] = 0u;
                                }
                            }
                            // Pass 2: re-populate ONLY dirty/arrived/relocated avatars (all other avatars stay untouched in O(1)).
                            for (std::size_t di = 1u; di < newAvCount; ++di)
                            {
                                if (sDirtyAvatarMask[di] == 0u) continue;
                                const std::uint16_t decIdx = static_cast<std::uint16_t>(di);
                                const auto& dec = sRoFrameAvatarDecisions[di];
                                if (di >= oldAvCount || sSlotIdentityChangedMask[di] != 0u)
                                {
                                    attInvalidationTracker.registerAvatar(dec.avatarp, dec.avLocalId);
                                    sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.avPtrSlots, dec.avatarp, decIdx);
                                    sRoFrameAttachmentOwners.insertUuidPrehashed(
                                        dec.uuidLo,
                                        dec.uuidHi,
                                        RoFrameAttachmentOwnerTable::hashUuid(dec.uuidLo, dec.uuidHi),
                                        decIdx,
                                        dec.avatarp);
                                    if (dec.avLocalId != 0u)
                                    {
                                        sRoFrameAttachmentOwners.insertU32(
                                            sRoFrameAttachmentOwners.avLocalIdSlots, dec.avLocalId, decIdx);
                                    }
                                    anyMappingChanged = true;
                                }
                                const bool wasPopulated = sOwnerAvatarCaches[di].populated;
                                const std::uint64_t prevHash = sOwnerAvatarCaches[di].mappingHash;
                                populateAvatarOwnerEntry(di, sOwnerAvatarCaches[di], reuseCounts, false, canCacheIncremental);
                                if (!wasPopulated || sOwnerAvatarCaches[di].mappingHash != prevHash)
                                {
                                    anyMappingChanged = true;
                                }
                                if (dec.avLocalId != 0u)
                                {
                                    ++sAvatarAttachmentDirtyEpoch[dec.avLocalId];
                                }
                            }
                        }

                        static thread_local U32 sLastIncBridgeScanFrame = 0u;
                        const bool bridgeRevChanged = (sOwnerTableBridgeRevision != curBridgeRevision);
                        const bool periodicBridgeAudit = ((frameNum & 255u) == 0u);
                        const bool anyNewAvatarPlaced =
                            (newAvCount > oldAvCount) || (identityChangedCount > tailDepartedCount);
                        const bool needBridgeScan =
                            periodicBridgeAudit ||
                            anyNewAvatarPlaced ||
                            (bridgeRevChanged &&
                             (frameNum < sLastIncBridgeScanFrame ||
                              (frameNum - sLastIncBridgeScanFrame) >= 64u));
                        if (canCacheIncremental && needBridgeScan && LLWorld::instanceExists())
                        {
                            sLastIncBridgeScanFrame = frameNum;
                            static thread_local std::vector<LLSpatialGroup*> sVerifyBridgeStack;
                            for (LLViewerRegion* reg : LLWorld::getInstance()->getRegionList())
                            {
                                if (!reg) continue;
                                LLSpatialPartition* bridgePart = reg->getSpatialPartition(LLViewerRegion::PARTITION_BRIDGE);
                                if (!bridgePart || !bridgePart->mOctree) continue;
                                LLSpatialGroup* rootSg = static_cast<LLSpatialGroup*>(bridgePart->mOctree->getListener(0));
                                if (!rootSg || rootSg->isDead()) continue;
                                sVerifyBridgeStack.clear();
                                sVerifyBridgeStack.push_back(rootSg);
                                while (!sVerifyBridgeStack.empty())
                                {
                                    LLSpatialGroup* sg = sVerifyBridgeStack.back();
                                    sVerifyBridgeStack.pop_back();
                                    if (!sg || sg->isDead()) continue;
                                    for (auto eIt = sg->getDataBegin(), eEnd = sg->getDataEnd(); eIt != eEnd; ++eIt)
                                    {
                                        const LLViewerOctreeEntry* octEntry = eIt->get();
                                        LLDrawable* bd = octEntry ? static_cast<LLDrawable*>(octEntry->getDrawable()) : nullptr;
                                        if (!bd || bd->isDead()) continue;
                                        LLViewerObject* vobj = bd->getVObj();
                                        if (!vobj || vobj->isDead() || vobj->isHUDAttachment() || !vobj->isAttachment()) continue;
                                        if (isBridgeDrawableAlreadyCovered(bd, vobj))
                                        {
                                            continue;
                                        }
                                        LLVOAvatar* ownerAv = resolveBridgeDrawableOwnerAvatar(vobj);
                                        const std::uint16_t bDecIdx = ownerAv ? sRoFrameAttachmentOwners.findByAvatar(ownerAv) : 0u;
                                        if (bDecIdx != 0u && bDecIdx < sOwnerAvatarCaches.size())
                                        {
                                            auto& bCache = sOwnerAvatarCaches[bDecIdx];
                                            const std::uint8_t bAttPt = attachmentPointIdOfObject(vobj);
                                            const bool objAdded = registerAttachmentObjectForOwnerIdempotent(vobj, bDecIdx, bCache, bAttPt);
                                            const bool drwAdded = registerAttachmentDrawableForOwnerIdempotent(bd, bDecIdx, bCache, bAttPt);
                                            if (objAdded || drwAdded)
                                            {
                                                anyMappingChanged = true;
                                                if (bDecIdx < sOwnerAvatarPrimSummaryComplete.size())
                                                {
                                                    sOwnerAvatarPrimSummaryComplete[bDecIdx] = 0u;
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
                                                    sVerifyBridgeStack.push_back(childSg);
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        if (canCacheIncremental)
                        {
                            if (anyMappingChanged)
                            {
                                ++sOwnerTableGeneration;
                            }
                            sOwnerTableNumObjects = curNumObjects;
                            if (needBridgeScan)
                            {
                                sOwnerTableBridgeRevision = curBridgeRevision;
                            }
                            clubAttachmentOwners = reuseCounts;
                            tOwnerObjectList = clubNow();
                            tOwnerBridge = tOwnerObjectList;
                            reusedEntireOwnerTable = true;
                            frameOwnerHierarchyMode = needBridgeScan ? 2u : (dirtyAvatarCount > 0u ? 1u : 0u);
                            const bool pureTableReuse = (dirtyAvatarCount == 0u && !anyMappingChanged);
                            clubOwnerFaceValidation.reusedTable = pureTableReuse;
                            if (ownerFaceBindingProbe) ownerFaceBindingProbe->reusedTable = pureTableReuse;
                        }
                        else if (frameOwnerHierarchyMode == 0u)
                        {
                            frameOwnerHierarchyMode = 3u;
                        }
                    }
                    else if (frameOwnerHierarchyMode == 0u)
                    {
                        frameOwnerHierarchyMode = 3u;
                    }
                }
            }
        }

        if (!reusedEntireOwnerTable)
        {
            attInvalidationTracker.clearTrackedAvatarsAndSinglePrims();
            clubAttachmentOwners = {};
            sRoFrameAttachmentOwners.beginFrame();
            const std::size_t newAvCount = sRoFrameAvatarDecisions.size();
            sOwnerAvatarCaches.resize(newAvCount);
            sOwnerAvatarPrimVbSummaries.resize(newAvCount);
            sOwnerAvatarPrimSummaryComplete.assign(newAvCount, 0u);
            if (newAvCount > 0u)
            {
                sOwnerAvatarCaches[0] = {};
                sOwnerAvatarPrimVbSummaries[0].clear();
            }
            for (std::size_t di = 1u; di < newAvCount; ++di)
            {
                const std::uint16_t decIdx = static_cast<std::uint16_t>(di);
                const auto& dec = sRoFrameAvatarDecisions[di];
                attInvalidationTracker.registerAvatar(dec.avatarp, dec.avLocalId);
                sRoFrameAttachmentOwners.insertPtr(sRoFrameAttachmentOwners.avPtrSlots, dec.avatarp, decIdx);
                sRoFrameAttachmentOwners.insertUuidPrehashed(
                    dec.uuidLo,
                    dec.uuidHi,
                    RoFrameAttachmentOwnerTable::hashUuid(dec.uuidLo, dec.uuidHi),
                    decIdx,
                    dec.avatarp);
                if (dec.avLocalId != 0u)
                {
                    sRoFrameAttachmentOwners.insertU32(
                        sRoFrameAttachmentOwners.avLocalIdSlots, dec.avLocalId, decIdx);
                }
            }
            bool canCacheFullOwnerSnapshot = kCacheAttachmentOwnerHierarchy;

            sFrameAvatarAttachmentRanges.resize(newAvCount);
            sFrameActiveAvatarAttachmentPoints.clear();
            for (std::size_t di = 1u; di < newAvCount; ++di)
            {
                populateAvatarOwnerEntry(di, sOwnerAvatarCaches[di], clubAttachmentOwners, true, canCacheFullOwnerSnapshot);
            }
            tOwnerObjectList = clubNow();
            bool hadObjectListExtras = false;
            const bool needObjectListFallbackScan =
                curNumObjects <= 16384 &&
                (!sOwnerTableEverBuilt ||
                 curNumObjects != sOwnerTableNumObjects ||
                 sFrameOwnerFullRebuildRequired ||
                 ((frameNum & 63u) == 0u));
            if (needObjectListFallbackScan)
            {
                for (S32 oi = 0; oi < curNumObjects; ++oi)
                {
                    LLViewerObject* vobj = gObjectList.getObject(oi);
                    if (!vobj) continue;
                    if (sRoFrameAttachmentOwners.findPtr(sRoFrameAttachmentOwners.visitedObjPtrSlots, vobj) != 0u)
                    {
                        continue;
                    }
                    if (vobj->isDead() || vobj->isHUDAttachment() ||
                        (!vobj->isAttachment() && vobj->getParent() == nullptr)) continue;
                    LLVOAvatar* ownerAv = vobj->getAvatar();
                    if (!ownerAv)
                    {
                        for (LLViewerObject* p = static_cast<LLViewerObject*>(vobj->getParent());
                             p != nullptr;
                             p = static_cast<LLViewerObject*>(p->getParent()))
                        {
                            if (p->isAvatar())
                            {
                                ownerAv = static_cast<LLVOAvatar*>(p);
                                break;
                            }
                            if (LLVOAvatar* pAv = p->getAvatar())
                            {
                                ownerAv = pAv;
                                break;
                            }
                        }
                    }
                    if (ownerAv && ownerAv != vobj)
                    {
                        const std::uint16_t decIdx = sRoFrameAttachmentOwners.findByAvatar(ownerAv);
                        if (decIdx != 0u && decIdx < sOwnerAvatarCaches.size())
                        {
                            registerAttachmentObjectForOwner(vobj, decIdx, false, &sOwnerAvatarCaches[decIdx]);
                            if (decIdx < sOwnerAvatarPrimSummaryComplete.size())
                            {
                                sOwnerAvatarPrimSummaryComplete[decIdx] = 0u;
                            }
                            hadObjectListExtras = true;
                        }
                    }
                }
            }
            // Also walk PARTITION_BRIDGE octrees in active regions to catch any unrigged spatial bridge VBOs
            // batched at the spatial-group level (where per-face VBOs may differ from LLSpatialGroup mBufferMap).
            tOwnerBridge = clubNow();
            if (LLWorld::instanceExists())
            {
                static thread_local std::vector<LLSpatialGroup*> sBridgeOctreeStack;
                for (LLViewerRegion* reg : LLWorld::getInstance()->getRegionList())
                {
                    if (!reg) continue;
                    LLSpatialPartition* bridgePart = reg->getSpatialPartition(LLViewerRegion::PARTITION_BRIDGE);
                    if (!bridgePart || !bridgePart->mOctree) continue;
                    LLSpatialGroup* rootSg = static_cast<LLSpatialGroup*>(bridgePart->mOctree->getListener(0));
                    if (!rootSg || rootSg->isDead()) continue;
                    sBridgeOctreeStack.clear();
                    sBridgeOctreeStack.push_back(rootSg);
                    while (!sBridgeOctreeStack.empty())
                    {
                        LLSpatialGroup* sg = sBridgeOctreeStack.back();
                        sBridgeOctreeStack.pop_back();
                        if (!sg || sg->isDead()) continue;
                        for (auto eIt = sg->getDataBegin(), eEnd = sg->getDataEnd(); eIt != eEnd; ++eIt)
                        {
                            const LLViewerOctreeEntry* octEntry = eIt->get();
                            LLDrawable* bd = octEntry ? static_cast<LLDrawable*>(octEntry->getDrawable()) : nullptr;
                            if (!bd || bd->isDead()) continue;
                            LLViewerObject* vobj = bd->getVObj();
                            if (!vobj || vobj->isDead() || vobj->isHUDAttachment() || !vobj->isAttachment()) continue;
                            if (isBridgeDrawableAlreadyCovered(bd, vobj))
                            {
                                continue;
                            }
                            LLVOAvatar* ownerAv = resolveBridgeDrawableOwnerAvatar(vobj);
                            const std::uint16_t decIdx = ownerAv ? sRoFrameAttachmentOwners.findByAvatar(ownerAv) : 0u;
                            if (decIdx != 0u && decIdx < sOwnerAvatarCaches.size())
                            {
                                const std::uint8_t bAttPt = attachmentPointIdOfObject(vobj);
                                const bool bObjAdd = registerAttachmentObjectForOwnerIdempotent(vobj, decIdx, sOwnerAvatarCaches[decIdx], bAttPt);
                                const bool bDrwAdd = registerAttachmentDrawableForOwnerIdempotent(bd, decIdx, sOwnerAvatarCaches[decIdx], bAttPt);
                                if ((bObjAdd || bDrwAdd) && decIdx < sOwnerAvatarPrimSummaryComplete.size())
                                {
                                    sOwnerAvatarPrimSummaryComplete[decIdx] = 0u;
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
                                        sBridgeOctreeStack.push_back(childSg);
                                    }
                                }
                            }
                        }
                    }
                }
            }
            std::uint64_t combinedFullHash = 14695981039346656037ULL;
            for (std::size_t di = 1u; di < newAvCount; ++di)
            {
                const auto& c = sOwnerAvatarCaches[di];
                combinedFullHash = (combinedFullHash ^ c.uuidLo ^ c.uuidHi) * 1099511628211ULL;
                combinedFullHash = (combinedFullHash ^ c.mappingHash) * 1099511628211ULL;
            }
            if (!sOwnerTableEverBuilt || combinedFullHash != sLastFullOwnerMappingHash)
            {
                ++sOwnerTableGeneration;
                sLastFullOwnerMappingHash = combinedFullHash;
            }
            sOwnerTableEverBuilt = true;
            sOwnerTableNumObjects = curNumObjects;
            sOwnerTableBridgeRevision = curBridgeRevision;
            (void)hadObjectListExtras;
            sOwnerTableSnapshotValid = canCacheFullOwnerSnapshot;
        }
        if (sOwnerTableSnapshotValid && !sOwnerAvatarCaches.empty())
        {
            sPrevOwnerSlotOrder.resize(sOwnerAvatarCaches.size());
            sPrevOwnerSlotOrder[0] = {};
            for (std::size_t di = 1u; di < sOwnerAvatarCaches.size(); ++di)
            {
                const auto& c = sOwnerAvatarCaches[di];
                sPrevOwnerSlotOrder[di] = {c.avatarp, c.avLocalId, c.uuidLo, c.uuidHi};
            }
        }
        else
        {
            sPrevOwnerSlotOrder.clear();
        }
    }
    }

    namespace
    {
        // Round 29: the world matrix an unrigged attachment drawable had on its avatar's last
        // refresh frame (firedodo_d3d12_avatar_skin_cadence::holdsAttachmentPose).
        struct AttachmentPoseSnapshot
        {
            LLMatrix4 world;
            std::array<float, 3> ownerPos{0.0f, 0.0f, 0.0f};
            std::uint64_t notedCall = 0u;
            U32 snapshotFrame = 0u;
            U32 seenFrame = 0u;
            U32 owner = 0u;  // avatar local id
            U32 object = 0u; // local id of the prim
            bool tracked = false;
            bool valid = false;
        };

        // A drawable drawn from a snapshot until restoreUnriggedAttachmentPoses.
        struct HeldAttachmentPose
        {
            LLPointer<LLDrawable> drawable;
            LLMatrix4 live;
            LLMatrix4 held;
        };

        struct CachedUnriggedPoseTarget
        {
            LLDrawable* drawable = nullptr;
            U32 objectLocalId = 0u;
        };
        struct AvatarUnriggedPoseCacheEntry
        {
            U64 attachmentDirtyEpoch = 0u;
            U64 ownerTableGeneration = 0u;
            U32 lastUsedFrame = 0u;
            std::vector<CachedUnriggedPoseTarget> targets;
        };

        std::unordered_map<const LLDrawable*, AttachmentPoseSnapshot> sAttachmentPoseSnapshots;
        std::unordered_map<U32, AvatarUnriggedPoseCacheEntry> sAvatarUnriggedPoseCache;
        std::vector<HeldAttachmentPose> sHeldAttachmentPoses;
        std::uint64_t sAttachmentPoseHoldCalls = 0u;

        bool sameMatrix(const LLMatrix4& a, const LLMatrix4& b) noexcept
        {
            return std::memcmp(a.mMatrix, b.mMatrix, sizeof(a.mMatrix)) == 0;
        }
    }

    void restoreUnriggedAttachmentPoses() noexcept
    {
        for (HeldAttachmentPose& held : sHeldAttachmentPoses)
        {
            LLDrawable* drawable = held.drawable.get();
            if (!drawable)
            {
                continue;
            }
            // Whatever moved the drawable during the record wrote a newer matrix: keep it.
            if (sameMatrix(drawable->getWorldMatrix(), held.held))
            {
                drawable->getXform()->setWorldMatrix(held.live);
            }
            else
            {
                ++sSkinCadenceWindow.poseRestoreSkips;
            }
        }
        sHeldAttachmentPoses.clear();
    }

    void holdUnriggedAttachmentPoses(U32 frameNum, const std::vector<AvatarAttachmentRange>& ranges,
                                     const std::vector<LLViewerJointAttachment*>& points) noexcept
    {
        namespace skin = firedodo_d3d12_avatar_skin_cadence;
        restoreUnriggedAttachmentPoses(); // in case a record ended without its restore
        if (!skin::attachmentPoseHoldRequested())
        {
            ++sSkinCadenceWindow.poseHoldOffFrames;
            sAttachmentPoseSnapshots.clear();
            sAvatarUnriggedPoseCache.clear();
            return;
        }
        const U64 curOwnerGen = sceneCrowdPrepassTlsState().ownerTableGeneration;
        if ((frameNum & 255u) == 0u && !sAvatarUnriggedPoseCache.empty())
        {
            for (auto it = sAvatarUnriggedPoseCache.begin(); it != sAvatarUnriggedPoseCache.end();)
            {
                const bool stale = frameNum < it->second.lastUsedFrame ||
                    (frameNum - it->second.lastUsedFrame) > 256u;
                it = stale ? sAvatarUnriggedPoseCache.erase(it) : std::next(it);
            }
        }
        const std::uint64_t call = ++sAttachmentPoseHoldCalls;
        const std::size_t decisionCount = std::min(sRoFrameAvatarDecisions.size(), ranges.size());
        for (std::size_t di = 1u; di < decisionCount; ++di)
        {
            const FrameAvatarDecisionEntry& dec = sRoFrameAvatarDecisions[di];
            // Self, avatars that re-skin every frame and bakes (which capture the current pose) draw
            // live, and avatars without 3D parts in the main view need nothing.
            if (dec.skinCadence <= 1u || dec.isSelf || !dec.avatarp || dec.avatarp->isDead() ||
                dec.avatarp->isControlAvatar() || dec.isInvisible || dec.isCloudUnready || dec.isJellyDoll ||
                dec.culledOffFrustum || dec.suppress3DInMainView || dec.isBakingImpostorThisFrame)
            {
                continue;
            }
            const AvatarAttachmentRange& range = ranges[di];
            if (range.firstPoint > points.size() || range.pointCount > points.size() - range.firstPoint)
            {
                continue;
            }
            const bool refresh = skin::refreshesThisFrame(dec.skinCadence, frameNum, dec.skinStagger);
            auto notePose = [&](LLDrawable* drawable, U32 objectLocalId) {
                AttachmentPoseSnapshot& snap = sAttachmentPoseSnapshots[drawable];
                if (snap.notedCall == call)
                {
                    return;
                }
                if (!snap.tracked || snap.owner != dec.avLocalId || snap.object != objectLocalId ||
                    !skin::snapshotContinues(snap.seenFrame, frameNum))
                {
                    snap = AttachmentPoseSnapshot{};
                    snap.tracked = true;
                    snap.owner = dec.avLocalId;
                    snap.object = objectLocalId;
                }
                snap.notedCall = call;
                snap.seenFrame = frameNum;
                const LLMatrix4& live = drawable->getWorldMatrix();
                if (refresh)
                {
                    snap.world = live;
                    snap.ownerPos = dec.renderCenterWorld;
                    snap.snapshotFrame = frameNum;
                    snap.valid = true;
                    ++sSkinCadenceWindow.poseSnapshots;
                    return;
                }
                const float dx = dec.renderCenterWorld[0] - snap.ownerPos[0];
                const float dy = dec.renderCenterWorld[1] - snap.ownerPos[1];
                const float dz = dec.renderCenterWorld[2] - snap.ownerPos[2];
                if (!skin::holdsAttachmentPose(dec.skinCadence, frameNum, dec.skinStagger, snap.valid,
                                               snap.snapshotFrame, dx * dx + dy * dy + dz * dz))
                {
                    snap.valid = false; // live until the next refresh
                    ++sSkinCadenceWindow.poseLive;
                    return;
                }
                ++sSkinCadenceWindow.poseHolds;
                if (!sameMatrix(live, snap.world))
                {
                    sHeldAttachmentPoses.push_back({LLPointer<LLDrawable>(drawable), live, snap.world});
                    drawable->getXform()->setWorldMatrix(snap.world);
                }
            };
            // Round 49: on non-refresh hold frames (7/8 of frames for cadence-8 club avatars), replay
            // the small cached list of unrigged drawables instead of walking all ~60 rigged roots and
            // children per avatar. Refresh frames rebuild the cache via the full attachment walk.
            bool usedCachedPoseTargets = false;
            AvatarUnriggedPoseCacheEntry* poseCacheEntry = nullptr;
            if (dec.avLocalId != 0u)
            {
                if (!refresh)
                {
                    auto itPoseCache = sAvatarUnriggedPoseCache.find(dec.avLocalId);
                    if (itPoseCache != sAvatarUnriggedPoseCache.end() &&
                        itPoseCache->second.attachmentDirtyEpoch == dec.attachmentDirtyEpoch &&
                        itPoseCache->second.ownerTableGeneration == curOwnerGen)
                    {
                        bool allAlive = true;
                        for (const CachedUnriggedPoseTarget& target : itPoseCache->second.targets)
                        {
                            if (!target.drawable || target.drawable->isDead())
                            {
                                allAlive = false;
                                break;
                            }
                        }
                        if (allAlive)
                        {
                            itPoseCache->second.lastUsedFrame = frameNum;
                            for (const CachedUnriggedPoseTarget& target : itPoseCache->second.targets)
                            {
                                notePose(target.drawable, target.objectLocalId);
                            }
                            usedCachedPoseTargets = true;
                        }
                    }
                }
                if (!usedCachedPoseTargets)
                {
                    poseCacheEntry = &sAvatarUnriggedPoseCache[dec.avLocalId];
                    poseCacheEntry->attachmentDirtyEpoch = dec.attachmentDirtyEpoch;
                    poseCacheEntry->ownerTableGeneration = curOwnerGen;
                    poseCacheEntry->lastUsedFrame = frameNum;
                    poseCacheEntry->targets.clear();
                }
            }
            if (usedCachedPoseTargets)
            {
                continue;
            }
            for (std::size_t pi = range.firstPoint; pi < range.firstPoint + range.pointCount; ++pi)
            {
                const LLViewerJointAttachment* point = points[pi];
                if (!point || point->getIsHUDAttachment())
                {
                    continue;
                }
                for (const LLPointer<LLViewerObject>& root : point->mAttachedObjects)
                {
                    LLViewerObject* rootObj = root.get();
                    if (!rootObj || rootObj->isDead() || rootObj->isHUDAttachment() || rootObj->isAnimatedObject())
                    {
                        continue;
                    }
                    LLDrawable* rootDrawable = rootObj->mDrawable.get();
                    if (!rootDrawable || rootDrawable->isDead())
                    {
                        continue;
                    }
                    // Child prims that do not move on their own are drawn with the root's world
                    // matrix (LLDrawable::getRenderMatrix), so holding the root holds them too.
                    // Rigged prims ignore it: they are skinned at the avatar's cadence.
                    bool drawnWithRootMatrix = rootObj->getPCode() == LL_PCODE_VOLUME && !rootObj->isRiggedMesh();
                    for (const LLPointer<LLViewerObject>& child : rootObj->getChildren())
                    {
                        LLViewerObject* childObj = child.get();
                        if (!childObj || childObj->isDead() || childObj->getPCode() != LL_PCODE_VOLUME ||
                            childObj->isRiggedMesh())
                        {
                            continue;
                        }
                        LLDrawable* childDrawable = childObj->mDrawable.get();
                        if (!childDrawable || childDrawable->isDead())
                        {
                            continue;
                        }
                        if (childDrawable->isState(LLDrawable::ANIMATED_CHILD))
                        {
                            const U32 childLocalId = childObj->getLocalID();
                            if (poseCacheEntry)
                            {
                                poseCacheEntry->targets.push_back(CachedUnriggedPoseTarget{childDrawable, childLocalId});
                            }
                            notePose(childDrawable, childLocalId);
                        }
                        else
                        {
                            drawnWithRootMatrix = true;
                        }
                    }
                    if (drawnWithRootMatrix)
                    {
                        const U32 rootLocalId = rootObj->getLocalID();
                        if (poseCacheEntry)
                        {
                            poseCacheEntry->targets.push_back(CachedUnriggedPoseTarget{rootDrawable, rootLocalId});
                        }
                        notePose(rootDrawable, rootLocalId);
                    }
                }
            }
        }
        for (auto it = sAttachmentPoseSnapshots.begin(); it != sAttachmentPoseSnapshots.end();)
        {
            it = (it->second.seenFrame == frameNum) ? std::next(it) : sAttachmentPoseSnapshots.erase(it);
        }
    }
} // namespace firedodo_d3d12_scene
