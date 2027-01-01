// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_gbuffer_recorder_internal.h
 * @brief SceneGBufferTlsState, SceneGBufferRecorder, and phase entry points for firedodo_d3d12_cutover_scene (M4e).
 */

#pragma once

#include <bit>
#include "llviewermedia.h"
#include "firedodo_native_media_paint.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_arena_indirection_internal.h"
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
#include "firedodo_d3d12_scene_crowd_prepass_internal.h"

extern bool gSnapshot;
extern bool gHeadlessClient;
extern void firedodoQueryVertexBufferSerialAndEpoch(
    const LLVertexBuffer* vb,
    uint64_t& outSerial,
    uint32_t& outEpoch) noexcept;
extern uint64_t firedodoGetGlobalVboEpoch() noexcept;
extern void firedodoMarkVboTrackedForRetainedCache(const LLVertexBuffer* vb) noexcept;
extern void firedodoDrainPendingWorldTexStagingForScene() noexcept;
extern void firedodoNoteVboGpuArenaResident(const LLVertexBuffer* vb, uint64_t frameIndex) noexcept;
extern void firedodoMarkVboEligibleForColdCpuEviction(const LLVertexBuffer* vb, uint64_t frameIndex) noexcept;
extern void firedodoPinVboPreventColdCpuEviction(const LLVertexBuffer* vb) noexcept;
extern void firedodoPinVboPreventColdCpuEvictionWithReason(const LLVertexBuffer* vb, uint32_t reasonMask) noexcept;
extern bool firedodoIsVboColdCpuEvicted(const LLVertexBuffer* vb) noexcept;
using FiredodoColdVboCanEvictFn = bool (*)(
    const LLVertexBuffer* vb,
    uint64_t vboSerial,
    uint32_t vboEpoch,
    uint64_t frameIndex,
    uint64_t minColdFrames) noexcept;
using FiredodoColdVboStateNotifyFn = void (*)(const LLVertexBuffer* vb, bool isColdEvicted) noexcept;
using FiredodoColdVboDestroyedFn = void (*)(const LLVertexBuffer* vb) noexcept;
using FiredodoColdVboZeroFillNotifyFn = void (*)() noexcept;
extern void firedodoRegisterColdCpuVboEvictionHooks(
    FiredodoColdVboCanEvictFn canEvictFn,
    FiredodoColdVboStateNotifyFn stateNotifyFn,
    FiredodoColdVboDestroyedFn destroyedFn,
    FiredodoColdVboZeroFillNotifyFn zeroFillNotifyFn) noexcept;

static_assert(LLVertexBuffer::COLD_PIN_GENERIC == firedodo_static_vbo_eviction::kPinGeneric);
static_assert(LLVertexBuffer::COLD_PIN_UI_PASS == firedodo_static_vbo_eviction::kPinUiPass);
static_assert(LLVertexBuffer::COLD_PIN_RIGGED == firedodo_static_vbo_eviction::kPinRigged);
static_assert(LLVertexBuffer::COLD_PIN_DYNAMIC == firedodo_static_vbo_eviction::kPinDynamic);
static_assert(LLVertexBuffer::COLD_PIN_BRIDGE == firedodo_static_vbo_eviction::kPinBridge);
static_assert(LLVertexBuffer::COLD_PIN_SELECTED == firedodo_static_vbo_eviction::kPinSelected);
static_assert(LLVertexBuffer::COLD_PIN_WATER_EXCLUSION == firedodo_static_vbo_eviction::kPinWaterExclusion);
static_assert(LLVertexBuffer::COLD_PIN_TEXMAT == firedodo_static_vbo_eviction::kPinTexMat);
static_assert(LLVertexBuffer::COLD_PIN_HIDDEN_VERTS == firedodo_static_vbo_eviction::kPinHiddenVerts);
static_assert(LLVertexBuffer::COLD_PIN_DEVICE_LOSS == firedodo_static_vbo_eviction::kPinDeviceLoss);
static_assert(LLVertexBuffer::COLD_PIN_MISS_REBUILD == firedodo_static_vbo_eviction::kPinMissRebuild);
extern void firedodoNoteSelfAvatarWorldTextureKey(U64 texKey) noexcept;
extern bool firedodoIsNativeRtxBudgetSuppressed() noexcept;
extern bool firedodoQueryCurrentFramePtReplaceIndirectActive() noexcept;
extern bool firedodoIsFailedFetchedGltfMaterial(const LLGLTFMaterial* mat) noexcept;
extern bool firedodoGltfMaterialHttpForbidden(const LLGLTFMaterial* mat) noexcept;

extern bool firedodoCopyNativeUiStagedTextureRGBA8(
    U32 texName,
    U32& outW,
    U32& outH,
    std::vector<std::uint8_t>& outRgba) noexcept;
extern bool gCubeSnapshot;
extern bool gSnapshotNoPost;

extern void firedodoPublishDirectNativeGpuSkinAndVelocityPacket(
    std::uint64_t riggedArenaGeneration,
    std::uint32_t riggedArenaTotalBindVerts,
    std::uint32_t riggedArenaTotalIndices,
    const void* deltaBindVerts64,
    std::uint32_t deltaBindVertCount,
    const std::uint32_t* deltaRiggedIndices,
    std::uint32_t deltaRiggedIndexCount,
    const std::uint32_t* skinJobs8xU32,
    std::uint32_t skinJobCount,
    std::uint32_t totalSkinnedOutputVerts,
    const float* currBonePaletteFloat4,
    std::uint32_t currBonePaletteFloat4Count,
    const float* prevBonePaletteFloat4,
    std::uint32_t prevBonePaletteFloat4Count,
    const float* prevDrawWorldMatricesCamRel16f,
    std::uint32_t prevDrawWorldMatrixCount) noexcept;
extern void firedodoPublishDirectNativeGpuSkinAndVelocityPacketSwapDeltas(
    std::uint64_t riggedArenaGeneration,
    std::uint32_t riggedArenaTotalBindVerts,
    std::uint32_t riggedArenaTotalIndices,
    std::vector<::FiredodoSwapRiggedBindVertex64>& inOutDeltaBindVerts,
    std::vector<std::uint32_t>& inOutDeltaRiggedIndices,
    const std::uint32_t* skinJobs8xU32,
    std::uint32_t skinJobCount,
    std::uint32_t totalSkinnedOutputVerts,
    std::vector<float>& inOutCurrBonePaletteFloat4,
    std::vector<float>& inOutPrevBonePaletteFloat4,
    std::vector<float>& inOutPrevDrawWorldMatricesCamRel16f,
    std::uint32_t prevDrawWorldMatrixCount,
    const FiredodoRiggedBindCopySpan* vertSpans = nullptr,
    std::uint32_t vertSpanCount = 0u,
    const FiredodoRiggedBindCopySpan* idxSpans = nullptr,
    std::uint32_t idxSpanCount = 0u) noexcept;

using FiredodoVboSerialInvalidatedFn = void (*)(std::uint64_t vboSerial, std::uint32_t newEpochOrZeroIfDestroyed) noexcept;
extern void firedodoRegisterVboSerialInvalidatedHook(FiredodoVboSerialInvalidatedFn fn) noexcept;

extern bool firedodoGetPipelineVisibleGroups(
    LLCullResult::sg_iterator& outVisBegin,
    LLCullResult::sg_iterator& outVisEnd,
    LLCullResult::sg_iterator& outDrawableBegin,
    LLCullResult::sg_iterator& outDrawableEnd) noexcept;

extern bool firedodoGetNativeWorldOpaqueInputs(
    U32 viewerFrame, LLCullResult::drawinfo_iterator& begin, LLCullResult::drawinfo_iterator& end) noexcept;
extern bool firedodoGetNativeWorldInvisibleInputs(
    U32 viewerFrame, LLCullResult::drawinfo_iterator& begin, LLCullResult::drawinfo_iterator& end) noexcept;
extern const LLCullResult::WorldGlowInputs* firedodoGetNativeWorldGlowInputs(U32 viewerFrame) noexcept;
extern LLCullResult::WorldGlowInputRoute* firedodoGetWorldGlowInputProfile(U32 viewerFrame) noexcept;
extern void firedodoRecordWorldAlphaInputConsumption(LLCullResult& result, U32 viewerFrame,
    LLCullResult::WorldAlphaGroups groups, std::size_t liveGroups,
    LLCullResult::WorldAlphaKind kind = LLCullResult::WorldAlphaKind::Unrigged);
extern bool firedodoGetWorldOpaqueInputRoute(U32 viewerFrame, LLCullResult::WorldOpaqueInputRoute& route) noexcept;

extern bool firedodoShouldCullDistantSubPixelDrawInfo(
    const LLDrawInfo* info, const F32 camOrigin[3], F32 pixelAngleSq) noexcept;

extern void firedodoFlushRenderThread() noexcept;
extern bool firedodoIsRenderThreadEnabled() noexcept;
extern void firedodoPublishDirectNativeStaticArenaCopySpans(
    std::uint64_t arenaGeneration,
    bool resetGeneration,
    std::size_t baseDeltaVertOffset,
    const void* vertSpans,
    std::size_t vertSpanCount,
    std::size_t baseDeltaIdxOffset,
    const void* idxSpans,
    std::size_t idxSpanCount) noexcept;


namespace firedodo_rigged_async_pack
{
    struct PackedRiggedSliceResult;
} // namespace firedodo_rigged_async_pack

namespace firedodo_dxr_arena_lifetime
{
    extern thread_local Observer* sArenaLifetimeObserver;
} // namespace firedodo_dxr_arena_lifetime

namespace firedodo_d3d12_scene
{
    inline constexpr std::size_t kMaxDirectNativeStaticVertices = 33554432u;
    inline constexpr std::size_t kMaxDirectNativeStaticIndices = 134217728u;
    inline constexpr std::size_t kMaxDirectNativeStaticDraws = 32768u;
    inline constexpr std::size_t kMaxPickableRecordsPerFrame = 8192u;

    S32 renderShadowDetailSceneSetting() noexcept;

    extern thread_local std::vector<firedodo_d3d12_cutover::FiredodoGpuRegionWaterEntry> sFrameRegionWaterEntries;
    extern thread_local float sFrameHomeWaterZ;
    extern thread_local bool sFrameCameraInsideWaterExclusion;
    extern thread_local std::vector<std::size_t> sPlanarMirrorCandidateIndices;
    extern thread_local std::vector<FrameTrackedVelocityDraw> sFrameTrackedVelocityDraws;
    extern thread_local std::vector<const F32*> sStaticRegionRenderMatPtrs;
    extern thread_local std::unordered_set<const F32*> sFrameMovingMatPtrs;
    extern thread_local U32 sLastWinningMirrorLocalId;
    extern thread_local U32 sFrameVisibleAlphaMaskMarkedCount;
    extern thread_local U32 sFrameNeighborAlphaBoostedCount;
    extern thread_local U32 sFrameClassicLindenTreesCount;
    extern thread_local U32 sFrameGpuTexMatrixDrawsCount;
    extern thread_local U32 sFrameParticleDynDrawsCount;
    extern thread_local U64 sFrameParticleDynBytesCount;
    extern thread_local U32 sFramePreWaterAlphaCount;
    extern thread_local U32 sFramePostWaterAlphaCount;
    extern thread_local U32 sFramePreWaterBodyDepthCount;
    extern thread_local U32 sFrameStraddlingWaterAlphaCount;
    extern thread_local U32 sFrameWaterRegionDiscontinuitiesCount;
    extern thread_local FiredodoLocalProbeSeedProof* sLocalProbeSeedProof;
    extern thread_local FiredodoAvatarRezThresholdProbe* sAvatarRezThresholdProbe;
    extern thread_local FiredodoFailedGltfGroupsProbe* sFailedGltfGroupsProbe;
    extern thread_local FiredodoStep2bVisibilityProbe* sStep2bVisibilityProbe;
    extern thread_local FiredodoWorldDrawInputProof* sWorldDrawInputProof;
    extern thread_local FiredodoWorldGroupPassProbe* sWorldGroupPassProbe;
    extern thread_local FiredodoWorldHiddenHighlightProof* sWorldHiddenHighlightProof;
    extern thread_local FiredodoRiggedAlphaHighlightProof* sRiggedAlphaHighlightProof;
    extern thread_local FiredodoWorldBeaconFaceProbe* sWorldBeaconFaceProbe;
    extern thread_local FiredodoFinalWorldGroupsRoute sFinalWorldGroupsRoute;
    extern thread_local bool sFinalWorldGroupsRouteComplete;
    extern thread_local const LLSpatialGroup* sFinalWorldGroupWitness;
    extern std::atomic<std::uint64_t> sStaticWorldVolumeOctreeEpoch;
    extern std::atomic<std::uint64_t> sStaticWorldRetainedInvalidationsTotal;
    extern std::atomic<std::uint32_t> sP23Step2bRiggedFastReplayHitsLastFrame;

    struct FiredodoRetainedSpatialSceneDiagWire
    {
        std::uint32_t structBytes = 0u;
        std::uint32_t retainedGroupCacheEntries = 0u;
        std::uint32_t retainedGroupHitsLastFrame = 0u;
        std::uint32_t retainedDrawsEmittedLastFrame = 0u;
        std::uint32_t retainedStampedDrawablesLastFrame = 0u;
        std::uint64_t retainedInvalidationsTotal = 0u;
        std::uint32_t step2bCandidatesCount = 0u;
        std::uint32_t step2bCachedMetaHitsLastFrame = 0u;
        std::uint32_t step2bFastReplayHitsLastFrame = 0u;
        std::uint64_t staticArenaSpanReusesTotal = 0u;
        std::uint32_t riggedWeightedPoseHitsLastFrame = 0u;
    };

    struct FiredodoRetainedSceneDiagCounters
    {
        std::atomic<std::uint32_t> retainedGroupCacheEntries{0u};
        std::atomic<std::uint32_t> retainedGroupHitsLastFrame{0u};
        std::atomic<std::uint32_t> retainedDrawsEmittedLastFrame{0u};
        std::atomic<std::uint32_t> retainedStampedDrawablesLastFrame{0u};
        std::atomic<std::uint64_t> retainedInvalidationsTotal{0u};
        std::atomic<std::uint32_t> step2bCandidatesCount{0u};
        std::atomic<std::uint32_t> step2bCachedMetaHitsLastFrame{0u};
        std::atomic<std::uint32_t> step2bFastReplayHitsLastFrame{0u};
        std::atomic<std::uint64_t> staticArenaSpanReusesTotal{0u};
        std::atomic<std::uint32_t> riggedWeightedPoseHitsLastFrame{0u};
    };

    struct Step2bCachedReplayVbMark
    {
        const LLVertexBuffer* vb = nullptr;
        U32 vStart = 0u;
        U32 vEnd = 0u;
        std::uint64_t sliceKey = 0u;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
    };

    struct Step2bCachedReplaySlice
    {
        std::uint64_t sliceKey = 0u;
        S32 arenaBaseVert = -1;
        U32 arenaFirstIdx = 0u;
    };

    struct Step2bCachedReplayTexRef
    {
        LLViewerTexture* tex = nullptr;
        U32 goalDim = 0u;
        U32 slot = 0u;
        U64 key = 0u;
        bool isNormalRole = false;
    };

    struct Step2bCachedReplayDraw
    {
        firedodo_d3d12_cutover::D3D12NativeMeshDrawItem drawTemplate{};
        float worldTranslation[3]{0.0f, 0.0f, 0.0f};
        std::uint64_t velKey = 0u;
        std::uint64_t multiLodSliceKey = 0u;
        std::uint64_t sliceCacheKey = 0u;
        std::uint64_t volObjKey64 = 0u;
        U32 vCount = 0u;
        bool firstSubOfSlice = true;
    };

    struct Step2bFastReplayCacheEntry
    {
        LLUUID objectId;
        const LLDrawable* drawable = nullptr;
        const LLSpatialGroup* sg = nullptr;
        U32 drawableState = 0u;
        S32 numFaces = 0;
        F32 volumeDetail = -1.0f;
        S32 volumeLod = -1;
        std::uint64_t arenaGeneration = 0u;
        U64 worldTexCommitEpoch = 0u;
        std::uint64_t gltfMatContentStamp = 0u;
        const LLMatrix4* modelMatPtr = nullptr;
        std::array<float, 12> modelMat12{};
        U32 lastUsedFrame = 0u;
        std::vector<Step2bCachedReplayVbMark> vbMarks;
        std::vector<Step2bCachedReplaySlice> slices;
        std::vector<Step2bCachedReplayTexRef> texRefs;
        std::vector<Step2bCachedReplayDraw> draws;
    };

