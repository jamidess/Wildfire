// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_pass_common_internal.h
 * @brief Shared scene-pass types, stateless helpers, and callback bridge for M4b.
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_cutover_probe.h"
#include "firedodo_d3d12_scene_material_and_trace_internal.h"
#include "firedodo_d3d12_scene_rigged_helpers_internal.h"
#include "llviewerobject.h"
#include "llviewertexture.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class LLFace;
class LLMeshSkinInfo;
class LLSpatialBridge;
class LLVertexBuffer;
class LLViewerJointAttachment;

namespace firedodo_d3d12_scene
{
    using ClubClock = std::chrono::steady_clock;

    struct ClubAttachmentOwnerProfile
    {
        U32 rootsRebuilt = 0;
        U32 rootsReused = 0;
        U32 hierarchyObjectsRebuilt = 0;
        U32 hierarchyObjectsReused = 0;
    };

    struct ClubOwnerFaceValidationProfile
    {
        bool useStamp = false;
        bool reusedTable = false;
        U32 checkedFaces = 0u;
        U32 skippedFaces = 0u;
        U32 stampMisses = 0u;
        U32 faceMismatches = 0u;
        U32 stampFallbacks = 0u;
    };

    struct D3D12PreunpackedRiggedWeight
    {
        std::uint8_t idx[4]{0u, 0u, 0u, 0u};
        float weight[4]{1.0f, 0.0f, 0.0f, 0.0f};
        std::uint8_t activeCount = 1u;
    };

    struct D3D12RiggedJointBindAabb
    {
        std::uint8_t jointIdx = 0u;
        std::array<float, 3> minP{0.0f, 0.0f, 0.0f};
        std::array<float, 3> maxP{0.0f, 0.0f, 0.0f};
    };

    struct D3D12RiggedSubBatch
    {
        U32 texIndex = 0u;
        U32 firstIndexInSlice = 0u;
        U32 indexCount = 0u;
        U32 cachedTexSlot = 0u;
        U64 cachedTexKey = 0u;
    };

