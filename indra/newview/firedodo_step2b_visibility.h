// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef LL_FIREDODO_STEP2B_VISIBILITY_H
#define LL_FIREDODO_STEP2B_VISIBILITY_H

#include "stdtypes.h"

class FiredodoStep2bVisibilityHistory
{
public:
    struct Update
    {
        bool generationChanged = false;
        bool hasPublishedGroups = false;
    };

    Update observe(U64 worldGeneration, bool publishedGroups) noexcept
    {
        const bool generationChanged = worldGeneration != mWorldGeneration;
        if (generationChanged)
        {
            mWorldGeneration = worldGeneration;
            mHasPublishedGroups = false;
        }
        if (worldGeneration != 0u && publishedGroups)
        {
            mHasPublishedGroups = true;
        }
        return {generationChanged, mHasPublishedGroups};
    }

    bool hasPublishedGroups(U64 worldGeneration) const noexcept
    {
        return worldGeneration != 0u && worldGeneration == mWorldGeneration && mHasPublishedGroups;
    }

private:
    U64 mWorldGeneration = 0;
    bool mHasPublishedGroups = false;
};

enum class FiredodoStep2bScan : U8
{
    None,
    SpatialPartitions,
    ObjectList,
};

struct FiredodoStep2bVisibilityProbe
{
    bool forceLegacy = false;

    struct Sample
    {
        U32 viewerFrame = 0;
        U64 worldGeneration = 0;
        bool explicitInput = false;
        bool usedWorldHistory = false;
        bool currentGroups = false;
        bool worldHasPublishedGroups = false;
        bool worldGenerationChanged = false;
        bool regionChanged = false;
        bool stampedDrawables = false;
        bool rawAlphaGroups = false;
        bool sceneHasSpatialGroups = false;
        U32 legacyCounterReads = 0;
        bool legacyCounterPositive = false;
        FiredodoStep2bScan scan = FiredodoStep2bScan::None;
        bool objectWorldRotation = false;
        bool rawVolumeFallback = false;
        U64 snapshotCapture = 0u;
        U32 snapshotVisibleGroups = 0u;
        U32 snapshotDrawableGroups = 0u;
        bool inheritedMainHistory = false;
        bool snapshotHasPublishedGroups = false;
        bool resetWorldCandidates = false;
    } sample;
};

FiredodoStep2bVisibilityProbe* firedodoExchangeStep2bVisibilityProbeForTest(
    FiredodoStep2bVisibilityProbe* probe) noexcept;

#endif