    struct EmittedRiggedOutlineSlice
    {
        const LLVertexBuffer* vb = nullptr;
        U32 vStart = 0u;
        U32 iOffset = 0u;
        U32 localObjId = 0u;
        S32 skinnedBaseVert = 0;
        U32 firstIdx = 0u;
        U32 indexCount = 0u;
    };

    struct PerAvatarCpuRiggedBudgetTable
    {
        struct Entry
        {
            const LLVOAvatar* av = nullptr;
            U32 verts = 0u;
            U32 gen = 0u;
        };
        std::array<Entry, 512u> slots{};
        U32 curGen = 1u;

        void resetFrame() noexcept
        {
            ++curGen;
            if (curGen == 0u)
            {
                slots.fill(Entry{});
                curGen = 1u;
            }
        }

        U32 get(const LLVOAvatar* av) const noexcept
        {
            if (!av) return 0u;
            const std::uintptr_t p = reinterpret_cast<std::uintptr_t>(av);
            std::size_t idx = static_cast<std::size_t>((p >> 4u) ^ (p >> 13u)) & 511u;
            for (std::size_t probe = 0u; probe < 16u; ++probe)
            {
                const Entry& e = slots[idx];
                if (e.gen != curGen || e.av == nullptr) return 0u;
                if (e.av == av) return e.verts;
                idx = (idx + 1u) & 511u;
            }
            return 0u;
        }

        void add(const LLVOAvatar* av, U32 count) noexcept
        {
            if (!av || count == 0u) return;
            const std::uintptr_t p = reinterpret_cast<std::uintptr_t>(av);
            std::size_t idx = static_cast<std::size_t>((p >> 4u) ^ (p >> 13u)) & 511u;
            for (std::size_t probe = 0u; probe < 16u; ++probe)
            {
                Entry& e = slots[idx];
                if (e.gen != curGen || e.av == nullptr)
                {
                    e.av = av;
                    e.verts = count;
                    e.gen = curGen;
                    return;
                }
                if (e.av == av)
                {
                    e.verts += count;
                    return;
                }
                idx = (idx + 1u) & 511u;
            }
        }
    };

    struct CachedLodSpanRecord
    {
        std::uint64_t arenaGen = 0u;
        std::uint32_t firstIndex = 0u;
        std::uint32_t indexCount = 0u;
        std::int32_t  baseVertex = 0;
        std::uint32_t vertexCount = 0u;
        bool hasLocalBounds = false;
        std::array<float, 3> localMin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localMax{0.0f, 0.0f, 0.0f};
    };
    struct CachedVolumeFaceMultiLodRecord
    {
        std::uint64_t arenaGen = 0u;
        std::uint64_t sculptOrParamsSig = 0u;
        std::uint64_t transformScaleSig = 0u;
        std::int32_t  borrowedSliceLod = -1;
        std::uint64_t borrowedSliceKey = 0u;
        U64           borrowedDxrRangeRev = 0u;
        std::int32_t  borrowedBaseVertex = 0;
        std::uint32_t borrowedFirstIndex = 0u;
        std::uint32_t borrowedIndexCount = 0u;
        firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry lodEntry{};
        std::array<std::uint32_t, 4> lodVertexCount{0u, 0u, 0u, 0u};
        U32 lastRetryFrame = 0u;
        bool lod3PermanentlyUnavailable = false;
        bool hasLod3LocalBounds = false;
        std::array<float, 3> lod3LocalMin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> lod3LocalMax{0.0f, 0.0f, 0.0f};
    };
    struct CachedSliceMultiLodRecord
    {
        std::uint64_t arenaGen = 0u;
        std::int32_t  baseSliceBaseVertex = 0;
        std::uint32_t baseSliceFirstIndex = 0u;
        std::uint32_t baseSliceIndexCount = 0u;
        firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry lodEntry{};
        std::array<std::uint32_t, 4> lodVertexCount{0u, 0u, 0u, 0u};
    };

    struct BakeVbRange
    {
        const LLVertexBuffer* vb = nullptr;
        U32 vStart = 0u;
        U32 vEnd = 0u;
    };

    struct ImpostorBakeRedirectState
    {
        bool active = false;
        bool suppressMainScene = false;
        bool hasDynOverride = false;
        bool hasUnreadyTextures = false;
        bool hasIncompleteBake = false;
        bool abortedByUploadCap = false;
        bool abortedByAsyncPending = false;
        S32 overrideBaseVert = 0;
        U32 overrideFirstIdx = 0u;
        bool anyBounds = false;
        std::array<float, 3> refCenterW{0.0f, 0.0f, 0.0f};
        std::array<float, 3> minW{1e30f, 1e30f, 1e30f};
        std::array<float, 3> maxW{-1e30f, -1e30f, -1e30f};
        float maxRadialXY = 0.0f;
    };

    struct CachedBonePaletteHistoryEntry
    {
        U32 lastFrameNum = 0u;
        U32 jointCount = 0u;
        std::uint64_t lastPoseHash = 0u;
        std::uint64_t lastExactPoseHash = 0u;
        std::uint64_t lastArenaGeneration = 0u;
        U32 lastBboxJointCount = 0u;
        std::uint64_t lastBboxPoseHash = 0u;
        std::uint64_t lastBboxExactPoseHash = 0u;
        std::array<float, 3> lastAnchorWorldPos{0.0f, 0.0f, 0.0f};
        std::array<float, 3> lastPelvisWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> lastRootWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> lastJointWorldMin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> lastJointWorldMax{0.0f, 0.0f, 0.0f};
        bool hasLastPelvisWorld = false;
        bool hasLastRootWorld = false;
        bool hasLastJointWorldBBox = false;
        std::vector<float> rowsFloat4;
    };
    struct CachedPrevDrawMatrixEntry
    {
        std::uint64_t key = 0u;
        std::array<float, 16> prevWorldMatCamRel{};
        U32 lastFrameNum = 0u;
        U32 generation = 0u;
    };
    struct FlatPrevDrawMatrixTable
    {
        enum : std::size_t
        {
            kCapPow2 = 32768u,
            kMaxProbe = 16u
        };
        std::vector<CachedPrevDrawMatrixEntry> slots = std::vector<CachedPrevDrawMatrixEntry>(kCapPow2);
        U32 curGeneration = 1u;

        void clear() noexcept
        {
            ++curGeneration;
            if (curGeneration == 0u)
            {
                std::memset(slots.data(), 0, slots.size() * sizeof(CachedPrevDrawMatrixEntry));
                curGeneration = 1u;
            }
        }

        static std::size_t hashKey(std::uint64_t k) noexcept
        {
            k ^= k >> 33u;
            k *= 0xff51afd7ed558ccdULL;
            k ^= k >> 33u;
            return static_cast<std::size_t>(k);
        }

        const CachedPrevDrawMatrixEntry* find(std::uint64_t k) const noexcept
        {
            if (k == 0u) return nullptr;
            const std::size_t mask = kCapPow2 - 1u;
            std::size_t idx = hashKey(k) & mask;
            for (std::size_t probe = 0u; probe < kMaxProbe; ++probe)
            {
                const auto& s = slots[idx];
                if (s.generation != curGeneration || s.key == 0u)
                {
                    return nullptr;
                }
                if (s.key == k)
                {
                    return &s;
                }
                idx = (idx + 1u) & mask;
            }
            return nullptr;
        }

        CachedPrevDrawMatrixEntry& findOrAllocate(std::uint64_t k) noexcept
        {
            const std::size_t mask = kCapPow2 - 1u;
            std::size_t idx = hashKey(k) & mask;
            std::size_t oldestIdx = idx;
            U32 oldestFrame = UINT32_MAX;
            for (std::size_t probe = 0u; probe < kMaxProbe; ++probe)
            {
                auto& s = slots[idx];
                if (s.generation != curGeneration || s.key == 0u)
                {
                    s.key = k;
                    s.lastFrameNum = 0u;
                    s.generation = curGeneration;
                    return s;
                }
                if (s.key == k)
                {
                    return s;
                }
                if (s.lastFrameNum < oldestFrame)
                {
                    oldestFrame = s.lastFrameNum;
                    oldestIdx = idx;
                }
                idx = (idx + 1u) & mask;
            }
            auto& victim = slots[oldestIdx];
            victim.key = k;
            victim.lastFrameNum = 0u;
            victim.generation = curGeneration;
            return victim;
        }
    };
    struct StaticVboSlice : D3D12CachedStaticVboSlice
    {
        uint64_t vboSerial = 0u;
        uint32_t vboEpoch = 0u;
        uint32_t vboMutationCount = 0u;
        U32 lastMutatedFrame = 0u;
        U32 lastUvChangeFrame = 0u;
        U64 dxrRangeRevision = 0u;
        U32 queuedDynPackFrame = 0u;
        U64 accountedHeapBytes = 0u;
        U32 basePipelineKind = 0u;
        float baseAlphaCutoff = 0.0f;
        float autoMaskCutoff = 0.20f;
        bool usesModelOrigin = false;
        bool canPromoteBlinnAlpha = false;
        bool canAutoPromoteMask = false;
        bool canDemoteOpaqueBc1Alpha = false;
        bool doubleSidedMaterialOrTree = false;
        bool hasUniformVertColor = false;
        std::array<U8, 4> uniformVertColor{255u, 255u, 255u, 255u};
        U32 ownerAvatarLocalId = 0u;
        std::uint64_t volumeObjKey64 = 0u;
    };
    struct CachedObjectSliceRecord
    {
        LLUUID objectId;
        std::vector<std::uint64_t> sliceKeys;
        std::uint64_t vboStampHash = 0u;
    };
    struct CachedDrawableStampEntry
    {
        const LLDrawable* drawable = nullptr;
        std::uint64_t objKey64 = 0u;
        U32 generation = 0u;
        std::uint64_t quickFaceStamp = 0u;
        U32 drawableState = 0u;
        S32 numFaces = 0;
        std::uint64_t verifiedMultiLodArenaGen = 0u;
        // R145: Single-VBO span micro-cache so stampVisibleDrawableVolume avoids per-face
        // LLFace pointer chases when faceBindingStamp and VBO serial/epoch are unchanged.
        U64 faceBindingStamp = 0u;
        const LLVertexBuffer* singleVb = nullptr;
        U64 singleVbSerial = 0u;
        U32 singleVbEpoch = 0u;
        U32 singleVbMinStart = 0u;
        U32 singleVbMaxEnd = 0u;
        U8 singleVbValid = 0u;
    };
    struct StaticArenaDeltaFreeSpan
    {
        U32 offset = 0u;
        U32 count = 0u;
    };
    struct StaticSliceLineage
    {
        uint32_t lastEpoch = 0u;
        uint32_t mutationCount = 0u;
        U32 lastMutatedFrame = 0u;
        U32 uvChangeCount = 0u;
        U32 lastUvChangeFrame = 0u;
        std::uint64_t lastUvHash = 0u;
        std::uint64_t lastSliceKey = 0u;
    };

    struct CachedRiggedLiveFaceStamp
    {
        const LLFace* rawFacePtr = nullptr;
        const LLVertexBuffer* vb = nullptr;
        std::uint64_t expectedVbSerial = 0u;
        std::uint32_t expectedVbEpoch = 0u;
        U32 geomStart = 0u;
        U32 geomCount = 0u;
        U32 indicesStart = 0u;
        U32 indicesCount = 0u;
        U32 poolType = 0u;
        const LLMeshSkinInfo* skinInfo = nullptr;
        std::uint64_t skinHash = 0u;
        const LLVOAvatar* faceAvatar = nullptr;
        const LLViewerTexture* rawTex0 = nullptr;
        const LLViewerTexture* rawBaseColTex = nullptr;
        const LLViewerTexture* rawNormTex = nullptr;
        const LLViewerTexture* rawSpecTex = nullptr;
        const LLTextureEntry* rawTePtr = nullptr;
        const LLViewerTexture* rawTeImage = nullptr;
        U64 rawTex0WorldKey = 0u;
        const LLMaterial* rawLegacyMat = nullptr;
        U8 legacyDiffAlphaMode = 0u;
        U8 legacyAlphaMaskCutoff = 0u;
        bool hasLegacyMat = false;
        const LLGLTFMaterial* rawGltfRenderMat = nullptr;
        const LLGLTFMaterial* rawGltfBaseMat = nullptr;
        LLUUID teTexId;
        LLColor4 teColor = LLColor4::white;
        float teGlow = 0.0f;
        LLColor4 gmBaseColor = LLColor4::white;
        float gmAlphaCutoff = 0.5f;
        S32 gmAlphaMode = 0;
        std::array<std::uint64_t, 4> gmTexIdLo{};
        U8 teIdx = 0u;
        U8 teFullbright = 0u;
        U8 teShiny = 0u;
        U8 teBump = 0u;
        bool hasGeom = false;
        bool hasPbrMaterial = false;
        bool sameGmStampAsPrev = false;
    };
    inline constexpr std::size_t kMaxCachedRiggedSubDrawsPerFace = 8u;

    struct CachedRiggedSubDrawTemplate
    {
        D3D12CachedRiggedSlice* cachedSlicePtr = nullptr;
        U64 cachedSliceEraseEpoch = 0u;
        std::uint64_t riggedSliceKey = 0u;
        U64 expectedPrimKey = 0u;
        U64 expectedNormKey = 0u;
        U64 expectedOrmKey = 0u;
        U64 expectedEmKey = 0u;
        U32 observedPrimExtent = 0u;
        U32 observedNormExtent = 0u;
        U32 observedOrmExtent = 0u;
        U32 observedEmExtent = 0u;
        U32 firstIndexInSlice = 0u;
        U32 capturedSliceEmittedIndexCount = 0u;
        bool allTexAtFullRes = false;
        bool hasRoleUvPair = false;
        PbrRoleUvPair roleUvPair{};
        D3D12NativeMeshDrawItem fastTemplateDraw{};
    };

    struct CachedRiggedObjFaceDesc
    {
        S32 faceIndex = 0;
        U8 teIdx = 0u;
        U32 vStart = 0u;
        U32 vEnd = 0u;
        U32 iCount = 0u;
        U32 iOffset = 0u;
        U32 fallbackMode = 0u;
        bool isRiggedFace = true;
        bool hasFastGpuTemplate = false;
        bool skipEmptyDraw = false;
        CachedRiggedSubDrawTemplate primarySubTemplate{};
        std::vector<CachedRiggedSubDrawTemplate> extraSubTemplates;

        std::size_t subTemplateCount() const noexcept
        {
            return (hasFastGpuTemplate && !skipEmptyDraw) ? (1u + extraSubTemplates.size()) : 0u;
        }

        CachedRiggedSubDrawTemplate& subTemplateAt(std::size_t idx) noexcept
        {
            return (idx == 0u) ? primarySubTemplate : extraSubTemplates[idx - 1u];
        }

        const CachedRiggedSubDrawTemplate& subTemplateAt(std::size_t idx) const noexcept
        {
            return (idx == 0u) ? primarySubTemplate : extraSubTemplates[idx - 1u];
        }
    };
    struct CachedRiggedObjReplayRecord
    {
        LLUUID objectId;
        const LLViewerObject* rawObjPtr = nullptr;
        const LLDrawable* rawDrawablePtr = nullptr;
        const LLVOAvatar* rawAvatarPtr = nullptr;
        U32 lastUsedFrame = 0u;
        U32 lastTexCheckCommitSerial = 0u;
        S32 cachedNumFaces = 0;
        U8 cachedNumTes = 0u;
        bool hasDuplicateVbRanges = false;
        bool allFacesFastTemplateReady = true;
        std::uint64_t verifiedGltfEpoch = 0u;
        std::vector<CachedRiggedLiveFaceStamp> liveFaceStamps;
        std::vector<CachedRiggedObjFaceDesc> faces;
        U32 verifiedTexSlotsCommitSerial = 0u;
        U64 verifiedTexSlotsEvictEpoch = 0u;
        bool verifiedTexSlotsValid = false;
    };

    struct RetainedGroupRejectCooldown
    {
        std::uint64_t arenaGen = 0u;
        std::uint32_t drawMapBuckets = 0u;
        std::uint32_t octreeElements = 0u;
        std::uint32_t retryAfterFrame = 0u;
        std::uint32_t rejectStreak = 0u;
    };

