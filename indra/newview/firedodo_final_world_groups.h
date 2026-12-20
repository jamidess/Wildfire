// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef LL_FIREDODO_FINAL_WORLD_GROUPS_H
#define LL_FIREDODO_FINAL_WORLD_GROUPS_H

#include "stdtypes.h"

#include <array>
#include <cstddef>
#include <span>

class LLCullResult;
class LLDrawable;
class LLSpatialGroup;
class LLSpatialBridge;
class LLViewerObject;
struct FiredodoCameraLateralProjection;
struct FiredodoSnapshotGroupInvocation;

// Borrowed from the caller's completed cull result for one synchronous
// GBuffer record. The caller retains the group storage and its lifetime.
struct FiredodoFinalWorldGroups
{
    U32 viewerFrame = 0;
    std::span<LLSpatialGroup* const> visible;
    std::span<LLSpatialGroup* const> drawable;
    LLCullResult* worldClassicInputs = nullptr;
    const FiredodoSnapshotGroupInvocation* snapshot = nullptr;
};

enum class FiredodoFinalWorldGroupsSource : U8
{
    Unavailable,
    Explicit,
    Legacy,
};

struct FiredodoSelectedFinalWorldGroups
{
    std::span<LLSpatialGroup* const> visible;
    std::span<LLSpatialGroup* const> drawable;
    FiredodoFinalWorldGroupsSource source = FiredodoFinalWorldGroupsSource::Unavailable;
};

enum class FiredodoFinalWorldGroupsStage : U8
{
    Moving,
    Retained,
    Stamp,
};

struct FiredodoFinalWorldGroupsRoute
{
    U32 viewerFrame = 0;
    U32 explicitReads = 0;
    U32 legacyReads = 0;
    std::size_t visibleGroups = 0;
    std::size_t drawableGroups = 0;
    U64 orderedDigest = 0;
    std::array<U32, 3> stageReads{};
    std::array<U32, 3> watchedGroupVisits{};
    std::array<std::size_t, 3> visibleGroupVisits{};
    std::array<std::size_t, 3> drawableGroupVisits{};
};

// The invocation belongs to one actual rawSnapshot display tile. Two tiles
// may share the same viewer frame and reuse the same LLCullResult storage.
struct FiredodoSnapshotCullGroups
{
    U32 viewerFrame = 0;
    U64 capture = 0;
    std::span<LLSpatialGroup* const> visible;
    std::span<LLSpatialGroup* const> drawable;
};

struct FiredodoSnapshotRegionCullRoute
{
    U32 viewerFrame = 0;
    U64 capture = 0;
    std::size_t explicitPartitions = 0;
    std::size_t legacyPartitions = 0;
    std::size_t explicitVisits = 0;
    std::size_t legacyVisits = 0;
    std::size_t visibleGroups = 0;
    std::size_t drawableGroups = 0;
    std::size_t skyDrawables = 0;
    std::size_t watchedGroups = 0;
    U64 orderedDigest = 0;
};

struct FiredodoSnapshotPostSortRebuildRoute
{
    std::size_t sourceBefore = 0;
    std::size_t destinationBefore = 0;
    std::size_t destinationVisibleAfter = 0;
    std::size_t destinationDrawableAfter = 0;
    U32 watchedRebuilds = 0;
    U32 watchedVisibleAppends = 0;
    U32 watchedDrawableAppends = 0;
    bool queuedBefore = false;
    bool queueDrained = false;
    bool oldGroupMatched = false;
    bool lateGroupMatched = false;
    bool destinationMember = false;
};

struct FiredodoSnapshotPostSortRebuildProbe
{
    LLDrawable* drawable = nullptr;
    const LLSpatialGroup* source = nullptr;
    const LLSpatialGroup* destination = nullptr;
    void* context = nullptr;
    void (*prepare)(void*, LLCullResult&) = nullptr;
    bool forceLegacyPostSort = false;
};