    struct D3D12CachedRiggedSlice
    {
        const void* mappedVertsPtr = nullptr;
        const void* mappedIdxPtr = nullptr;
        uint64_t vboSerial = 0u;
        uint32_t vboEpoch = 0u;
        U64 cachedSkinHash = 0u;
        U64 cachedPrimaryTexKey = 0u;
        const LLMeshSkinInfo* cachedSkinInfo = nullptr;
        std::uint64_t contentHash = 0u;
        std::uint64_t hiddenVertsHash = 0u;
        std::uint64_t uvXformHash = 0u;
        std::uint64_t skinPaletteHash = 0u;
        std::uint64_t riggedArenaGeneration = 0u;
        std::uint64_t skinnedArenaGeneration = 0u;
        std::uint64_t lastGpuSkinnedPoseHash = 0u;
        PbrRoleUvBasis cachedPbrRoleUvBasis{};
        U32 vStart = 0u;
        U32 vCount = 0u; // packed vertices; the vertex buffer range when genLodLevel is 0
        U32 iOffset = 0u;
        U32 iCount = 0u; // vertex buffer index range
        // Round 28: generated level packed into the bind arena (0 = the source mesh). A generated
        // level packs a subset of the vertex buffer range; sourceVCount keeps the range size.
        std::uint8_t genLodLevel = 0u;
        bool isAlphaOrMaskSlice = false;
        U32 sourceVCount = 0u;
        std::uint64_t genLodKey = 0u;
        // Round 28: the harvest could not move the slice to its avatar's level (switch deferred,
        // no key, or the levels could not be requested). Until this frame the fast replays draw
        // the packed level instead of sending the slice back to the harvest.
        U32 genLodRetryFrame = 0u;
        U32 emittedIndexCount = 0u;
        U32 riggedArenaBaseVert = 0u;
        U32 riggedArenaFirstIdx = 0u;
        // Paket C (ARCH C4 + Gap G11): coarser Generated LOD indices remapped into L0's skinned vertex space.
        U32 riggedShadowFirstIdx = 0u;
        U32 riggedShadowIdxCount = 0u;
        bool riggedShadowLodTried = false;
        U32 persistentSkinnedBaseVert = 0u;
        U32 persistentSkinnedVertCount = 0u;
        U32 skinPaletteCount = 0u;
        U32 lastSkinFrame = 0u;
        U32 lastGpuSkinnedFrame = 0u;
        U32 lastUsedFrame = 0u;
        U32 lastLive3DFrame = 0u;
        U32 lastImpostorBindBakeFrame = 0u;
        U64 impostorBindOwnerUuidLo = 0u;
        U64 impostorBindOwnerUuidHi = 0u;
        LLUUID bindDiagnosticOwner;
        bool bindTextureWaitObserved = false;
        U32 lastEmittedFrame = 0u;
        U64 lastDynamicSceneSerial = 0u;
        U32 emittedBaseVert = 0u;
        U32 emittedFirstIdx = 0u;
        U32 emittedSkinnedBaseVert = 0u;
        bool usePreviousSkinnedPosition = false;
        bool vertexAlphaFlag = false;
        bool hasMapTexIndexFlag = false;
        bool hasValidBounds = false;
        bool isSelfOwner = false;
        bool registeredOwnerTracked = false;
        bool usedUnreadyTexFallback = false;
        bool isClassicPolyMesh = false;
        U32 ownerAvatarLocalId = 0u;
        std::uint8_t maxVertAlpha = 255u;
        U32 cachedTexSlot = 0u;
        U32 cachedNormalTexSlot = 0u;
        U32 cachedOrmTexSlot = 0u;
        U32 cachedEmissiveTexSlot = 0u;
        U32 cachedMaterialFlags = 0u;
        U32 lastSecondaryPollCommitSerial = 0xFFFFFFFFu;
        U32 nextSecondaryPollFrame = 0u;
        float geomMaxHalfExtent = 0.0f;
        std::uint64_t lastVerifiedFullPalHash = 0u;
        U64 accountedHeapBytes = 0u;
        U64 accountedStagingHeapBytes = 0u;
        std::array<float, 3> localBindMin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localBindMax{0.0f, 0.0f, 0.0f};
        std::array<float, 3> worldCenter{0.0f, 0.0f, 0.0f};
        std::array<float, 3> worldHalfExtents{1.0f, 1.0f, 1.2f};
        std::vector<::FiredodoSwapRiggedBindVertex64> bindVerts;
        std::vector<D3D12RiggedJointBindAabb> jointBindBoxes;
        std::vector<D3D12RiggedSubBatch> subBatches;
        std::vector<firedodo_d3d12_cutover::D3D12NativeSceneVertex> skinnedVerts;
        std::vector<D3D12PreunpackedRiggedWeight> unpackedWeights;
        std::vector<U32> localIndices;
    };

    // Round 28: size of the vertex buffer range a rigged slice was packed from.
    inline U32 riggedSliceSourceVertexCount(const D3D12CachedRiggedSlice& slice) noexcept
    {
        return slice.genLodLevel != 0u ? slice.sourceVCount : slice.vCount;
    }

    // Round 28: frames between harvest attempts at a level change that could not happen.
    inline constexpr U32 kGenLodRetryFrames = 8u;

    inline void deferRiggedSliceGenLodRetry(D3D12CachedRiggedSlice& slice, U32 frame) noexcept
    {
        slice.genLodRetryFrame = frame + kGenLodRetryFrames;
    }

    inline bool riggedSliceGenLodRetryDue(const D3D12CachedRiggedSlice& slice, U32 frame) noexcept
    {
        return static_cast<std::int32_t>(frame - slice.genLodRetryFrame) >= 0;
    }