    enum class DynPackJobKind : std::uint8_t
    {
        DirectPtrCopy = 0u,
        StagingOffsetCopy = 1u,
        ClassicAvatarJoint = 2u
    };
    struct PendingDynamicPackJob
    {
        DynPackJobKind kind = DynPackJobKind::DirectPtrCopy;
        const D3D12NativeSceneVertex* srcVerts = nullptr;
        const U32* srcIndices = nullptr;
        std::size_t stagingVertOffset = 0u;
        std::size_t stagingIdxOffset = 0u;
        U32 vertCount = 0u;
        U32 idxCount = 0u;
        U32 dstBaseVert = 0u;
        U32 dstFirstIdx = 0u;
        D3D12CachedRiggedSlice* avatarSlice = nullptr;
        const LLVector4a* avatarCoords = nullptr;
        const LLVector4a* avatarNorms = nullptr;
        const F32* avatarWeights = nullptr;
        const LLPolyMesh* avatarRefMesh = nullptr;
        LLMatrix4 avatarPartWorldMat{};
        std::array<float, 3> avatarPelvisWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> avatarRootWorld{0.0f, 0.0f, 0.0f};
        U32 avatarNumJoints = 0u;
        U32 avatarDrawIdx = 0u;
        bool avatarNeedReskin = false;
        bool hasAvatarPelvisWorld = false;
        bool hasAvatarRootWorld = false;
    };

    struct FrameVboStampPair
    {
        uint64_t serial = 0u;
        uint32_t epoch = 0u;
    };

    struct RenderedVbIntervalNode
    {
        U32 vStart = 0u;
        U32 vEnd = 0u;
        std::uint64_t sliceKey = 0u;
        S32 nextIdx = -1;
    };

    struct RenderedPbrWorldBox
    {
        std::array<float, 3> minW{0.0f, 0.0f, 0.0f};
        std::array<float, 3> maxW{0.0f, 0.0f, 0.0f};
    };

    struct DirectMatHashSlot
    {
        const void* ptr = nullptr;
        U32 frame = 0u;
        U32 trialBits = 0u;
        std::uint64_t hash = 0u;
    };

    struct Step2aProbeSample
    {
        U32 viewerFrame = 0;
        double candidateCollectionMs = 0.0;
        double manualDiscoveryMs = 0.0;
        double helperSpatialMs = 0.0;
        double helperLinearMs = 0.0;
        U32 manualObjectCount = 0;
        U32 manualSmallFull = 0;
        U32 manualLargeFull = 0;
        U32 manualRolling = 0;
        U32 manualIndexVisits = 0;
        U32 manualUuidLookups = 0;
        U32 manualAccepted = 0;
        U32 singlePrimBypasses = 0;
        U32 helperPlaneQueries = 0;
        U32 helperSpatialRoots = 0;
        U32 helperSpatialGroups = 0;
        U32 helperSpatialEntries = 0;
        U32 helperSpatialObjects = 0;
        U32 helperLinearQueries = 0;
        U32 helperLinearObjects = 0;
        U32 helperSpatialMatches = 0;
        U32 helperLinearImprovements = 0;
        U32 helperMatchedPlanes = 0;
        U32 mirrorActive = 0;
        U32 winnerLocalId = 0;
        U32 manualRegistryWindows = 0;
        U32 manualRegistryVisits = 0;
    };

    struct PlanarMirrorCandAnchor
    {
        float nx = 0.0f;
        float ny = 0.0f;
        float nz = 1.0f;
        float dWorld = 0.0f;
        std::array<float, 3> origin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> axisA{1.0f, 0.0f, 0.0f};
        std::array<float, 3> axisB{0.0f, 1.0f, 0.0f};
        float halfLatA = 0.0f;
        float halfLatB = 0.0f;
        float radius = 0.0f;
        float intensity = 1.0f;
        float score = 1e30f;
        std::array<float, 16> viewProj{};
    };

    struct RetainedGroupTexMatSideEntry
    {
        std::uint64_t arenaGeneration = 0u;
        std::size_t templateCount = 0u;
        std::uint64_t firstDrawKey = 0u;
        std::vector<firedodo_step2a_cache::RetainedDrawTexMatCacheState> templateStates;
        std::vector<std::pair<std::uint32_t, std::int32_t>> drawHints;
    };

    struct CachedAvatarAttachmentKeys
    {
        LLUUID avId;
        const LLViewerRegion* avRegion = nullptr;
        std::uint64_t childrenRevision = 0u;
        U32 lastAttKeysFrame = 0u;
        std::size_t lastAttKeysRootCount = 0u;
        std::vector<std::uint64_t> cachedAttObjKeys64;
    };

    struct ObjectDistEntry
    {
        LLViewerObject* obj = nullptr;
        float distSq = 0.0f;
        LLVector3 worldPos{};
        LLQuaternion worldRot{};
        S32 candidateIdx = -1;
        U32 origOrder = 0u;
    };

    struct PerObjectHarvestBucket
    {
        std::vector<D3D12NativeSceneVertex> verts;
        std::vector<U32> indices;
        std::vector<D3D12NativeMeshDrawItem> draws;
    };

    struct Fas20LegacyAlphaFaceTrace
    {
        LLUUID objectId;
        LLUUID textureId;
        U64 textureKey = 0u;
        U32 localId = 0u;
        S32 face = -1;
        S32 te = -1;
        S32 materialAlphaMode = -1;
        U32 poolType = 0u;
        U32 infoPass = 0u;
        U32 vertices = 0u;
        U32 indices = 0u;
        U32 primaryFormat = 0u;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
        bool materialEmpty = false;
        bool hasVbo = false;
        bool vboCold = false;
        bool groupGeomDirty = false;
        bool groupMeshDirty = false;
        bool currentDrawInfo = false;
        bool cpuKeyEmitted = false;
        bool rangeMarked = false;
        float faceMinZ = 0.0f;
        float faceMaxZ = 0.0f;
        float regionWaterZ = 0.0f;
    };

    extern thread_local U32 sActive3DCrowdCountThisFrame;
    extern thread_local FiredodoFlatStampMap<const LLVOAvatar*, U32, 1024u> sAvatarLastLiveRiggedFrame;
    extern std::atomic<std::uint64_t> sP23ThrottledPaletteUpdatesSkippedTotal;
    const FiredodoFinalWorldGroups* currentFinalWorldGroups(
        U32 viewerFrame, const FiredodoCameraLateralProjection* cameraProjection,
        const FiredodoFinalWorldGroups* groups) noexcept;
    struct RetainedSpatialGroupDrawEntry
    {
        LLDrawInfo* info = nullptr;
        LLVertexBuffer* vb = nullptr;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
        U32 passType = 0u;
        U32 passDrawMode = 0u;
        U32 passPoolType = 0u;
        U32 vStart = 0u;
        U32 vEnd = 0u;
        U32 vCount = 0u;
        U32 iOffset = 0u;
        U32 trimmedICount = 0u;
        std::uint64_t gltfStateHash = 0u;
        const LLViewerTexture* expectedPrimTex = nullptr;
        const LLViewerTexture* expectedNormTex = nullptr;
        const LLViewerTexture* expectedOrmTex = nullptr;
        const LLViewerTexture* expectedEmTex = nullptr;
        const LLGLTFMaterial* expectedGltfMat = nullptr;
        const LLMaterial* expectedLegacyMat = nullptr;
        U32 expectedBump = 0u;
        U32 expectedShiny = 0u;
        std::uint8_t expectedBlendFuncSrc = 0u;
        std::uint8_t expectedBlendFuncDst = 0u;
        F32 expectedAlphaMaskCutoff = 0.0f;
        bool expectedFullbright = false;
        bool expectedHasGlow = false;
        bool expectedGlowOverlap = false;
        bool hasMatStateHash = false;
        bool isPbrPass = false;
        bool exemptSubPixelCull = false;
    };

    struct RetainedSpatialGroupDrawableStamp
    {
        LLDrawable* drawable = nullptr;
        LLViewerObject* vobj = nullptr;
        U32 drawableState = 0u;
        S32 numFaces = 0;
        bool hadTextureAnim = false;
        F32 volumeDetail = -1.0f;
        std::uint64_t objKey64 = 0u;
        float posAgent[3]{0.0f, 0.0f, 0.0f};
        firedodo_d3d12_cutover::D3D12PickableObjectRecord pickTemplate{};
    };

    inline bool isRetainedTexMatAliveOnStamps(
        const std::vector<RetainedSpatialGroupDrawableStamp>& stamps,
        const LLMatrix4* candTexMat) noexcept
    {
        if (!candTexMat)
        {
            return true;
        }
        for (const RetainedSpatialGroupDrawableStamp& ds : stamps)
        {
            if (!ds.drawable || ds.drawable->isDead())
            {
                continue;
            }
            const S32 nf = ds.drawable->getNumFaces();
            for (S32 fi = 0; fi < nf; ++fi)
            {
                const LLFace* f = ds.drawable->getFace(fi);
                if (f && f->mTextureMatrix == candTexMat)
                {
                    return true;
                }
            }
        }
        return false;
    }

    struct RetainedSpatialGroupTemplateDraw
    {
        firedodo_d3d12_cutover::D3D12NativeMeshDrawItem drawTemplate{};
        float worldTranslation[3]{0.0f, 0.0f, 0.0f};
        std::uint64_t drawKey = 0u;
        std::uint64_t velKey = 0u;
        std::uint64_t sliceCacheKey = 0u;
        const LLVertexBuffer* vb = nullptr;
        LLDrawInfo* info = nullptr;
        U32 vStart = 0u;
        U32 vEnd = 0u;
        U32 vCount = 0u;
        U32 passType = 0u;
        U32 screenGoalDim = 0u;
        U32 primTargetExt = 0u;
        U32 normTargetExt = 0u;
        U32 ormTargetExt = 0u;
        U32 emTargetExt = 0u;
        LLViewerTexture* primaryTex = nullptr;
        U64 primaryKey = 0u;
        LLViewerTexture* normalTex = nullptr;
        U64 normalKey = 0u;
        LLViewerTexture* ormTex = nullptr;
        U64 ormKey = 0u;
        LLViewerTexture* emissiveTex = nullptr;
        U64 emissiveKey = 0u;
        float primaryMinVsize = 0.0f;
        float secondaryMinVsize = 0.0f;
        float worldRadius = 0.25f;
        bool isPbrMatDraw = false;
        bool canAutoPromoteMask = false;
        bool canPromoteBlinnAlpha = false;
        bool canDemoteOpaqueBc1Alpha = false;
        bool blendIgnoresSrcAlpha = false;
        float autoMaskCutoff = 0.20f;
        U32 basePipelineKind = 0u;
        float baseAlphaCutoff = 0.0f;
        bool exemptSubPixelCull = false;
        bool firstSubOfSlice = true;
        bool isLastSubOfSlice = true;
        bool isMaskOrFoliage = false;
        bool rankAlphaDraw = false;
        bool isFastFoliageCard = false;
        bool hasPbrRoleUvPair = false;
        PbrRoleUvPair pbrRoleUvPair{};
        bool hasGltfBaseUvXform = false;
        float gltfBaseUvParams[5]{1.0f, 1.0f, 0.0f, 0.0f, 0.0f};
    };

    struct RetainedInvisibleVbMark
    {
        const LLVertexBuffer* vb = nullptr;
        U32 vStart = 0u;
        U32 vEnd = 0u;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
    };

    struct RetainedSpatialGroupUniqueTexRef
    {
        LLViewerTexture* tex = nullptr;
        U64 key = 0u;
        U32 srvSlot = 0u;
        U32 targetExt = 0u;
        U32 screenGoalDim = 0u;
        F32 minVsize = 0.0f;
        bool isNormal = false;
        bool needsAlphaOrMaskBoost = false;
    };

    // A texture that has an alpha channel but no holes, so the kept draws that use it are drawn as solid.
    struct RetainedSpatialGroupSolidTexRef
    {
        U64 key = 0u;
        U32 srvSlot = 0u;
    };

    struct RetainedUniqueVbRef
    {
        const LLVertexBuffer* vb = nullptr;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
    };

    struct RetainedSpatialGroupCacheEntry
    {
        std::uint64_t arenaGeneration = 0u;
        std::uint64_t validatedGlobalVboEpoch = 0u;
        std::uint64_t validatedStaticArenaRetireSerial = 0u;
        std::uint64_t validatedStaticArenaRetiredSig = 0u;
        U64 cachedTexCommitEpoch = 0u;
        U32 lastUsedFrame = 0u;
        const LLViewerRegion* regionPtr = nullptr;
        const LLMatrix4* expectedModelMat = nullptr;
        float worldRadius = 0.25f;
        bool positiveDet = true;
        std::size_t expectedNonAlphaDrawCount = 0u;
        firedodo_step2a_cache::RetainedGroupEpochSnapshot epochSnap{};
        U32 cachedRenderTypeMask = 0u;
        U32 lastGoalUpgradeFrame = 0u;
        U32 highestQueuedGoalDim = 0u;
        bool hasAnyGltfOrLegacyMat = false;
        bool hasAnyExpectedGlowOverlap = false;
        std::vector<RetainedSpatialGroupDrawEntry> draws;
        std::vector<RetainedSpatialGroupTemplateDraw> templateDraws;
        std::vector<RetainedSpatialGroupUniqueTexRef> uniqueTexRefs;
        std::vector<RetainedSpatialGroupSolidTexRef> solidTexRefs;
        std::vector<RetainedSpatialGroupDrawableStamp> drawableStamps;
        std::vector<RetainedInvisibleVbMark> invisibleVbMarks;
        std::vector<std::uint64_t> vboSerials;
        std::vector<RetainedUniqueVbRef> uniqueVbs;

        // Only a draw taken as solid because of its texture has another kind than its own. A sharper version of that
        // texture can show a hole that a smaller one had averaged away, so the group remembers which ones to watch.
        void noteSolidTextures();
        bool solidTextureShowsHole() const noexcept;
    };



    struct PendingInvalidatedVboSerial
    {
        std::uint64_t vboSerial = 0u;
        std::uint32_t newEpochOrZero = 0u;
    };

        struct ClubAvatarLoopProfile
        {
            ClubClock::duration prewarmTime{}, bodyTime{}, attachmentTime{}, bakeTime{};
            std::size_t bodyDraws = 0u;
            std::size_t attachmentRoots = 0u;
            U32 bakeAvatars = 0u;
            U64 bakeBindUploadBytes = 0u;
            // Round 30: parts of attachmentTime, measured on the same frames and avatars through
            // SceneGBufferRecorder::attStageProfile. attHarvestMs is harvestUnrenderedDrawableFaces per
            // attachment prim; the rigged and unrigged fast replays and the drawinfo batches of rigged
            // and unrigged faces are parts of it, and attRigPackMs (packing rigged slices) is a part of
            // attRigBatchMs. attTexMs is the texture resolution of the whole attachment harvest; it
            // overlaps the others and is only counted with the interactive texture budget.
            double attHarvestMs = 0.0, attRigReplayMs = 0.0, attStaticReplayMs = 0.0;
            double attRigBatchMs = 0.0, attRigPackMs = 0.0, attStaticBatchMs = 0.0, attTexMs = 0.0;
            U32 attPrims = 0u, attRigFaces = 0u, attStaticFaces = 0u, attRigPacks = 0u;
            // Round 32: parts of attRigReplayMs. attRigValidateMs is validateLiveRiggedObjectRecord and
            // attRigEmitMs the emit phase (phase B) of tryReplayCachedRiggedObjectRecord; the rest is the
            // record lookup and the per-face checks of phase A. attRigReplayPrims are prims with a
            // replay record, attRigReplayHitPrims the ones fully replayed, attRigEmitFaces the faces
            // emitted by phase B.
            double attRigValidateMs = 0.0, attRigEmitMs = 0.0;
            double attRigTexCheckMs = 0.0, attRigBoundsMs = 0.0;
            double attRigGenLodMs = 0.0, attRigStampMs = 0.0, attRigPalMs = 0.0;
            double proxyMs = 0.0, proxyCapMs = 0.0, proxyMatMs = 0.0;
            U32 attRigReplayPrims = 0u, attRigReplayHitPrims = 0u, attRigEmitFaces = 0u;
            // Round 33: parts of bodyTime, measured on the same frames and avatars through
            // SceneGBufferRecorder::bodyStageProfile. bodyTexMs is the part texture check, bodyMorphHashMs
            // the hash of the morphed vertices, bodySliceMs the slice lookup and the arena admission,
            // bodySkinMs the pose hash, the joint matrices, the bounds and the skin dispatch, and
            // bodyEmitMs the draw item. bodyParts are the parts that reach the morph hash, bodyHashVerts
            // the vertices whose coordinates and normals were hashed, bodyHashReuses the parts whose
            // hash was reused.
            double bodyTexMs = 0.0, bodyMorphHashMs = 0.0, bodySliceMs = 0.0, bodySkinMs = 0.0, bodyEmitMs = 0.0;
            U32 bodyParts = 0u, bodyHashReuses = 0u;
            U64 bodyHashVerts = 0u;
        };
    extern std::mutex sRetainedSpatialGroupMutex;
    extern std::unordered_map<const LLSpatialGroup*, RetainedSpatialGroupCacheEntry> sRetainedSpatialGroupCache;
    extern std::unordered_map<std::uint64_t, std::vector<const LLSpatialGroup*>> sVboSerialToRetainedSgs;
    extern std::unordered_set<const LLSpatialGroup*> sInvalidatedSpatialGroupsSinceLastFrame;
    extern std::vector<std::uint64_t> sPendingRetiredStaticSliceKeys;
    extern std::vector<PendingInvalidatedVboSerial> sPendingInvalidatedVboSerials;
    inline constexpr U32 kMaxStaticArenaVerts = 32000000u;
    inline constexpr U32 kMaxStaticArenaIndices = 128000000u;
    inline constexpr U32 kStaticArenaHighWaterVerts = 27200000u;
    inline constexpr U32 kStaticArenaHighWaterIndices = 108800000u;
    inline constexpr U32 kStaticArenaCompactMinDeadVerts = 256000u;
    inline constexpr U32 kStaticArenaCompactMinDeadIndices = 1024000u;