struct FiredodoSnapshotDirectDrawableRoute
{
    std::size_t nativeCalls = 0;
    std::size_t legacyCalls = 0;
    std::size_t acceptedDrawables = 0;
    U32 watchedVisits = 0;
    U32 watchedAccepted = 0;
    S64 visibleFaceDelta = 0;
    U64 orderedDigest = 0;
};

struct FiredodoSnapshotDirectDrawableProof
{
    const LLDrawable* drawable = nullptr;
    bool forceLegacy = false;
};

struct FiredodoSnapshotStateSortRoute
{
    U32 viewerFrame = 0;
    U64 capture = 0;
    U32 explicitReads = 0;
    U32 legacyReads = 0;
    std::size_t explicitEarlyDraws = 0;
    std::size_t legacyEarlyDraws = 0;
    std::size_t explicitEarlyGroups = 0;
    std::size_t legacyEarlyGroups = 0;
    std::size_t explicitLateGroups = 0;
    std::size_t legacyLateGroups = 0;
    std::size_t watchedBeforeSort = 0;
    std::size_t watchedAfterEarly = 0;
    std::size_t watchedAfterLate = 0;
    std::size_t watchedAfterPostSort = 0;
    U32 explicitPostSort = 0;
    U32 legacyPostSort = 0;
    std::size_t postSortDrawableAppends = 0;
    std::size_t postSortVisibleAppends = 0;
    U64 orderedDigest = 0;
    FiredodoSnapshotPostSortRebuildRoute rebuild;
    FiredodoSnapshotDirectDrawableRoute directDrawables;
};

struct FiredodoSnapshotCullTile
{
    U32 viewerFrame = 0;
    U64 capture = 0;
    FiredodoSnapshotRegionCullRoute* regionProof = nullptr;
    const LLSpatialGroup* watchedRegionGroup = nullptr;
    bool forceLegacyRegionCull = false;
    FiredodoSnapshotStateSortRoute* stateSortProof = nullptr;
    const LLSpatialGroup* watchedNestedGroup = nullptr;
    bool forceLegacyStateSort = false;
    const FiredodoSnapshotPostSortRebuildProbe* postSortRebuildForTest = nullptr;
    const FiredodoSnapshotDirectDrawableProof* directDrawablesForTest = nullptr;
};

enum class FiredodoSnapshotDrawInput : U8
{
    Opaque,
    Gltf,
    Classic,
    Invisible,
    Hidden,
    Glow,
    Alpha,
    RiggedAlpha,
    VisibilityAlpha,
    Count
};

struct FiredodoSnapshotDrawInputRoute
{
    struct Range
    {
        U32 resultReads = 0;
        U32 ambientReads = 0;
        std::size_t entries = 0;
        std::size_t watchedEntries = 0;
    };

    U64 capture = 0;
    U32 viewerFrame = 0;
    std::array<Range, static_cast<std::size_t>(FiredodoSnapshotDrawInput::Count)> ranges{};
};

struct FiredodoSnapshotDrawInputs
{
    // Independent of the group reader's test route and borrowed spans.
    U64 capture = 0;
    U32 viewerFrame = 0;
    LLCullResult* result = nullptr;
    FiredodoSnapshotDrawInputRoute* proof = nullptr;
    const LLDrawable* watched = nullptr;
    bool forceLegacy = false;
};

struct FiredodoSnapshotGroupRoute
{
    U64 capture = 0;
    U64 offeredCapture = 0;
    S32 tile = 0;
    bool staleRejected = false;
    bool recorded = false;
    FiredodoFinalWorldGroupsRoute groups;
    FiredodoSnapshotRegionCullRoute regionCull;
    FiredodoSnapshotStateSortRoute stateSort;
    FiredodoSnapshotDrawInputRoute drawInputs;
};

struct FiredodoSnapshotGroupInvocation
{
    U64 capture = 0;
    const FiredodoSnapshotCullGroups* completed = nullptr;
    bool forceLegacy = false;
    FiredodoSnapshotGroupRoute* proof = nullptr;
    FiredodoSnapshotDrawInputs drawInputs;
};