    struct Step2aAvatarSample
    {
        U32 viewerFrame = 0;
        double candidateCollectionMs = 0.0;
        ClubClock::duration avatarDecisionTime{};
        ClubClock::duration rosterTime{};
        ClubClock::duration rankTime{};
        ClubClock::duration budgetTime{};
        ClubClock::duration policyTime{};
        ClubClock::duration schedulingTime{};
        ClubClock::duration wakeTime{};
        ClubClock::duration replayResetTime{};
        ClubClock::duration rosterRezTime{};
        ClubClock::duration riggedEstimateTime{};
        ClubClock::duration appearanceRefreshTime{};
        ClubClock::duration policyRezTime{};
        ClubClock::duration bakeProjectionTime{};
        ClubClock::duration textureReadyTime{};
        U32 characterVisits = 0;
        U32 avatarDecisions = 0;
        U32 rankedAvatars = 0;
        U32 rosterRezQueries = 0;
        U32 budgetRankVisits = 0;
        U32 riggedEstimates = 0;
        U32 riggedEstimateObjects = 0;
        U32 riggedEstimateFaces = 0;
        U32 policyAvatars = 0;
        U32 appearanceRefreshes = 0;
        U32 appearanceReuses = 0;
        U32 jellyAppearances = 0;
        U32 appearanceObjects = 0;
        U32 appearanceFaces = 0;
        U32 policyRezQueries = 0;
        U32 bakeProjections = 0;
        U32 bakePriorityChecks = 0;
        U32 textureReadyScans = 0;
        U32 textureReadyObjects = 0;
        U32 textureReadyTEs = 0;
        U32 near3DSelections = 0;
        U32 suppressions = 0;
        U32 bakesScheduled = 0;
        U32 avatarWakes = 0;
        U32 urgentWakes = 0;
        U32 completeImpostorBillboards = 0;
    };

    struct AttachmentBranchCheckFace
    {
        const LLFace* face = nullptr;
        const LLVertexBuffer* vb = nullptr;
    };
    struct AttachmentBranchCheckNode
    {
        const LLViewerObject* object = nullptr;
        const LLDrawable* drawable = nullptr;
        const LLDrawable* drawableParent = nullptr;
        const LLSpatialBridge* spatialBridge = nullptr;
        const LLDrawable* sbParent = nullptr;
        const LLDrawable* sbDrawable = nullptr;
        const LLDrawable* sbDrawableParent = nullptr;
        const LLDrawable* selfSbDrawable = nullptr;
        const LLDrawable* selfSbDrawableParent = nullptr;
        U64 faceBindingStamp = 0u;
        U32 localId = 0u;
        S32 numFaces = 0;
        std::uint32_t numChildren = 0u;
        std::uint32_t faceOffset = 0u;
        std::uint8_t flags = 0u; // bit0: deadOrHud, bit1: drawableAlive, bit2: isSelfBridge
    };
    struct AttachmentBranchNode
    {
        LLViewerObject* object = nullptr;
        std::size_t end = 0u;
        std::size_t objPtrHash = 0u;
        std::uint64_t uuidLo = 0u;
        std::uint64_t uuidHi = 0u;
        std::size_t uuidHash = 0u;
        std::size_t localIdHash = 0u;
        U32 cachedLocalId = 0u;
    };
    struct AttachmentBranch
    {
        LLUUID rootId;
        U32 lastSeenFrame = 0u;
        U32 lastVisitedCount = 0u;
        bool checkValid = false;
        std::vector<AttachmentBranchNode> nodes;
        std::vector<AttachmentBranchCheckNode> checkNodes;
        std::vector<AttachmentBranchCheckFace> checkFaces;
    };
    struct AvatarAttachmentRange
    {
        std::size_t firstPoint = 0u;
        std::size_t pointCount = 0u;
        std::size_t rootCount = 0u;
    };
    struct Step2aCpuScope
    {
        using Clock = std::chrono::steady_clock;
        double* elapsed;
        Clock::time_point start;
        explicit Step2aCpuScope(double* output) noexcept
            : elapsed(output), start(output ? Clock::now() : Clock::time_point{})
        {
        }
        ~Step2aCpuScope()
        {
            if (elapsed) *elapsed += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        }
    };
    inline constexpr std::size_t kMaxDirectNativeSceneVertices = 2621440u;
    inline constexpr std::size_t kMaxDirectNativeSceneIndices = 10485760u;
    inline constexpr std::size_t kMaxDirectNativeSceneDraws = 36864u;

    struct CachedManualProbeEntry
    {
        LLUUID objectId;
        U32 localId = 0u;
        bool isBox = false;
        bool isMirror = false;
        float ambiance = 0.0f;
    };