    extern FiredodoRetainedSceneDiagCounters sRetainedSceneDiag;
    extern std::unordered_map<std::uint64_t, Step2bFastReplayCacheEntry> sStep2bFastReplayCache;
    inline std::uint64_t liveGltfMatMutationEpoch() noexcept
    {
        return firedodo_step2a_cache::gltfMaterialMutationEpoch();
    }
    inline void bumpLiveGltfMatMutationEpoch() noexcept
    {
        firedodo_step2a_cache::noteGltfMaterialMutation();
    }
    using SnapshotDrawInput = FiredodoSnapshotDrawInput;
    using WorldAlphaKind = LLCullResult::WorldAlphaKind;

    using ClubClock = std::chrono::steady_clock;

    struct CachedStep2bFoliageEntry
    {
        LLUUID objectId;
        LLViewerObject* rawObj = nullptr;
    };

    using FiredodoColdVboHasHiddenVertsFn = bool (*)(const LLVertexBuffer* vb) noexcept;
    extern thread_local FiredodoColdVboHasHiddenVertsFn sColdVboHasHiddenVertsFn;
    LLFace* recoverFailedFetchedGltfFace(
        const FiredodoFinalWorldGroups* groups, const LLVertexBuffer* buffer, U32 start,
        FiredodoFailedGltfGroupsProbe::Sample* sample);

    struct FastRiggedMapDrawEntry
    {
        const LLVertexBuffer* vb = nullptr;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
        U32 vStart = 0u;
        U32 vEnd = 0u;
        U32 iOffset = 0u;
        U32 iCount = 0u;
        U32 passType = 0u;
        U32 passDrawMode = 0u;
        U32 poolType = 0u;
        const LLMeshSkinInfo* skinInfo = nullptr;
        U64 skinHash = 0u;
        const LLVOAvatar* avatarPtr = nullptr;
        const LLMatrix4* modelMatrix = nullptr;
        const LLGLTFMaterial* gltfMat = nullptr;
        const LLMaterial* legacyMat = nullptr;
        const LLViewerTexture* primTex = nullptr;
        const LLViewerTexture* normTex = nullptr;
        const LLViewerTexture* ormTex = nullptr;
        const LLViewerTexture* emTex = nullptr;
        U32 bump = 0u;
        U32 shiny = 0u;
        std::uint8_t blendFuncSrc = 0u;
        std::uint8_t blendFuncDst = 0u;
        F32 alphaMaskCutoff = 0.0f;
        F32 envIntensity = 0.0f;
        LLVector4 specColor;
        bool fullbright = false;
        bool hasGlow = false;
        bool hasMatStateHash = false;
        bool expectedGlowOverlap = false;
        std::uint64_t expectedHiddenHash = 0u;
        std::uint64_t lastGltfMatEpoch = 0u;
        std::uint64_t gltfStateHash = 0u;
        std::uint64_t riggedBindArenaGen = 0u;
        U32 lastUsedFrame = 0u;
        U32 lastTexCheckCommitSerial = 0u;
        U32 verifiedTexSlotsCommitSerial = 0u;
        U64 verifiedTexSlotsEvictEpoch = 0u;
        bool verifiedTexSlotsValid = false;
        U32 subCount = 0u;
        // Round 48: cache multi-texture rigged batches (mTextureList.size() <= 8) so SL mesh
        // bodies/clothing batched across multiple textures hit sFastRiggedMapDraws instead of
        // running full appendDrawInfoBatch every frame.
        U32 texListCount = 0u;
        std::array<const LLViewerTexture*, 8u> texListPtrs{};
        std::array<std::uint8_t, 8u> subTexListIdx{0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
        std::array<CachedRiggedSubDrawTemplate, 8u> subs{};
    };

    // Round 33: per classic avatar body part (avatarPartKey), the slice it used last and the
    // memo of its morph hash. morphHash is the hash of the part's coordinates and normals after
    // hashPrefix; it stays valid while the mesh reports the same vertex write epoch for the same
    // arrays (LLPolyMesh::getVertexWriteEpoch). A new entry has no slice (lastSliceKey 0; slice
    // keys are never 0) and no memo (hashEpoch 0; epochs start at 1).
    struct ClassicPartState
    {
        std::uint64_t lastSliceKey = 0u;
        std::uint64_t hashPrefix = 0u;
        U64 hashEpoch = 0u;
        const void* hashCoords = nullptr;
        const void* hashNorms = nullptr;
        std::uint64_t morphHash = 0u;
    };

    struct SceneGBufferTlsState
    {
        D3D12SceneTextureKeyPacket harvestedTextureKeys;
        std::vector<EmittedRiggedOutlineSlice> sFrameEmittedRiggedSlices;
        PerAvatarCpuRiggedBudgetTable sPerAvatarCpuRiggedVerts;
        std::vector<D3D12NativeSceneVertex> mergedVerts;
        std::vector<U32> mergedIndices;
        std::vector<D3D12NativeMeshDrawItem> mergedDraws;
        std::vector<std::uint64_t> mergedDrawVelocityKeys;
        std::vector<D3D12NativeMeshDrawItem> impostorBakeDraws;
        std::uint64_t sStaticArenaGeneration = 1u;
        std::unordered_map<std::uint64_t, CachedLodSpanRecord> sCachedLodSpanMap;
        std::unordered_map<std::uint64_t, CachedVolumeFaceMultiLodRecord> sCachedVolFaceMultiLodMap;
        std::unordered_map<std::uint64_t, CachedSliceMultiLodRecord> sSliceKeyToMultiLodMap;
        FiredodoFlatStampMap<std::uint64_t, std::uint32_t, 65536u> sFramePersistentKeyOccMap;
        std::vector<BakeVbRange> sBakeEmittedVbRanges;
        std::unordered_map<std::uint64_t, StaticVboSlice> staticVboSliceCache;
        std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> sVboSerialToSliceKeys;
        std::unordered_map<std::uint64_t, StaticSliceLineage> sStaticSliceLineage;
        std::unordered_map<std::uint64_t, D3D12CachedRiggedSlice> sRiggedSliceCache;
        std::unordered_map<std::uint64_t, ClassicPartState> sClassicPartLastSliceKey;
        FiredodoFlatStampSet<U32, 1024u> sLive3DAvatarLocalIds;
        U64 sLiveStaticSliceHeapBytes = 0u;
        U64 sLiveRiggedSliceHeapBytes = 0u;
        U64 sLiveRiggedCpuStagingBytes = 0u;
        U32 sRiggedArrivalBurstFrames = 0u;
        std::unordered_map<std::uint64_t, CachedRiggedObjReplayRecord> sCachedRiggedObjectFaces;
        std::unordered_map<const LLDrawInfo*, FastRiggedMapDrawEntry> sFastRiggedMapDraws;
        std::vector<float> sFramePrepackedBoneRows;
        std::unordered_map<std::uint64_t, CachedObjectSliceRecord> lastObjectSliceKeys;
        std::vector<CachedManualProbeEntry> sCachedManualProbeObjects;
        std::vector<CachedStep2bCandidate> sCachedStep2bCandidates;
        U64 sLastStep2bScanFrame = 0u;
        S32 sLastStep2bObjCount = -1;
        U32 sLastStep2bDeadCount = 0u;
        U32 sLastStep2bNewCount = 0u;
        StaticArenaBucketedFreeSpans sStaticArenaRetiredVertSpans;
        StaticArenaBucketedFreeSpans sStaticArenaRetiredIdxSpans;
        U32 sStaticArenaDeadVerts = 0u;
        U32 sStaticArenaDeadIndices = 0u;
        std::uint64_t sStaticArenaRetireSerial = 1u;
        std::vector<GpuRiggedBindVertex64> sRiggedBindArenaDeltaVerts;
        std::vector<U32> sRiggedBindArenaDeltaIndices;
        std::vector<GpuRiggedBindVertex64> sBuildSliceBindVertsScratch;
        std::vector<U32> sBuildSliceLocalIndicesScratch;
        std::vector<FiredodoRiggedBindCopySpan> sRiggedBindCopyVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> sRiggedBindCopyIdxSpans;
        U32 sRiggedBindArenaTotalVerts = 0u;
        U32 sRiggedBindArenaTotalIndices = 0u;
        std::uint64_t sRiggedBindArenaGeneration = 1u;
        U32 sSkinnedOutputArenaTotalVerts = 0u;
        std::vector<GpuSkinJob32> sFrameGpuSkinJobs;
        std::vector<float> sCurrBonePaletteFloat4;
        std::vector<float> sPrevBonePaletteFloat4;
        std::unordered_map<std::uint64_t, CachedBonePaletteHistoryEntry> sPersistentBonePaletteHistory;
        FlatPrevDrawMatrixTable sPrevDrawWorldMatricesByKey;
        std::vector<float> sPrevDrawWorldMatricesCamRel16f;
        std::array<float, 3> sLastVelocityCamOrigin{0.0f, 0.0f, 0.0f};
        bool sHasLastVelocityCamOrigin = false;
        FiredodoFlatStampSet<U32, 256u> sFrameAdmittedUploadAvatarIds;
        FiredodoFlatStampMap<const LLGLTFMaterial*, std::uint64_t, 1024u> sFrameGltfMatHashMemo;
        std::unordered_map<const LLSpatialGroup*, RetainedGroupRejectCooldown> sRetainedGroupRejectCooldown;
        std::vector<const LLSpatialGroup*> sLastFrameInvalidatedSpatialGroups;
        std::vector<ActiveRegionWaterSpan> sActiveRegionWaterSpans;
        std::vector<firedodo_d3d12_cutover::FiredodoGpuTerrainRegionMaterial> sFrameTerrainRegions;
        std::vector<PendingDynamicPackJob> sPendingDynPackJobs;
        FiredodoFlatStampMap<U32, U32, 1024u> sAvatarRiggedSubmeshCounter;
        FiredodoFlatStampMap<const LLVertexBuffer*, FrameVboStampPair, 16384u> frameVboStamps;
        FiredodoFlatStampSet<std::uint64_t, 65536u> renderedObjKeys64;
        FiredodoFlatStampSet<const LLDrawable*, 32768u> renderedDrawables;
        std::vector<LLViewerObject*> sStep2aDirtyVisibleVolumes;
        FiredodoFlatStampSet<std::uint64_t, 32768u> renderedDrawKeys;
        FiredodoFlatStampSet<std::uint64_t, 65536u> renderedExactVbRanges;
        FiredodoFlatStampMap<const LLVertexBuffer*, S32, 16384u> renderedVbIntervalHeads;
        std::vector<RenderedVbIntervalNode> renderedVbIntervalNodes;
        FiredodoFlatStampMap<const LLVertexBuffer*, S32, 16384u> renderedVbCoverHeads;
        std::vector<firedodo_step2a_cache::CoalescedVbCoverNode> renderedVbCoverNodes;
        FiredodoFlatStampMap<const LLVertexBuffer*, S32, 16384u> hiddenVbIntervalHeads;
        std::vector<RenderedVbIntervalNode> hiddenVbIntervalNodes;
        FiredodoFlatStampMap<const LLVertexBuffer*, S32, 16384u> glowVbIntervalHeads;
        FiredodoFlatStampSet<U32, 512u> sSelfHiddenMouselookObjIds;
        FiredodoFlatStampSet<std::uintptr_t, 512u> sSelfHiddenMouselookDrawables;
        std::vector<LocalProbeCandidate> sLocalProbes;
        std::vector<PlanarMirrorCandAnchor> sMatchedPlanarMirrors;
        std::vector<PlanarMirrorCandAnchor> sCoplanarMirrorAnchors;
        FiredodoFlatStampSet<const LLDrawInfo*, 16384u> sRetainedHandledDrawInfos;
        FiredodoFlatStampSet<const LLSpatialGroup*, 8192u> sRetainedStampedGroupsThisFrame;
        std::vector<const LLSpatialGroup*> sRetainedStampedGroupListThisFrame;
        FiredodoFlatStampMap<const LLDrawInfo*, U32, 8192u> sRetainedOpaqueMapOrder;
        FiredodoFlatStampSet<const LLDrawInfo*, 16384u> sCandidateRetainDrawInfos;
        std::unordered_map<const LLSpatialGroup*, RetainedGroupTexMatSideEntry> sRetainedGroupTexMatCache;
        std::vector<D3D12PickableObjectRecord> recorded;
        FiredodoFlatStampSet<const LLViewerObject*, 16384u> sRecordedPickableObjs;
        std::array<float, 3> sLastPickCamOrigin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> sLastPickCamFwd{0.0f, 1.0f, 0.0f};
        FiredodoFlatStampSet<std::uint64_t, 4096u> sStep2bAvSeenOwnerHashes;
        std::unordered_map<const LLVOAvatar*, CachedAvatarAttachmentKeys> sAvatarAttachmentKeys;
        std::vector<LLViewerObject*> sPendingStep2bAvatarAttachments;
        std::vector<ObjectDistEntry> sortedObjects;
        FiredodoFlatStampMap<const LLViewerObject*, S32, 65536u> sStep2bObjListIdxMap;
        std::vector<PerObjectHarvestBucket> objectBuckets;
        std::chrono::steady_clock::time_point fas20NextLegacyAlphaTrace;
        U32 fas20LegacyAlphaTraceLines = 0u;
        std::array<U64, 128> fas20LegacyAlphaTraceCases{};
        U32 fas20LegacyAlphaTraceCaseCount = 0u;
        bool sPrevStep2aWasSlow = false;
        std::vector<PbrRoleUvPair> mergedPbrRoleUvPairs;
        std::vector<D3D12NativeSceneVertex> impostorBakeVerts;
        std::vector<U32> impostorBakeIndices;
        std::vector<FiredodoAvatarImpostorBakeJob> impostorBakeJobs;
        std::vector<FiredodoAvatarImpostorBillboardItem> impostorBillboards;
        std::vector<FiredodoProxyMaterialDrawEntry> proxyMaterialDraws;
        bool proxyMaterialDrawsAnyTexMatrix = false;
        U64 nextDynamicSceneSerial = 0u;
        std::unordered_set<std::uint64_t> sFrameRefreshedDirtyVolKeys;
        std::unordered_set<std::uint64_t> sFrameIncompleteMultiLodVols;
        std::unordered_map<U32, std::vector<std::uint64_t>> sRiggedOwnerSliceKeys;
        std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> sVboSerialToRiggedSliceKeys;
        U64 sRetainedImpostorBindBytesAtSweep = 0u;
        U32 sRetainedImpostorBindSlicesAtSweep = 0u;
        U64 sRiggedSliceEraseEpoch = 1u;
        firedodo_d3d12_arena_indirection::RiggedSliceArenaFullBackoffTable sRiggedSliceArenaFullBackoff;
        std::array<CachedDrawableStampEntry, 16384u> sDrawableStampCache{};
        U32 sDrawableStampCacheGen = 1u;
        std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> sVboSerialToRiggedObjKeys;
        FrameAvatarSkinPaletteCache sFrameAvatarSkinPaletteCache;
        std::vector<D3D12NativeSceneVertex> sStaticArenaDeltaVerts;
        std::vector<U32> sStaticArenaDeltaIndices;
        std::vector<FiredodoRiggedBindCopySpan> sStaticArenaCopyVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> sStaticArenaCopyIdxSpans;
        U32 sStaticArenaTotalVerts = 0u;
        U32 sStaticArenaTotalIndices = 0u;
        bool sPendingStaticArenaCompaction = false;
        U64 sDxrRangeRevision = 0u;
        std::vector<RetiredRiggedArenaSpan> sRiggedBindFreeVertSpans;
        std::vector<RetiredRiggedArenaSpan> sRiggedBindFreeIdxSpans;
        U32 sRiggedBindArenaDeadVerts = 0u;
        U32 sRiggedBindArenaDeadIndices = 0u;
        bool sPendingRiggedBindArenaCompaction = false;
        U32 sSkinnedOutputArenaDeadVerts = 0u;
        std::vector<RetiredRiggedArenaSpan> sSkinnedOutputFreeSpans;
        U32 sFrameGpuSkinVertsDispatched = 0u;
        U32 sFrameGpuSkinPoseCacheHits = 0u;
        U32 sFrameRiggedWeightedPoseHits = 0u;
        U32 sFrameSelfRiggedSlicesDispatched = 0u;
        U32 sFrameSelfRiggedPoseHits = 0u;
        U32 sFrameSelfRiggedVertsDispatched = 0u;
        U64 sFrameSelfRiggedFirstPoseHash = 0u;
        U32 sSelfAnimZeroSkinStreak = 0u;
        U32 sSelfAnimLastDiagFrame = 0u;
        bool sSelfAnimAnomalyActive = false;
        U32 sFrameRiggedBindUploadVerts = 0u;
        U64 sFrameRiggedBindUploadBytes = 0u;
        U32 sFrameBakeRiggedBindUploadVerts = 0u;
        U64 sFrameBakeRiggedBindUploadBytes = 0u;
        U32 sFrameBakeBurstAvatarId = 0u;
        U32 sRiggedEvictNoProgressFrame = 0u;
        U64 sRiggedEvictNoProgressEpoch = 0u;
        std::vector<RenderedVbIntervalNode> glowVbIntervalNodes;
        std::vector<D3D12NativeSceneVertex> sWaterExclusionVerts;
        std::vector<U32> sWaterExclusionIndices;
        std::vector<D3D12NativeMeshDrawItem> sWaterExclusionDraws;
        U32 sLastPickFrame = 0u;
        U64 sLastPickRegionHandle = 0u;
        U64 sLastPickVolEpoch = 0u;
        float sLastPickZoomSq = 0.0f;
        std::vector<CachedStep2bFoliageEntry> sStep2bTreeGrassCandidates;
        U32 sLastTreeGrassScanFrame = 0u;
        S32 sLastTreeGrassObjCount = -1;
        U32 sStaticGpuSlackFrames = 0u;
        U32 sRiggedGpuSlackFrames = 0u;
        U32 sLastStaticGpuShrinkReqFrame = 0u;
        U32 sLastRiggedGpuShrinkReqFrame = 0u;
        U64 sLastStaticShrinkAttemptedCapBytes = 0u;
        U64 sLastStaticShrinkAttemptedLiveBytes = 0u;
        U64 sLastRiggedShrinkAttemptedCapBytes = 0u;
        U64 sLastRiggedShrinkAttemptedLiveBytes = 0u;
        std::uint64_t sLastMultiLodArenaGen = 0u;
        U64 sLastManualProbeScanFrame = 0u;
        S32 sLastManualProbeObjCount = -1;
        U32 sLastManualProbeDeadCount = 0u;
        U64 sLastRiggedArenaCompactFrame = 0u;
        std::uint64_t sLastSliceCacheEpoch = 0u;
        U64 sLastSliceCachePruneFrame = 0u;
        U64 sLastArenaCompactFrame = 0u;
        U64 sLastActiveRegionHandle = 0u;
        std::unique_ptr<RiggedBindMissHistory> sRiggedBindMissHistory;
        std::vector<D3D12NativeSceneVertex> sUncachedDynStagingVerts;
        std::vector<U32> sUncachedDynStagingIndices;
        std::vector<std::vector<D3D12NativeSceneVertex>> sRetainedDynPackVertVecs;
        std::vector<std::vector<U32>> sRetainedDynPackIdxVecs;
    };

