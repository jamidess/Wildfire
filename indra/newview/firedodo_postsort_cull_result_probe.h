// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_POSTSORT_CULL_RESULT_PROBE_H
#define FIREDODO_POSTSORT_CULL_RESULT_PROBE_H

#include "stdtypes.h"
#include <cstddef>

class LLCullResult;
class LLDrawable;
class LLSpatialGroup;

struct FiredodoPostSortCullResultProof
{
    struct Sample
    {
        U32 viewerFrame = 0;
        U32 explicitSelections = 0;
        U32 legacySelections = 0;
        std::size_t lateDrawableGroups = 0;
        std::size_t lateVisibleGroups = 0;
        std::size_t drawableGroups = 0;
        std::size_t visibleGroups = 0;
        U64 orderedGroupDigest = 0;
        U32 watchedRebuilds = 0;
        U32 watchedVisibleAppends = 0;
        U32 watchedDrawableAppends = 0;
        const LLSpatialGroup* watchedOldGroup = nullptr;
        const LLSpatialGroup* watchedLateGroup = nullptr;
    };

    struct StateSortInputSample
    {
        U32 viewerFrame = 0;
        U32 explicitSelections = 0;
        U32 legacySelections = 0;
        bool ambientRebound = false;
        bool ambientRestored = false;
        U32 groupVisits = 0;
        U32 groupStamps = 0;
        U32 drawableVisits = 0;
        U32 drawableAccepted = 0;
        U32 lodCommits = 0;
        F32 watchedLodBefore = 0.f;
        F32 watchedLodAfter = 0.f;
    };

    bool forceLegacy = false;
    const LLDrawable* watchedDrawable = nullptr;
    Sample sample;
    bool forceLegacyStateSortInput = false;
    StateSortInputSample stateSortInput;
    LLCullResult* ambientStateSortInput = nullptr;
    const LLSpatialGroup* watchedStateSortGroup = nullptr;
};

FiredodoPostSortCullResultProof* firedodoExchangePostSortCullResultProofForTest(
    FiredodoPostSortCullResultProof*) noexcept;

#endif