struct FiredodoSnapshotGroupsProbe
{
    enum class Mode { Explicit, Legacy, StaleEarlierTile };
    Mode mode = Mode::Explicit;
    const LLSpatialGroup* watchedRegionGroup = nullptr;
    bool profileRegionCull = false;
    bool forceLegacyRegionCull = false;
    const LLSpatialGroup* watchedNestedGroup = nullptr;
    bool profileStateSort = false;
    bool forceLegacyStateSort = false;
    LLSpatialBridge* lateBridgeForTest = nullptr;
    void (*beforeRegionCullForTest)(LLSpatialBridge&) = nullptr;
    void (*beforeStateSortForTest)(LLSpatialBridge&, LLCullResult&) = nullptr;
    const FiredodoSnapshotPostSortRebuildProbe* postSortRebuildForTest = nullptr;
    const FiredodoSnapshotDirectDrawableProof* directDrawablesForTest = nullptr;
    bool profileDrawInputs = false;
    bool forceLegacyDrawInputs = false;
    const LLDrawable* watchedDrawInput = nullptr;
    U32 count = 0;
    bool overflow = false;
    std::array<FiredodoSnapshotGroupRoute, 8> rows{};
};

bool firedodoCanUseFinalWorldGroups() noexcept;
bool firedodoCanUseSnapshotFinalGroups() noexcept;
FiredodoFinalWorldGroups firedodoMakeFinalWorldGroups(LLCullResult& result, U32 viewerFrame) noexcept;
FiredodoSelectedFinalWorldGroups firedodoSelectFinalWorldGroups(
    U32 viewerFrame, const FiredodoFinalWorldGroups* groups, bool forceLegacy) noexcept;
bool firedodoVisitLocalProbeSeedDrawables(
    const FiredodoSelectedFinalWorldGroups& groups, void (*visit)(LLDrawable*), bool forceLegacy);
U64 firedodoDigestFinalWorldGroups(const FiredodoSelectedFinalWorldGroups& groups) noexcept;
bool firedodoGetFinalWorldGroupsRoute(U32 viewerFrame, FiredodoFinalWorldGroupsRoute& route) noexcept;
const LLSpatialGroup* firedodoExchangeFinalWorldGroupWitnessForTest(const LLSpatialGroup* group) noexcept;
FiredodoSnapshotGroupsProbe* firedodoExchangeSnapshotGroupsProbeForTest(FiredodoSnapshotGroupsProbe*) noexcept;

enum class FiredodoLocalProbeAdmissionSource : U8
{
    Unseen,
    VisibleGroups,
    Step2b,
    RegionalOctree,
    ObjectList,
};

struct FiredodoLocalProbeSeedWitness
{
    U32 seedVisits = 0;
    FiredodoLocalProbeAdmissionSource firstAdmission = FiredodoLocalProbeAdmissionSource::Unseen;
    U32 primitiveDraws = 0;
};

struct FiredodoLocalProbeSeedRow
{
    U32 viewerFrame = 0;
    U64 probeKey = 0;
    U32 explicitReads = 0;
    U32 legacyReads = 0;
    U32 seedCallbacks = 0;
    U64 orderedSeedDigest = 14695981039346656037ull;
    bool collected = false;
    std::array<FiredodoLocalProbeSeedWitness, 2> witnesses{};
};

struct FiredodoLocalProbeSeedProof
{
    std::array<const LLViewerObject*, 2> watched{};
    bool forceLegacy = false;
    U32 count = 0;
    std::array<FiredodoLocalProbeSeedRow, 2> rows{};
};

FiredodoLocalProbeSeedProof* firedodoExchangeLocalProbeSeedProofForTest(FiredodoLocalProbeSeedProof*) noexcept;

bool firedodoRecordNativeD3D12GBufferPass(
    U32 width, U32 height, const FiredodoCameraLateralProjection* camera_projection,
    const FiredodoFinalWorldGroups* final_world_groups) noexcept;

#endif