    SceneGBufferTlsState& sceneGBufferTlsState() noexcept;

    struct SceneGBufferRecorder;

    struct ScenePassBridgeCtx
    {
        SceneGBufferRecorder* rec = nullptr;
        std::function<bool(const firedodo_d3d12_cutover::D3D12NativeSceneVertex*, U32, const U32*, U32, S32&, U32&)> allocArenaFn;
        std::function<void(S32, U32, U32, U32, U32)> retireArenaFn;
        bool enableResolveStep2b = false;
    };

    struct SceneGBufferRecorder
    {
        explicit SceneGBufferRecorder(
            U32 inWidth,
            U32 inHeight,
            const FiredodoCameraLateralProjection* inCamProj,
            const FiredodoFinalWorldGroups* inFinalGroups,
            const FiredodoWorldLightInput* inLightInput,
            const FiredodoWorldEepLighting* inEepLighting) noexcept
            : width(inWidth)
            , height(inHeight)
            , camera_projection(inCamProj)
            , final_world_groups(inFinalGroups)
            , light_input(inLightInput)
            , eep_lighting(inEepLighting)
            , tls(sceneGBufferTlsState())
        {}

        U32 width = 0u;
        U32 height = 0u;
        const FiredodoCameraLateralProjection* camera_projection = nullptr;
        const FiredodoFinalWorldGroups* final_world_groups = nullptr;
        const FiredodoWorldLightInput* light_input = nullptr;
        const FiredodoWorldEepLighting* eep_lighting = nullptr;

        SceneGBufferTlsState& tls;
        D3D12SceneTextureKeyPacket& harvestedTextureKeys = tls.harvestedTextureKeys;
        std::vector<EmittedRiggedOutlineSlice>& sFrameEmittedRiggedSlices = tls.sFrameEmittedRiggedSlices;
        PerAvatarCpuRiggedBudgetTable& sPerAvatarCpuRiggedVerts = tls.sPerAvatarCpuRiggedVerts;
        std::vector<D3D12NativeSceneVertex>& mergedVerts = tls.mergedVerts;
        std::vector<U32>& mergedIndices = tls.mergedIndices;
        std::vector<D3D12NativeMeshDrawItem>& mergedDraws = tls.mergedDraws;
        std::vector<std::uint64_t>& mergedDrawVelocityKeys = tls.mergedDrawVelocityKeys;
        std::vector<D3D12NativeMeshDrawItem>& impostorBakeDraws = tls.impostorBakeDraws;
        std::uint64_t& sStaticArenaGeneration = tls.sStaticArenaGeneration;
        std::unordered_map<std::uint64_t, CachedLodSpanRecord>& sCachedLodSpanMap = tls.sCachedLodSpanMap;
        std::unordered_map<std::uint64_t, CachedVolumeFaceMultiLodRecord>& sCachedVolFaceMultiLodMap = tls.sCachedVolFaceMultiLodMap;
        std::unordered_map<std::uint64_t, CachedSliceMultiLodRecord>& sSliceKeyToMultiLodMap = tls.sSliceKeyToMultiLodMap;
        FiredodoFlatStampMap<std::uint64_t, std::uint32_t, 65536u>& sFramePersistentKeyOccMap = tls.sFramePersistentKeyOccMap;
        std::vector<BakeVbRange>& sBakeEmittedVbRanges = tls.sBakeEmittedVbRanges;
        std::unordered_map<std::uint64_t, StaticVboSlice>& staticVboSliceCache = tls.staticVboSliceCache;
        std::unordered_map<std::uint64_t, std::vector<std::uint64_t>>& sVboSerialToSliceKeys = tls.sVboSerialToSliceKeys;
        std::unordered_map<std::uint64_t, StaticSliceLineage>& sStaticSliceLineage = tls.sStaticSliceLineage;
        std::unordered_map<std::uint64_t, D3D12CachedRiggedSlice>& sRiggedSliceCache = tls.sRiggedSliceCache;
        std::unordered_map<std::uint64_t, ClassicPartState>& sClassicPartLastSliceKey = tls.sClassicPartLastSliceKey;
        FiredodoFlatStampSet<U32, 1024u>& sLive3DAvatarLocalIds = tls.sLive3DAvatarLocalIds;
        U64& sLiveStaticSliceHeapBytes = tls.sLiveStaticSliceHeapBytes;
        U64& sLiveRiggedSliceHeapBytes = tls.sLiveRiggedSliceHeapBytes;
        U64& sLiveRiggedCpuStagingBytes = tls.sLiveRiggedCpuStagingBytes;
        U32& sRiggedArrivalBurstFrames = tls.sRiggedArrivalBurstFrames;
        std::unordered_map<std::uint64_t, CachedRiggedObjReplayRecord>& sCachedRiggedObjectFaces = tls.sCachedRiggedObjectFaces;
        std::unordered_map<const LLDrawInfo*, FastRiggedMapDrawEntry>& sFastRiggedMapDraws = tls.sFastRiggedMapDraws;
        std::vector<float>& sFramePrepackedBoneRows = tls.sFramePrepackedBoneRows;
        std::unordered_map<std::uint64_t, CachedObjectSliceRecord>& lastObjectSliceKeys = tls.lastObjectSliceKeys;
        std::vector<CachedManualProbeEntry>& sCachedManualProbeObjects = tls.sCachedManualProbeObjects;
        std::vector<CachedStep2bCandidate>& sCachedStep2bCandidates = tls.sCachedStep2bCandidates;
        U64& sLastStep2bScanFrame = tls.sLastStep2bScanFrame;
        S32& sLastStep2bObjCount = tls.sLastStep2bObjCount;
        U32& sLastStep2bDeadCount = tls.sLastStep2bDeadCount;
        U32& sLastStep2bNewCount = tls.sLastStep2bNewCount;
        StaticArenaBucketedFreeSpans& sStaticArenaRetiredVertSpans = tls.sStaticArenaRetiredVertSpans;
        StaticArenaBucketedFreeSpans& sStaticArenaRetiredIdxSpans = tls.sStaticArenaRetiredIdxSpans;
        U32& sStaticArenaDeadVerts = tls.sStaticArenaDeadVerts;
        U32& sStaticArenaDeadIndices = tls.sStaticArenaDeadIndices;
        std::uint64_t& sStaticArenaRetireSerial = tls.sStaticArenaRetireSerial;
        std::vector<GpuRiggedBindVertex64>& sRiggedBindArenaDeltaVerts = tls.sRiggedBindArenaDeltaVerts;
        std::vector<U32>& sRiggedBindArenaDeltaIndices = tls.sRiggedBindArenaDeltaIndices;
        std::vector<GpuRiggedBindVertex64>& sBuildSliceBindVertsScratch = tls.sBuildSliceBindVertsScratch;
        std::vector<U32>& sBuildSliceLocalIndicesScratch = tls.sBuildSliceLocalIndicesScratch;
        std::vector<FiredodoRiggedBindCopySpan>& sRiggedBindCopyVertSpans = tls.sRiggedBindCopyVertSpans;
        std::vector<FiredodoRiggedBindCopySpan>& sRiggedBindCopyIdxSpans = tls.sRiggedBindCopyIdxSpans;
        U32& sRiggedBindArenaTotalVerts = tls.sRiggedBindArenaTotalVerts;
        U32& sRiggedBindArenaTotalIndices = tls.sRiggedBindArenaTotalIndices;
        std::uint64_t& sRiggedBindArenaGeneration = tls.sRiggedBindArenaGeneration;
        U32& sSkinnedOutputArenaTotalVerts = tls.sSkinnedOutputArenaTotalVerts;
        std::vector<GpuSkinJob32>& sFrameGpuSkinJobs = tls.sFrameGpuSkinJobs;
        std::vector<float>& sCurrBonePaletteFloat4 = tls.sCurrBonePaletteFloat4;
        std::vector<float>& sPrevBonePaletteFloat4 = tls.sPrevBonePaletteFloat4;
        std::unordered_map<std::uint64_t, CachedBonePaletteHistoryEntry>& sPersistentBonePaletteHistory = tls.sPersistentBonePaletteHistory;
        FlatPrevDrawMatrixTable& sPrevDrawWorldMatricesByKey = tls.sPrevDrawWorldMatricesByKey;
        std::vector<float>& sPrevDrawWorldMatricesCamRel16f = tls.sPrevDrawWorldMatricesCamRel16f;
        std::array<float, 3>& sLastVelocityCamOrigin = tls.sLastVelocityCamOrigin;
        bool& sHasLastVelocityCamOrigin = tls.sHasLastVelocityCamOrigin;
        FiredodoFlatStampSet<U32, 256u>& sFrameAdmittedUploadAvatarIds = tls.sFrameAdmittedUploadAvatarIds;
        FiredodoFlatStampMap<const LLGLTFMaterial*, std::uint64_t, 1024u>& sFrameGltfMatHashMemo = tls.sFrameGltfMatHashMemo;
        std::unordered_map<const LLSpatialGroup*, RetainedGroupRejectCooldown>& sRetainedGroupRejectCooldown = tls.sRetainedGroupRejectCooldown;
        std::vector<const LLSpatialGroup*>& sLastFrameInvalidatedSpatialGroups = tls.sLastFrameInvalidatedSpatialGroups;
        std::vector<ActiveRegionWaterSpan>& sActiveRegionWaterSpans = tls.sActiveRegionWaterSpans;
        std::vector<firedodo_d3d12_cutover::FiredodoGpuTerrainRegionMaterial>& sFrameTerrainRegions = tls.sFrameTerrainRegions;
        std::vector<PendingDynamicPackJob>& sPendingDynPackJobs = tls.sPendingDynPackJobs;
        FiredodoFlatStampMap<U32, U32, 1024u>& sAvatarRiggedSubmeshCounter = tls.sAvatarRiggedSubmeshCounter;
        FiredodoFlatStampMap<const LLVertexBuffer*, FrameVboStampPair, 16384u>& frameVboStamps = tls.frameVboStamps;
        FiredodoFlatStampSet<std::uint64_t, 65536u>& renderedObjKeys64 = tls.renderedObjKeys64;
        FiredodoFlatStampSet<const LLDrawable*, 32768u>& renderedDrawables = tls.renderedDrawables;
        std::vector<LLViewerObject*>& sStep2aDirtyVisibleVolumes = tls.sStep2aDirtyVisibleVolumes;
        FiredodoFlatStampSet<std::uint64_t, 32768u>& renderedDrawKeys = tls.renderedDrawKeys;
        FiredodoFlatStampSet<std::uint64_t, 65536u>& renderedExactVbRanges = tls.renderedExactVbRanges;
        FiredodoFlatStampMap<const LLVertexBuffer*, S32, 16384u>& renderedVbIntervalHeads = tls.renderedVbIntervalHeads;
        std::vector<RenderedVbIntervalNode>& renderedVbIntervalNodes = tls.renderedVbIntervalNodes;
        FiredodoFlatStampMap<const LLVertexBuffer*, S32, 16384u>& renderedVbCoverHeads = tls.renderedVbCoverHeads;
        std::vector<firedodo_step2a_cache::CoalescedVbCoverNode>& renderedVbCoverNodes = tls.renderedVbCoverNodes;
        FiredodoFlatStampMap<const LLVertexBuffer*, S32, 16384u>& hiddenVbIntervalHeads = tls.hiddenVbIntervalHeads;
        std::vector<RenderedVbIntervalNode>& hiddenVbIntervalNodes = tls.hiddenVbIntervalNodes;
        FiredodoFlatStampMap<const LLVertexBuffer*, S32, 16384u>& glowVbIntervalHeads = tls.glowVbIntervalHeads;
        FiredodoFlatStampSet<U32, 512u>& sSelfHiddenMouselookObjIds = tls.sSelfHiddenMouselookObjIds;
        FiredodoFlatStampSet<std::uintptr_t, 512u>& sSelfHiddenMouselookDrawables = tls.sSelfHiddenMouselookDrawables;
        std::vector<LocalProbeCandidate>& sLocalProbes = tls.sLocalProbes;
        std::vector<PlanarMirrorCandAnchor>& sMatchedPlanarMirrors = tls.sMatchedPlanarMirrors;
        std::vector<PlanarMirrorCandAnchor>& sCoplanarMirrorAnchors = tls.sCoplanarMirrorAnchors;
        FiredodoFlatStampSet<const LLDrawInfo*, 16384u>& sRetainedHandledDrawInfos = tls.sRetainedHandledDrawInfos;
        FiredodoFlatStampSet<const LLSpatialGroup*, 8192u>& sRetainedStampedGroupsThisFrame = tls.sRetainedStampedGroupsThisFrame;
        std::vector<const LLSpatialGroup*>& sRetainedStampedGroupListThisFrame = tls.sRetainedStampedGroupListThisFrame;
        FiredodoFlatStampMap<const LLDrawInfo*, U32, 8192u>& sRetainedOpaqueMapOrder = tls.sRetainedOpaqueMapOrder;
        FiredodoFlatStampSet<const LLDrawInfo*, 16384u>& sCandidateRetainDrawInfos = tls.sCandidateRetainDrawInfos;
        std::unordered_map<const LLSpatialGroup*, RetainedGroupTexMatSideEntry>& sRetainedGroupTexMatCache = tls.sRetainedGroupTexMatCache;
        std::vector<D3D12PickableObjectRecord>& recorded = tls.recorded;
        FiredodoFlatStampSet<const LLViewerObject*, 16384u>& sRecordedPickableObjs = tls.sRecordedPickableObjs;
        std::array<float, 3>& sLastPickCamOrigin = tls.sLastPickCamOrigin;
        std::array<float, 3>& sLastPickCamFwd = tls.sLastPickCamFwd;
        FiredodoFlatStampSet<std::uint64_t, 4096u>& sStep2bAvSeenOwnerHashes = tls.sStep2bAvSeenOwnerHashes;
        std::unordered_map<const LLVOAvatar*, CachedAvatarAttachmentKeys>& sAvatarAttachmentKeys = tls.sAvatarAttachmentKeys;
        std::vector<LLViewerObject*>& sPendingStep2bAvatarAttachments = tls.sPendingStep2bAvatarAttachments;
        std::vector<ObjectDistEntry>& sortedObjects = tls.sortedObjects;
        FiredodoFlatStampMap<const LLViewerObject*, S32, 65536u>& sStep2bObjListIdxMap = tls.sStep2bObjListIdxMap;
        std::vector<PerObjectHarvestBucket>& objectBuckets = tls.objectBuckets;
        std::chrono::steady_clock::time_point& fas20NextLegacyAlphaTrace = tls.fas20NextLegacyAlphaTrace;
        U32& fas20LegacyAlphaTraceLines = tls.fas20LegacyAlphaTraceLines;
        std::array<U64, 128>& fas20LegacyAlphaTraceCases = tls.fas20LegacyAlphaTraceCases;
        U32& fas20LegacyAlphaTraceCaseCount = tls.fas20LegacyAlphaTraceCaseCount;
        bool& sPrevStep2aWasSlow = tls.sPrevStep2aWasSlow;
        std::vector<PbrRoleUvPair>& mergedPbrRoleUvPairs = tls.mergedPbrRoleUvPairs;
        std::vector<D3D12NativeSceneVertex>& impostorBakeVerts = tls.impostorBakeVerts;
        std::vector<U32>& impostorBakeIndices = tls.impostorBakeIndices;
        std::vector<FiredodoAvatarImpostorBakeJob>& impostorBakeJobs = tls.impostorBakeJobs;
        std::vector<FiredodoAvatarImpostorBillboardItem>& impostorBillboards = tls.impostorBillboards;
        std::vector<FiredodoProxyMaterialDrawEntry>& proxyMaterialDraws = tls.proxyMaterialDraws;
        bool& proxyMaterialDrawsAnyTexMatrix = tls.proxyMaterialDrawsAnyTexMatrix;
        U64& nextDynamicSceneSerial = tls.nextDynamicSceneSerial;
        std::unordered_set<std::uint64_t>& sFrameRefreshedDirtyVolKeys = tls.sFrameRefreshedDirtyVolKeys;
        std::unordered_set<std::uint64_t>& sFrameIncompleteMultiLodVols = tls.sFrameIncompleteMultiLodVols;
        std::unordered_map<U32, std::vector<std::uint64_t>>& sRiggedOwnerSliceKeys = tls.sRiggedOwnerSliceKeys;
        std::unordered_map<std::uint64_t, std::vector<std::uint64_t>>& sVboSerialToRiggedSliceKeys = tls.sVboSerialToRiggedSliceKeys;
        U64& sRetainedImpostorBindBytesAtSweep = tls.sRetainedImpostorBindBytesAtSweep;
        U32& sRetainedImpostorBindSlicesAtSweep = tls.sRetainedImpostorBindSlicesAtSweep;
        U64& sRiggedSliceEraseEpoch = tls.sRiggedSliceEraseEpoch;
        firedodo_d3d12_arena_indirection::RiggedSliceArenaFullBackoffTable& sRiggedSliceArenaFullBackoff = tls.sRiggedSliceArenaFullBackoff;
        std::array<CachedDrawableStampEntry, 16384u>& sDrawableStampCache = tls.sDrawableStampCache;
        U32& sDrawableStampCacheGen = tls.sDrawableStampCacheGen;
        std::unordered_map<std::uint64_t, std::vector<std::uint64_t>>& sVboSerialToRiggedObjKeys = tls.sVboSerialToRiggedObjKeys;
        FrameAvatarSkinPaletteCache& sFrameAvatarSkinPaletteCache = tls.sFrameAvatarSkinPaletteCache;
        std::vector<D3D12NativeSceneVertex>& sStaticArenaDeltaVerts = tls.sStaticArenaDeltaVerts;
        std::vector<U32>& sStaticArenaDeltaIndices = tls.sStaticArenaDeltaIndices;
        std::vector<FiredodoRiggedBindCopySpan>& sStaticArenaCopyVertSpans = tls.sStaticArenaCopyVertSpans;
        std::vector<FiredodoRiggedBindCopySpan>& sStaticArenaCopyIdxSpans = tls.sStaticArenaCopyIdxSpans;
        U32& sStaticArenaTotalVerts = tls.sStaticArenaTotalVerts;
        U32& sStaticArenaTotalIndices = tls.sStaticArenaTotalIndices;
        bool& sPendingStaticArenaCompaction = tls.sPendingStaticArenaCompaction;
        U64& sDxrRangeRevision = tls.sDxrRangeRevision;
        std::vector<RetiredRiggedArenaSpan>& sRiggedBindFreeVertSpans = tls.sRiggedBindFreeVertSpans;
        std::vector<RetiredRiggedArenaSpan>& sRiggedBindFreeIdxSpans = tls.sRiggedBindFreeIdxSpans;
        U32& sRiggedBindArenaDeadVerts = tls.sRiggedBindArenaDeadVerts;
        U32& sRiggedBindArenaDeadIndices = tls.sRiggedBindArenaDeadIndices;
        bool& sPendingRiggedBindArenaCompaction = tls.sPendingRiggedBindArenaCompaction;
        U32& sSkinnedOutputArenaDeadVerts = tls.sSkinnedOutputArenaDeadVerts;
        std::vector<RetiredRiggedArenaSpan>& sSkinnedOutputFreeSpans = tls.sSkinnedOutputFreeSpans;
        U32& sFrameGpuSkinVertsDispatched = tls.sFrameGpuSkinVertsDispatched;
        U32& sFrameGpuSkinPoseCacheHits = tls.sFrameGpuSkinPoseCacheHits;
        U32& sFrameRiggedWeightedPoseHits = tls.sFrameRiggedWeightedPoseHits;
        U32& sFrameSelfRiggedSlicesDispatched = tls.sFrameSelfRiggedSlicesDispatched;
        U32& sFrameSelfRiggedPoseHits = tls.sFrameSelfRiggedPoseHits;
        U32& sFrameSelfRiggedVertsDispatched = tls.sFrameSelfRiggedVertsDispatched;
        U64& sFrameSelfRiggedFirstPoseHash = tls.sFrameSelfRiggedFirstPoseHash;
        U32& sSelfAnimZeroSkinStreak = tls.sSelfAnimZeroSkinStreak;
        U32& sSelfAnimLastDiagFrame = tls.sSelfAnimLastDiagFrame;
        bool& sSelfAnimAnomalyActive = tls.sSelfAnimAnomalyActive;
        U32& sFrameRiggedBindUploadVerts = tls.sFrameRiggedBindUploadVerts;
        U64& sFrameRiggedBindUploadBytes = tls.sFrameRiggedBindUploadBytes;
        U32& sFrameBakeRiggedBindUploadVerts = tls.sFrameBakeRiggedBindUploadVerts;
        U64& sFrameBakeRiggedBindUploadBytes = tls.sFrameBakeRiggedBindUploadBytes;
        U32& sFrameBakeBurstAvatarId = tls.sFrameBakeBurstAvatarId;
        U32& sRiggedEvictNoProgressFrame = tls.sRiggedEvictNoProgressFrame;
        U64& sRiggedEvictNoProgressEpoch = tls.sRiggedEvictNoProgressEpoch;
        std::vector<CachedStep2bFoliageEntry>& sStep2bTreeGrassCandidates = tls.sStep2bTreeGrassCandidates;
        U32& sLastTreeGrassScanFrame = tls.sLastTreeGrassScanFrame;
        S32& sLastTreeGrassObjCount = tls.sLastTreeGrassObjCount;
        U32& sStaticGpuSlackFrames = tls.sStaticGpuSlackFrames;
        U32& sRiggedGpuSlackFrames = tls.sRiggedGpuSlackFrames;
        U32& sLastStaticGpuShrinkReqFrame = tls.sLastStaticGpuShrinkReqFrame;
        U32& sLastRiggedGpuShrinkReqFrame = tls.sLastRiggedGpuShrinkReqFrame;
        U64& sLastStaticShrinkAttemptedCapBytes = tls.sLastStaticShrinkAttemptedCapBytes;
        U64& sLastStaticShrinkAttemptedLiveBytes = tls.sLastStaticShrinkAttemptedLiveBytes;
        U64& sLastRiggedShrinkAttemptedCapBytes = tls.sLastRiggedShrinkAttemptedCapBytes;
        U64& sLastRiggedShrinkAttemptedLiveBytes = tls.sLastRiggedShrinkAttemptedLiveBytes;
        std::uint64_t& sLastMultiLodArenaGen = tls.sLastMultiLodArenaGen;
        U64& sLastManualProbeScanFrame = tls.sLastManualProbeScanFrame;
        S32& sLastManualProbeObjCount = tls.sLastManualProbeObjCount;
        U32& sLastManualProbeDeadCount = tls.sLastManualProbeDeadCount;
        U64& sLastRiggedArenaCompactFrame = tls.sLastRiggedArenaCompactFrame;
        std::uint64_t& sLastSliceCacheEpoch = tls.sLastSliceCacheEpoch;
        U64& sLastSliceCachePruneFrame = tls.sLastSliceCachePruneFrame;
        U64& sLastArenaCompactFrame = tls.sLastArenaCompactFrame;
        U64& sLastActiveRegionHandle = tls.sLastActiveRegionHandle;
        std::unique_ptr<RiggedBindMissHistory>& sRiggedBindMissHistory = tls.sRiggedBindMissHistory;
        std::vector<D3D12NativeSceneVertex>& sUncachedDynStagingVerts = tls.sUncachedDynStagingVerts;
        std::vector<U32>& sUncachedDynStagingIndices = tls.sUncachedDynStagingIndices;
        std::vector<std::vector<D3D12NativeSceneVertex>>& sRetainedDynPackVertVecs = tls.sRetainedDynPackVertVecs;
        std::vector<std::vector<U32>>& sRetainedDynPackIdxVecs = tls.sRetainedDynPackIdxVecs;
        std::vector<RenderedVbIntervalNode>& glowVbIntervalNodes = tls.glowVbIntervalNodes;
        std::vector<D3D12NativeSceneVertex>& sWaterExclusionVerts = tls.sWaterExclusionVerts;
        std::vector<U32>& sWaterExclusionIndices = tls.sWaterExclusionIndices;
        std::vector<D3D12NativeMeshDrawItem>& sWaterExclusionDraws = tls.sWaterExclusionDraws;
        U32& sLastPickFrame = tls.sLastPickFrame;
        U64& sLastPickRegionHandle = tls.sLastPickRegionHandle;
        U64& sLastPickVolEpoch = tls.sLastPickVolEpoch;
        float& sLastPickZoomSq = tls.sLastPickZoomSq;