    struct CachedStep2bCandidate
    {
        LLUUID objectId;
        U32 localId = 0u;
        LLPCode pcode = 0;
        S32 hintListIdx = -1;
        const LLViewerObject* hintPtr = nullptr;
        const LLDrawable* cachedDrawable = nullptr;
        const LLSpatialGroup* cachedSg = nullptr;
        const LLViewerRegion* cachedRegion = nullptr;
        U32 cachedDrawableState = 0u;
        float cachedPos[3]{0.0f, 0.0f, 0.0f};
        float cachedExtMin[3]{0.0f, 0.0f, 0.0f};
        float cachedExtMax[3]{0.0f, 0.0f, 0.0f};
        float cachedBaseRad = 16.0f;
        bool cachedHasSpatialExtents = false;
        bool cachedMetaValid = false;
    };

    struct ActiveRegionWaterSpan
    {
        float origX = 0.0f;
        float origY = 0.0f;
        float width = 256.0f;
        float waterH = 20.0f;
    };

    struct LocalProbeCandidate
    {
        float sortDist = 0.0f;
        float centerDist = 0.0f;
        U32 localId = 0u;
        std::array<float, 4> posAndRadius{};
        std::array<float, 4> extentsAndAmbiance{};
        std::uint64_t probeKey = 0u;
        std::array<float, 3> worldOrigin{};
        float nearClip = 0.1f;
        float farClip = 64.0f;
        float ambianceRaw = 0.0f;
        bool isThinMirrorCandidate = false;
        bool isCoplanarThinMirror = false;
        std::array<float, 3> mirrorNormal{0.0f, 0.0f, 1.0f};
        std::array<float, 3> mirrorOrigin{0.0f, 0.0f, 0.0f};
        std::array<float, 4> invQuat{0.0f, 0.0f, 0.0f, 1.0f};
    };

    struct PlannedMultiProbeSlot
    {
        bool valid = false;
        std::uint64_t probeKey = 0u;
        std::array<float, 3> originWorld{};
        std::array<float, 4> posAndRadius{};
        std::array<float, 4> extentsAndAmbiance{};
        std::array<float, 4> invQuat{0.0f, 0.0f, 0.0f, 1.0f};
        float radius = 0.0f;
        float nearClip = 0.1f;
        float farClip = 64.0f;
        float ambiance = 0.0f;
        std::shared_ptr<firedodo_native::CutoverProbeScene> capturedScene;
    };

    inline U64 worldTextureKeyForTex(const LLViewerTexture* tex) noexcept
    {
        if (!tex) return 0u;
        return (tex->getNativeCopyTextureResource() != 0u)
            ? tex->getNativeCopyTextureResource()
            : static_cast<U64>(reinterpret_cast<std::uintptr_t>(tex));
    }

    inline void touchWorldTexSlotFrame(U32 srvSlot) noexcept
    {
        (void)srvSlot;
    }

    struct ScenePassCallbacks
    {
        void* ctx = nullptr;
        bool (*allocStaticArenaRawSpan)(
            void* ctx,
            const firedodo_d3d12_cutover::D3D12NativeSceneVertex* srcVerts,
            U32 wantVerts,
            const U32* srcIndices,
            U32 wantIndices,
            S32& outBaseVert,
            U32& outFirstIdx) = nullptr;
        void (*retireStaticArenaRawSpan)(
            void* ctx,
            S32 baseVert,
            U32 vertCount,
            U32 firstIdx,
            U32 idxCount,
            U32 retiredAtFrame) noexcept = nullptr;
        bool (*cachedWorldTextureSlotMatchesKey)(
            void* ctx,
            U32 slot,
            U64 expectedKey,
            bool isNormalRole) noexcept = nullptr;
        U32 (*resolveWorldTextureSrvSlot)(
            void* ctx,
            LLViewerTexture* tex,
            U32 fallbackSlot,
            bool isPriorityAvatarTex,
            U32 qualityGoalDim,
            bool isGltfNormal,
            bool requiresAlphaChannel) = nullptr;
        void (*pushMergedDraw)(
            void* ctx,
            const firedodo_d3d12_cutover::D3D12NativeMeshDrawItem& srcDraw,
            std::uint64_t velocityKey,
            bool isFoliageCard,
            bool alreadySanitized) = nullptr;
        LLViewerObject* (*resolveStep2bCachedObj)(
            void* ctx,
            CachedStep2bCandidate& ce) noexcept = nullptr;
    };
} // namespace firedodo_d3d12_scene
