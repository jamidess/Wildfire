// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"

#include <array>

struct FiredodoSkyCullRow
{
    U32 viewerFrame = 0;
    U32 subfield = 0;
    bool cameraOffset = false;
    bool snapshot = false;
    bool freshSnapshot = false;
    bool forceLegacy = false;
    bool eligible = false;
    bool omitted = false;
    U32 cullCalls = 0;
    U32 sortCalls = 0;
    U32 skyPublications = 0;
    U32 windlightPublications = 0;
    U32 skySortVisits = 0;
    U32 windlightSortVisits = 0;
    U32 appendOrder = 0;
    U32 sortOrder = 0;
    U32 cullGeometryDrawables = 0;
    U32 cullDrawableGroups = 0;
    U32 cullVisibleGroups = 0;
    U32 sortGeometryDrawables = 0;
    U32 sortDrawableGroups = 0;
    U32 sortVisibleGroups = 0;
    U64 cullGeometryDigest = 0;
    U64 sortGeometryDigest = 0;
};

struct FiredodoSkyCullProof
{
    bool forceLegacy = false;
    U32 count = 0;
    bool overflow = false;
    std::array<FiredodoSkyCullRow, 64> rows{};
    void (*onSnapshotTile)(U32 tile, void* context) = nullptr;
    void* snapshotContext = nullptr;
};

FiredodoSkyCullProof* firedodoExchangeSkyCullProofForTest(FiredodoSkyCullProof* proof) noexcept;
void firedodoNotifySkyCullSnapshotTileForTest(U32 subfield);

inline bool firedodoOmitLegacySkyDrawables(bool eligibleNativeWorld, bool legacyReference) noexcept
{
    return eligibleNativeWorld && !legacyReference;
}