        std::chrono::steady_clock::time_point tSceneStart{};
        bool profileFinalWorldGroups = false;
        LLViewerCamera* cam = nullptr;
        LLVector3 orig{};
        LLVector3 fwd{};
        LLVector3 up{};
        LLVector3 right{};
        float fovY = 1.04719755f;
        float aspect = 1.0f;
        float zNear = 0.1f;
        float zFar = 256.0f;
        std::array<float, 3> camOriginArr{};
        std::array<float, 3> camFwdArr{};
        std::array<float, 3> camUpArr{};
        U32 frameNum = 0u;
        FiredodoStep2bVisibilityProbe* step2bVisibilityProbe = nullptr;
        decltype(&sStep2bVisibilityProbe->sample) step2bVisibilitySample = nullptr;
        firedodo_rigged_bind_diagnostics::Observer* riggedBindProbe = nullptr;
        bool profileWorldCamera = false;
        bool profileClubScene = false;
        bool useOwnerFaceBindingStamp = false;
        firedodo_attachment_owner::FaceBindingProbe* ownerFaceBindingProbe = nullptr;
        bool profileStep2aAvatars = false;
        bool periodicSampleFrame = false;
        bool sample2bAvClock = false;
        bool profileStep2aSubPhases = false;
        firedodo_d3d12_scene::ClubOwnerFaceValidationProfile clubOwnerFaceValidation{};
        firedodo_native::TerrainLightingParameters pbrSkyLighting{};
        const FiredodoWorldEepLighting* completedEep = nullptr;
        decltype(firedodoSceneGetWorldEepSkyTextureProof()) skyTextureProof = nullptr;
        bool pbrSkyLightingReady = false;
        firedodo_d3d12_cutover::CutoverDisplayAndExposurePolicy displayAndExposurePolicy{};
        bool displayAndExposurePolicyReady = false;
        bool showDebugAlpha = false;
        bool frameGtaoEnabled = false;
        float frameSsaoFactor = 1.0f;
        float frameSsaoEffect = 0.8f;
        float frameGtaoRadiusMeters = 3.2f;
        float frameSsaoMaxScale = 64.0f;
        const LLFace* tracedPbrFace = nullptr;
        U32 tracedBatchCount = 0u;
        bool reverseMainDepth = false;
        std::array<float, 16> viewMat{};
        std::array<float, 16> projMat{};
        std::array<float, 16> viewProjMat{};
        std::array<float, 16> invViewProjMat{};
        std::array<float, 2> jitterPx{0.0f, 0.0f};
        std::array<float, 3> cameraInspectFocusWorld{};
        float camZoomFactor = 1.0f;
        float camZoomFactorSq = 1.0f;
        bool profileStep2a = false;
        U32 frameStep2aRetainedCaptures = 0u;
        U32 frameAvatarWakesDeferred = 0u;
        U32 frameOwnerHierarchyMode = 0u;
        SceneWorldTexResolver* texResolverPtr = nullptr;
        double curSceneElapsedSec = 0.0;
        bool inInitialWarmupWindow = false;
        bool isCameraMovingForBudget = false;
        bool sceneBc5Trial = false;
        bool traceWorldTextureDemand = false;
        LLUUID selectedWorldMedia{};
        decltype(firedodo_d3d12_gpu_scene::mainThreadStagedDrawPersistentMeta()) stagedPersistentMeta = firedodo_d3d12_gpu_scene::mainThreadStagedDrawPersistentMeta();
        Step2aProbeSample step2aProbeSample{};
        Step2aProbeSample* probeProfile = nullptr;
        float preCheckCamDx = 0.0f;
        float preCheckCamDy = 0.0f;
        float preCheckCamDz = 0.0f;
        D3D12NativeSelectionFaceOverlay selectionFaceOverlay{};
        U32 totalRiggedVertsSkinned = 0u;
        bool persistentGpuSceneWant = false;
        std::array<float, 3> sPendingExactWorldTrans{0.0f, 0.0f, 0.0f};
        bool sPendingExactWorldTransValid = false;
        std::uint64_t sPendingMultiLodSliceKey = 0u;
        std::uint64_t sPendingVolObjKey64 = 0u;
        ImpostorBakeRedirectState sBakeRedirect{};
        std::uint16_t activeHarvestAvatarDecIdx = 0u;
        // Round 30: &clubAvatarLoop while the attachments of a profiled avatar are harvested (the
        // attachmentTime window), else null; the Step2aCpuScope timers of its parts read it.
        ClubAvatarLoopProfile* attStageProfile = nullptr;
        // Round 33: the same for the classic body of a profiled avatar (the bodyTime window).
        ClubAvatarLoopProfile* bodyStageProfile = nullptr;
        bool activeHarvestDynamicShadowCaster = false;
        bool activeHarvestIsAttachment = false;
        bool activeHarvestIsFlexible = false;
        float cameraWaterHeight = 20.0f;
        const std::array<float, 16> identityCamRelMatrix{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        U32 frameStep2bRiggedFastReplayHits = 0u;
        U32 staticArenaDrawsEmittedThisFrame = 0u;
        U32 riggedArenaDrawsEmittedThisFrame = 0u;
        bool regionChangedOrUnloaded = false;
        bool frameCameraTeleportCut32m = false;
        ScenePassBridgeCtx scenePassBridgeCtx{};
        ScenePassCallbacks scenePassCallbacks{};
        LLViewerRegion* region = nullptr;
        float waterHeight = 20.0f;
        std::size_t staticVertsEmitted = 0u;
        std::size_t staticIndicesEmitted = 0u;
        std::size_t staticDrawsEmitted = 0u;
        U32 waterDrawsEmitted = 0u;
        bool asyncRiggedPackAllowedForRemote = false;
        bool hideSelfAvatarInMainView = false;
        bool selfInMouselookMainView = false;
        bool retainMouselookHiddenSelfDraws = false;
        bool activeHarvestHideInMainCameraView = false;
        std::size_t drawsBeforeStep2A = 0u;
        bool planarMirrorActive = false;
        std::array<float, 4> planarMirrorPlaneWorld{0.0f, 0.0f, 1.0f, 0.0f};
        std::array<float, 16> planarMirrorViewProj{};
        std::array<float, 3> planarMirrorOriginWorld{};
        float planarMirrorRadius = 0.0f;
        LLCullResult* completedCull = nullptr;
        decltype(std::declval<LLCullResult*>()->getWorldBeaconFaces(0u)) beaconInput = nullptr;
        decltype(std::declval<const FiredodoFinalWorldGroups*>()->snapshot) snapshotGroups = nullptr;
        LLCullResult* currentSnapshotCull = nullptr;
        LLCullResult* snapshotDrawCull = nullptr;
        decltype(std::declval<decltype(snapshotGroups)>()->drawInputs.proof) snapshotDrawProof = nullptr;
        bool nativeWorldAlphaReady = false;
        bool hadRawWorldAlphaGroups = false;
        LLCullResult::WorldAlphaGroups alphaGroups{};
        bool cameraInsideWaterExclusion = false;
        bool sunShadowSweepActive = false;
        bool roofsWanted = false; // roofs over the head are kept also when they are out of view
        std::array<float, 3> sunShadowToLight{0.0f, 0.0f, 1.0f};
        U32 frameRetainedStampedGroupsCount = 0u;
        U64 frameRetainedStampedGroupsHash = 0u;
        bool observeFinalWorldGroups = false;
        FiredodoSelectedFinalWorldGroups finalGroups{};
        decltype(std::declval<decltype(snapshotGroups)>()->proof) snapshotGroupRoute = nullptr;
        LLViewerRegion* agentRegionNow = nullptr;
        bool rebuildPickablesThisFrame = false;
        float pickMaxDistSq = 9216.0f;
        std::size_t visiblePipelineDrawableCount = 0u;
        S32 totalObjs = 0;
        ClubClock::time_point tStep2bAvatarEnd{};
        ClubClock::time_point t2bOctCandEnd{};
        ClubClock::time_point t2bOctParEnd{};
        ClubClock::time_point t2bOctCommitEnd{};
        ClubClock::time_point tStep2bEnd{};
        bool usedRetainedStep2bOctBatch = false;
        bool allowRetainedStep2bOctBatch = false;
        U32 frameStep2bOctMissMask = 0u;
        bool canCaptureRetainedStep2bOctBatch = false;
        std::size_t renderMapDrawsEmitted = 0u;
        bool needFallbackGeometryHarvest = false;
        SceneWaterSkyLightsOutput waterSkyLightsOut{};
        U32 moveHandleTriangles = 0u;
        U32 rotateHandleTriangles = 0u;
        U32 scaleHandleTriangles = 0u;
        ClubClock::time_point tStep2cEnd{};
        FiredodoEepSkyParams frameEepSkyParams{};
        bool frameEepSkyParamsReady = false;
        std::array<float, 2> frameCloudScrollXY{0.0f, 0.0f};
        std::array<float, 2> frameStarBrightnessAndTime{0.0f, 0.0f};
        U32 frameProjShadowCount = 0u;
        decltype(waterSkyLightsOut.frameProjShadowVp) frameProjShadowVp{};
        decltype(waterSkyLightsOut.frameProjShadowSphere) frameProjShadowSphere{};
        SceneLocalProbesOutput localProbesOut{};
        U64 probeRegionHandle = 0u;
        std::shared_ptr<firedodo_native::CutoverProbeScene> probeScene{};
        U32 plannedMultiCount = 0u;
        bool traceGrassThisFrame = false;
        U64 grassAtlasKey = 0u;
        std::array<Fas20LegacyAlphaFaceTrace, 16> fas20LegacyAlphaFaces{};
        U32 fas20LegacyAlphaFaceCount = 0u;
        FiredodoWorldGroupPassProbe* groupPassProbe = nullptr;
        decltype(&sWorldGroupPassProbe->sample) groupPassSample = nullptr;
        firedodo_rigged_impostor::Observer* riggedImpostorProbe = nullptr;
        bool needEmittedRiggedOutlineSlices = false;
        U64 bindRetentionBytes = 0u;
        bool profileStep2aInputs = false;
        ClubClock::time_point tSubAfterProbes{};
        ClubClock::time_point tSubAfterWaterGlow{};
        ClubClock::time_point tSubBeforeRoster{};
        ClubClock::time_point tSubBeforeOwner{};
        ClubClock::time_point tSubAfterOwner{};
        ClubClock::time_point tSubRetValStart{};
        ClubClock::time_point tSubRetValEnd{};
        ClubClock::time_point tSubRetEmitStart{};
        ClubClock::time_point tSubRetEmitEnd{};
        ClubClock::time_point tSubStaticScanStart{};
        ClubClock::time_point tSubStaticScanEnd{};
        U32 frameMirrorCacheHits = 0u;
        U32 frameMirrorCacheMisses = 0u;
        U32 frameWorldMutSkipped = 0u;
        U32 frameRetainedGoalKept = 0u;
        U32 frameRetainedTexMatRefreshes = 0u;
        U32 frameRetainedFastEpochHits = 0u;
        ClubClock::time_point tOwnerHierarchy{};
        ClubClock::time_point tOwnerObjectList{};
        ClubClock::time_point tOwnerBridge{};
        ClubClock::time_point tOwnerEnd{};
        firedodo_d3d12_scene::ClubAttachmentOwnerProfile clubAttachmentOwners{};
        FiredodoWorldDrawInputProof* eepRouteProof = nullptr;
        U64 typedEepRevision = 0u;
        D3D12Step2aResolutionProfile step2aResolutionProfile{};
        D3D12Step2aResolutionProfile* activeStep2aProfile = nullptr;
        U32 frameRiggedUploadNew = 0u;
        U32 frameRiggedUploadGeom = 0u;
        U32 frameRiggedUploadBake = 0u;
        U32 frameDeferredBakeSlices = 0u;
        U32 frameRiggedUploadAsync = 0u;
        U64 dynamicSceneSerial = 0u;
        bool pbrRoleUvTrial = false;
        bool pbrOpaqueModelOrigin = false;
        bool pbrEmissiveRgbTrial = false;
        bool pbrAuthoredMaskTrial = false;
        U32 frameStep2bRiggedFastReplayMisses = 0u;
        RiggedBindMissHistory* bindMissHistory = nullptr;
        RiggedBindMissTotals bakeBindMisses{};
        RiggedBindPressureTotals bakeBindPressure{};
        bool sFrameHasAnyValidPrevBonePalette = false;
        std::size_t plannedDynVerts = 0u;
        std::size_t plannedDynIndices = 0u;
        U32 activeHarvestPassType = 0u;
        bool activeHarvestIsParticle = false;
        U32 activeHarvestParticleGroupId = 0u;
        std::uint64_t activeHarvestParticleSpatialGroupKey = 0u;
        bool activeHarvestDebugInvisibleRed = false;
        std::uint64_t lastAppendedStaticSliceKey = 0u;
        bool hideSelfHeadInMainView = false;
        FiredodoWorldDrawInputProof* drawInputProof = nullptr;
        ClubClock::time_point tStep2aStart{};
        std::optional<firedodo_d3d12_scene::Step2aAvatarSample> step2aAvatarSample{};
        firedodo_d3d12_scene::Step2aAvatarSample* avatarProfile = nullptr;
        U32 frameRetainedGroupHits = 0u;
        U32 frameRetainedDrawsEmitted = 0u;
        ClubClock::time_point tRetainedValidation{};
        bool validateRetainedGroups = false;
        ClubClock::time_point tLegacyMapScan{};
        std::size_t legacyMapEntries = 0u;
        std::size_t legacyMapRetainedEntries = 0u;
        ClubClock::time_point tRetainedEmit{};
        bool emitRetainedGroups = false;
        ClubClock::time_point tRetainedEmitEnd{};
        LLCullResult::WorldOpaqueInputRoute opaqueRoute{};
        bool profileWorldOpaqueInput = false;
        std::size_t worldOpaqueInputEntries = 0u;
        U64 worldOpaqueInputDigest = 14695981039346656037ULL;
        ClubClock::time_point tStep2aCandidates{};
        ClubClock::time_point tStep2aSorted{};
        ClubClock::time_point tStep2aResolved{};
        U64 curPickRegionHandle = 0u;
        U64 curPickVolEpoch = 0u;
        float pickCamDx = 0.0f;
        float pickCamDy = 0.0f;
        float pickCamDz = 0.0f;
        float pickCamMoveSq = 0.0f;
        ClubClock::time_point tStep2aEnd{};
        ClubClock::time_point tRiggedMapEnd{};
        U32 curLive3DAvatarCount = 0u;
        U32 frameNormalImpostors = 0u;
        ClubAvatarLoopProfile clubAvatarLoop{};
        ClubClock::time_point tCrowdLoop{};
        ClubClock::time_point tCrowdLoopEnd{};
        FiredodoFailedGltfGroupsProbe* failedGltfGroupsProbe = nullptr;
        std::optional<std::ostringstream> pbrTrace{};
        std::optional<std::size_t> tracedPbrDrawIndex{};

        U32 ensureSoftParticleFallbackSlot() noexcept { return texResolverPtr->ensureSoftParticleFallbackSlot(); }
        U32 computeScreenCoverageGoalDim(float distSq, float worldRadius, U32 maxCapDim, bool isMaskOrFoliage = false, bool useActiveFlag = true, U32 knownPoolIdx = firedodo_d3d12_cutover::kDirectNativeWorldTexSlotCount, U32 residentExtent = 0u) noexcept { return texResolverPtr->computeScreenCoverageGoalDim(distSq, worldRadius, maxCapDim, isMaskOrFoliage, useActiveFlag, knownPoolIdx, residentExtent); }
        static U32 nativePbrTextureGoalDim(bool highDetail) noexcept { return SceneWorldTexResolver::nativePbrTextureGoalDim(highDetail); }
        static U32 nativePbrTextureEffectiveGoalDim(LLViewerTexture* tex, U32 baseGoalDim) noexcept { return SceneWorldTexResolver::nativePbrTextureEffectiveGoalDim(tex, baseGoalDim); }
        bool isSelectedWorldMedia(const LLViewerTexture* tex) noexcept { return texResolverPtr->isSelectedWorldMedia(tex); }
        bool cachedWorldTextureSlotMatchesKey(U32 slot, U64 expectedKey, bool isNormalRole = false) noexcept { return texResolverPtr->cachedWorldTextureSlotMatchesKey(slot, expectedKey, isNormalRole); }
        static void touchWorldTextureSlotForKey(U32, U64) noexcept {}
        U32 lookupKnownResidentTexExtent(const LLViewerTexture* tex, U32 knownSlot = 0u, bool isNormalRole = false) noexcept { return texResolverPtr->lookupKnownResidentTexExtent(tex, knownSlot, isNormalRole); }
        void refreshWorldTextureStats(LLViewerTexture* tex, float minDesiredVsize, U32 knownSlot = 0u, bool isNormalRole = false) noexcept { texResolverPtr->refreshWorldTextureStats(tex, minDesiredVsize, knownSlot, isNormalRole); }
        void refreshReplayedWorldTextureStats(LLViewerTexture* tex, float minDesiredVsize, U32 knownSlot = 0u, bool isNormalRole = false) noexcept { texResolverPtr->refreshReplayedWorldTextureStats(tex, minDesiredVsize, knownSlot, isNormalRole); }
        void markAndBoostVisibleAlphaOrMaskTex(LLViewerTexture* tex, U64 explicitKey = 0u, U32 knownSlot = 0u) noexcept { texResolverPtr->markAndBoostVisibleAlphaOrMaskTex(tex, explicitKey, knownSlot); }
        U32 resolveWorldTextureSrvSlot(LLViewerTexture* tex, U32 fallbackSlot, bool isPriorityAvatarTex = false, U32 qualityGoalDim = 0u, bool isGltfNormal = false, bool requiresAlphaChannel = false) { return texResolverPtr->resolveWorldTextureSrvSlot(tex, fallbackSlot, isPriorityAvatarTex, qualityGoalDim, isGltfNormal, requiresAlphaChannel); }
        static bool texSlotIsMaskedByKey(U32 srvSlot, U64 expectedKey) noexcept { return SceneWorldTexResolver::texSlotIsMaskedByKey(srvSlot, expectedKey); }
        static bool texSlotIsFullyTransparentByKey(U32 srvSlot, U64 expectedKey) noexcept { return SceneWorldTexResolver::texSlotIsFullyTransparentByKey(srvSlot, expectedKey); }
        static bool texSlotHasAlphaChannelByKey(U32 srvSlot, U64 expectedKey, const LLViewerTexture* optTex = nullptr) noexcept { return SceneWorldTexResolver::texSlotHasAlphaChannelByKey(srvSlot, expectedKey, optTex); }
        static bool texSlotIsVerifiedOpaqueBc1ByKey(U32 srvSlot, U64 expectedKey, const LLViewerTexture* optTex = nullptr, bool versionInUseIsEnough = false) noexcept { return SceneWorldTexResolver::texSlotIsVerifiedOpaqueBc1ByKey(srvSlot, expectedKey, optTex, versionInUseIsEnough); }
        static bool alphaDrawIsSolidByKey(U32 kind, float cutoff, U32 srvSlot, U64 expectedKey, const LLViewerTexture* tex) noexcept { return kind != 0u && SceneWorldTexResolver::alphaDrawIsSolidByKey(kind, cutoff, srvSlot, expectedKey, tex); }
        bool texSlotIsMasked(U32 srvSlot) { return texResolverPtr->texSlotIsMasked(srvSlot); }
        bool texSlotIsFullyTransparent(U32 srvSlot) { return texResolverPtr->texSlotIsFullyTransparent(srvSlot); }
        bool texSlotHasAlphaChannel(U32 srvSlot, const LLViewerTexture* optTex = nullptr) { return texResolverPtr->texSlotHasAlphaChannel(srvSlot, optTex); }
        bool alphaDrawIsSolid(U32 kind, float cutoff, U32 srvSlot, const LLViewerTexture* tex) { return kind != 0u && texResolverPtr->alphaDrawIsSolid(kind, cutoff, srvSlot, tex); }
        static bool isBuiltInInvisibleTexture(const LLViewerTexture* tex) noexcept { return SceneWorldTexResolver::isBuiltInInvisibleTexture(tex); }
        using SnapshotDrawRangePtr = decltype(&snapshotDrawProof->ranges[0]);
        ClubClock::time_point clubNow();
        ClubClock::time_point step2aInputsNow();
        ClubClock::time_point subPhaseNow();
        bool isBakeVbRangeEmitted(const LLVertexBuffer* vbPtr, U32 vStart, U32 vEnd) noexcept;
        void noteBakeVbRangeEmitted(const LLVertexBuffer* vbPtr, U32 vStart, U32 vEnd);
        void resolveAvatarPelvisAndRootWorld(
            LLVOAvatar* av,
            std::array<float, 3>& outPelvisWorld,
            bool& outHasPelvis,
            std::array<float, 3>& outRootWorld,
            bool& outHasRoot) noexcept;
        void noteRiggedSliceVboSerial(std::uint64_t vboSer, std::uint64_t sliceKey) noexcept;
        void noteRiggedSliceOwner(U32 ownerAvLocalId, std::uint64_t sliceKey, D3D12CachedRiggedSlice& slice) noexcept;
        void bumpRiggedSliceEraseEpoch() noexcept;
        void invalidateDrawableStampForObjKey64(std::uint64_t objKey64) noexcept;
        void releaseRiggedSliceHeapBytes(D3D12CachedRiggedSlice& r) noexcept;
        void invalidateRiggedObjectFacesForVbo(std::uint64_t vboSerial);
        std::uint64_t lookupMemoizedGltfMatHash(const LLGLTFMaterial* gm) noexcept;
        void retireInvalidatedRiggedVboSerials(const std::vector<PendingInvalidatedVboSerial>& invList) noexcept;
        bool allocStaticArenaRawSpan(
            const D3D12NativeSceneVertex* srcVerts,
            U32 wantVerts,
            const U32* srcIndices,
            U32 wantIndices,
            S32& outBaseVert,
            U32& outFirstIdx);
        bool allocStaticArenaIndexOnlySpan(
            const U32* srcIndices,
            U32 wantIndices,
            U32& outFirstIdx);
        void tryAttachRiggedShadowLodSpan(D3D12CachedRiggedSlice& rSlice, U32 idxLimit = 0u) noexcept;
        void populateRiggedDrawMetadata(
            D3D12NativeMeshDrawItem& draw,
            const LLVOAvatar* av,
            U32 fallbackAvId = 0u,
            bool setRiggedMatFlag = true) noexcept;
        bool canAdmitSliceToStaticArena(const StaticVboSlice& s) noexcept;
        bool markVbRangeHidden(const LLVertexBuffer* vb, U32 vStart, U32 vEnd);
        bool isVertexHidden(const LLVertexBuffer* vb, U32 vIdx);
        float computeDrawInfoCamDistSqAndRadius(
            const LLDrawInfo* info,
            const std::array<float, 3>& camOrigin,
            float& outWorldRadius,
            const FastDrawInfoSliceDesc** outFastDesc = nullptr);
        float computeDrawInfoCamDistSq(const LLDrawInfo* info, const std::array<float, 3>& camOrigin);
        bool staticArenaDescIsLive(const FastDrawInfoSliceDesc* desc) noexcept;
        void noteRiggedBindArenaSliceDead(
            D3D12CachedRiggedSlice& deadSlice, U32 retiredAtFrame, bool deferSpanCleanup = false) noexcept;
        bool releaseSlicePersistentSkinnedSlot(D3D12CachedRiggedSlice& rSlice, U32 retiredAtFrame) noexcept;
        bool hasRecentImpostorBindBake(const D3D12CachedRiggedSlice& slice) noexcept;
        void rememberBindRetirement(
            U64 key, const D3D12CachedRiggedSlice& slice, RiggedBindMiss reason,
            RiggedBindPressure pressure = RiggedBindPressure::None) noexcept;
        RiggedBindMiss unleasedBindReason(const D3D12CachedRiggedSlice& slice) noexcept;
        void evictIdleRiggedSlicesForArenaSpace(
                const D3D12CachedRiggedSlice* protectedSlice,
                RiggedBindPressure pressure,
                U32 targetFreeBindVerts = 0u,
                U32 targetFreeBindIndices = 0u,
                U32 targetFreeSkinnedVerts = 0u) noexcept;
        bool ensureSlicePersistentSkinnedSlot(D3D12CachedRiggedSlice& rSlice, U32 wantVerts) noexcept;
        bool canAdmitRiggedSliceUpload(
            const LLVOAvatar* avatar,
            U32 wantVerts,
            U32 wantIndices) noexcept;
        // Round 28: the three arena spans of a slice this size are free now, without evicting.
        bool canPlaceRiggedSliceWithoutEviction(U32 wantVerts, U32 wantIndices, bool self) noexcept; // Round 38: self
        bool canPlaceRiggedSliceForSyncPack(
            const D3D12CachedRiggedSlice* protectedSlice,
            U32 wantVerts,
            U32 wantIndices,
            bool isSelf,
            U32 syncOwnerId) noexcept; // Round 50: arena capacity pre-check before synchronous CPU pack
        bool canAdmitRiggedBatchCommit(
            const LLVOAvatar* avatar,
            U32 totalBatchVerts,
            U32 totalBatchIndices,
            U32 extraPlannedVerts = 0u,
            U32 extraPlannedIndices = 0u,
            U64 extraPlannedBytes = 0u) noexcept;
        void stageAsyncPackedRiggedSliceToDelta(
            D3D12CachedRiggedSlice& rSlice,
            const firedodo_rigged_async_pack::PackedRiggedSliceResult& packed,
            U32& outPreStagedVerts,
            U32& outPreStagedIndices,
            U32& outPreStagedVertOff,
            U32& outPreStagedIdxOff) noexcept;
        bool ensureSliceInRiggedBindArena(
            D3D12CachedRiggedSlice& rSlice,
            U64 key,
            const LLVOAvatar* avatar,
            U32 preStagedVerts = 0u,
            U32 preStagedIndices = 0u,
            U32 preStagedVertOff = 0u,
            U32 preStagedIdxOff = 0u);
        std::uint64_t makeSkinPaletteHistoryKey(
            const LLVOAvatar* avatarPtr,
            U64 skinKey,
            U64 skinHash,
            U32 jointCount) noexcept;
        void seedSkinPaletteHistoryBoundsMainThread(
            FrameAvatarSkinPaletteEntry& entry,
            const LLVOAvatar* avatarPtr);
        bool tryReuseUnchangedThrottledSkinPaletteMainThread(
            FrameAvatarSkinPaletteEntry& entry,
            LLVOAvatar* avatarPtr);
        void computeSkinPalettePoseAndBoundsWorkerSafe(
            FrameAvatarSkinPaletteEntry& entry,
            LLVOAvatar* avatarPtr) noexcept;
        void finalizeSkinPaletteHistoryMainThread(
            FrameAvatarSkinPaletteEntry& entry);
        FrameAvatarSkinPaletteEntry* resolveFrameAvatarSkinPalette(
            LLVOAvatar* avatarPtr,
            const LLMeshSkinInfo* skinInfoPtr);
        U32 emitOrReuseBonePalette(
            FrameAvatarSkinPaletteEntry* cachedPalEntry,
            const LLMatrix4a* skinPalettePtr,
            U32 paletteJointCount,
            const LLVOAvatar* avatarPtr,
            const LLMeshSkinInfo* skinInfoPtr,
            U64 skinHash,
            U32 fallbackObjId,
            std::uint64_t palettePoseHash,
            bool& outHasValidPrev);
        U32 dispatchOrReuseGpuSkinnedSlice(
            D3D12CachedRiggedSlice& rSlice,
            U32 sliceVertCount,
            bool allowPoseRefreshThisFrame,
            bool allowPrevVelocityPalette,
            std::uint64_t skinPaletteHash,
            std::uint64_t fullPalettePoseHash,
            FrameAvatarSkinPaletteEntry* cachedAvatarPaletteEntry,
            const LLMatrix4a* skinPalettePtr,
            U32 skinPaletteCount,
            const LLVOAvatar* resolvedAvatar,
            const LLMeshSkinInfo* skinInfoPtr,
            U64 curSkinHash,
            U32 localObjId);
        std::uint64_t hashFloat32Bits(std::uint64_t h, float val) noexcept;
        std::uint64_t computeFastDrawMatStateHashWithCache(
            const LLDrawInfo* di,
            DirectMatHashSlot* cacheSlots,
            std::size_t cacheMask) noexcept;
        std::uint64_t computeFastDrawMatStateHash(const LLDrawInfo* di) noexcept;
        void markVbRangeGlow(const LLVertexBuffer* vb, U32 vStart, U32 vEnd);
        bool doesVbRangeHaveGlow(const LLVertexBuffer* vb, U32 vStart, U32 vEnd);
        SnapshotDrawRangePtr noteSnapshotDrawRange(SnapshotDrawInput input, std::size_t size);
        LLCullResult::WorldAlphaGroups readSnapshotOrAmbientAlpha(WorldAlphaKind kind, SnapshotDrawInput input);
        U32 countAvatarReadyTexturesForCrowd(LLVOAvatar* avp, firedodo_d3d12_scene::Step2aAvatarSample* profile = nullptr) noexcept;
        bool readWorldOpaqueInputRoute();
        std::uint64_t computeDrawableVboStampHash(LLDrawable* d, S32 nFaces, LLPCode dPcode) noexcept;
        void populateFastRiggedFaceTemplate(
            CachedRiggedObjFaceDesc& fd,
            std::size_t drawsBeforeFace,
            const LLFetchedGLTFMaterial* liveGltfMat,
            LLViewerTexture* liveFaceTex,
            LLViewerTexture* liveNormMap,
            LLViewerTexture* liveSpecMap,
            const LLMeshSkinInfo* liveSkinInfo,
            LLVertexBuffer* faceVb,
            U32 faceVStart,
            U32 faceVEnd,
            bool faceIntentionallyHidden = false) noexcept;
        CachedRiggedLiveFaceStamp captureLiveRiggedFaceStamp(
            LLViewerObject* obj,
            LLVOVolume* vovol,
            LLFace* rf,
            S32 fi,
            U8 numTes,
            bool queryVboSerial,
            bool& outCacheable) noexcept;
        bool validateLiveRiggedObjectRecord(
            CachedRiggedObjReplayRecord& rec,
            LLViewerObject* obj,
            LLVOVolume* vovol,
            LLDrawable* drawable,
            LLVOAvatar* effRigAv,
            S32 numFaces) noexcept;
        struct DeferredPartialRiggedVbMark
        {
            LLVertexBuffer* vb = nullptr;
            U32 vStart = 0u;
            U32 vEnd = 0u;
        };
        bool tryReplayCachedRiggedObjectRecord(
            CachedRiggedObjReplayRecord& rec,
            LLViewerObject* obj,
            LLVOVolume* vovol,
            LLDrawable* drawable,
            LLVOAvatar* effRigAv,
            U32 objLocalId,
            std::uint64_t objKey64,
            float objDistSq,
            bool pollRiggedStampThisFrame,
            std::vector<std::uint8_t>* outHandledFaceFlags = nullptr,
            std::vector<DeferredPartialRiggedVbMark>* outDeferredPartialVbMarks = nullptr,
            bool* outPartialReplayActive = nullptr);
        void harvestUnrenderedDrawableFaces(LLViewerObject* obj, LLVOAvatar* explicitRigAv = nullptr, float precomputedObjDistSq = -1.0f);
        ClubClock::time_point step2bOctClockNow() noexcept;
        void sanitizeAndPadSceneDrawCullBounds(D3D12NativeMeshDrawItem& d, bool isFoliageCard) noexcept;
        void pushMergedDraw(
        const D3D12NativeMeshDrawItem& srcDraw,
        std::uint64_t velocityKey = 0u,
        bool isFoliageCard = false,
        bool alreadySanitized = false);
        void unionRiggedEnvelopePoint(
        float px, float py, float pz,
        float refCx, float refCy, float refCz,
        float maxDistSq,
        float padXY, float padZ,
        float& minWx, float& minWy, float& minWz,
        float& maxWx, float& maxWy, float& maxWz) noexcept;
        bool finalizeConservativeRiggedAabb(
        float minWx, float minWy, float minWz,
        float maxWx, float maxWy, float maxWz,
        std::array<float, 3>& outCenter,
        std::array<float, 3>& outHalfExtents) noexcept;
        U64 computeRiggedSliceVecBytes(const D3D12CachedRiggedSlice& r) noexcept;
        void syncRiggedSliceHeapBytes(D3D12CachedRiggedSlice& r) noexcept;
        void queryVboSerialAndEpochCached(const LLVertexBuffer* vb, uint64_t& outSerial, uint32_t& outEpoch) noexcept;
        void markObjKey64Rendered(std::uint64_t key64);
        bool isObjKey64Rendered(std::uint64_t key64);
        std::uint64_t hashExactVbRange(const LLVertexBuffer* vb, U32 vStart, U32 vEnd) noexcept;
        RenderedPbrWorldBox computeWorldBoxFromLocalExtents(
        const std::array<float, 3>& lMin,
        const std::array<float, 3>& lMax,
        const F32* mm);
        std::uint64_t computeDrawCallKey(
        const LLVertexBuffer* vb,
        U32 vStart,
        U32 vEnd,
        U32 iOffset,
        U32 iCount,
        bool isRigged,
        const void* avatarPtr,
        const void* modelMatPtr);
        void markVbRangeRendered(const LLVertexBuffer* vb, U32 vStart, U32 vEnd, std::uint64_t sliceKey = 0u);
        bool isVbRangeRendered(const LLVertexBuffer* vb, U32 vStart, U32 vEnd = 0u);
        bool doesVbRangeOverlapHidden(const LLVertexBuffer* vb, U32 vStart, U32 vEnd);
        std::uint64_t findExactRenderedVbSliceKey(const LLVertexBuffer* vb, U32 vStart, U32 vEnd);
        std::uint64_t computeStaticVboSliceKey(
        const LLVertexBuffer* vb,
        uint64_t vboSerial,
        uint32_t vboEpoch,
        U32 vStart,
        U32 vCount,
        U32 iOffset,
        U32 iCount,
        U32 mapTexListCount,
        std::uint64_t uvXformHash = 0u,
        U32 materialVariantSalt = 0u);
        bool isSelfDrawInfoHiddenInMouselook(const LLDrawInfo* info, U32 callerObjLocalId) noexcept;
        void tryPushPickableObjectRecord(const LLViewerObject* vobj) noexcept;
        LLViewerObject* resolveStep2bCachedObj(CachedStep2bCandidate& ce) noexcept;

        void clearDrawableStampCache() noexcept;
        U64 computeStaticSliceVecBytes(const StaticVboSlice& s) noexcept;
        void syncStaticSliceHeapBytes(StaticVboSlice& s) noexcept;
        void releaseStaticSliceHeapBytes(StaticVboSlice& s) noexcept;
        void clearMultiLodCachesAndRegistry() noexcept;
        void retireStaticArenaRawSpan(S32 baseVert, U32 vertCount, U32 firstIdx, U32 idxCount, U32 retiredAtFrame) noexcept;
        void retainSliceBuffersIfQueuedThisFrame(StaticVboSlice& s);
        void queueDirectDynamicPackJob(
            StaticVboSlice& ownerSlice,
            const D3D12NativeSceneVertex* srcVerts,
            U32 vertCount,
            U32 dstBaseVert,
            const U32* srcIndices,
            U32 idxCount,
            U32 dstFirstIdx);
        void flushPendingDynamicPackJobs();
        void markObjRendered(const LLViewerObject* obj);
        bool isObjRendered(const LLViewerObject* obj);
        void noteStaticArenaSliceDead(StaticVboSlice& deadSlice) noexcept;
        void onEvictingStaticSlice(const StaticVboSlice& deadSlice, bool rebuildColdEvictedVbo) noexcept;
        bool ensureSliceInStaticArena(StaticVboSlice& slice);
        std::array<float, 3> resolveCachedSliceHalfExtents(D3D12CachedStaticVboSlice& slice, const F32* modelMat);
        std::array<float, 3> resolveCachedSubBatchHalfExtents(D3D12CachedStaticSubBatch& sb, const F32* modelMat);
        bool replayCachedObjectSlices(
            U32 targetObjId,
            std::uint64_t targetObjKey64,
            const LLMatrix4* currentModelMat,
            const std::vector<std::uint64_t>* prefoundSliceKeys = nullptr,
            const LLUUID* expectedObjUuid = nullptr,
            bool isAttachmentReplay = false,
            bool isDynamicMovingReplay = false);
        void appendDrawInfoBatchImpl(
            LLDrawInfo* info,
            bool isRiggedPass,
            U32 drawMode,
            LLViewerTexture* overrideTex,
            const LLColor4* fallbackFaceColor,
            U32 poolType,
            U32 callerObjLocalId,
            float precomputedDistSq,
            U32 passType,
            bool cacheOnly,
            const std::array<float, 4>& pbrEmissiveRgb);
        void appendDrawInfoBatch(LLDrawInfo* info, bool isRiggedPass, U32 drawMode = 0u,
            LLViewerTexture* overrideTex = nullptr, const LLColor4* fallbackFaceColor = nullptr,
            U32 poolType = 0u, U32 callerObjLocalId = 0u, float precomputedDistSq = -1.0f,
            U32 passType = 0u, bool cacheOnly = false);
        void maintainArenasAndResetOnRegionChange();
        void pruneStaticAndRiggedSliceCaches();
        bool record() noexcept;
        void runStep2aStaticAndRiggedMaps();
        void runAvatarMeshAndCrowdLoop();
        bool tryHarvestOrScheduleAnimatedAvatarProxy(
            FrameAvatarDecisionEntry& dec,
            const AvatarAttachmentRange& attachments,
            U32& proxyCapturesThisFrame,
            U32& frameProxyDraws,
            U32& frameProxyVerts,
            U32& frameProxyTris);
        void maintainAnimatedAvatarProxyManagerBeginFrame();
        void maintainAnimatedAvatarProxyManagerEndFrame(
            U32 frameProxyDraws,
            U32 frameProxyVerts,
            U32 frameProxyTris);
        void runStep2bVolumes();
        void runMirrorsAndOutlines();
    };
} // namespace firedodo_d3d12_scene
