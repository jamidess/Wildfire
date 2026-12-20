// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef LL_FIREDODO_FAILED_GLTF_GROUPS_PROBE_H
#define LL_FIREDODO_FAILED_GLTF_GROUPS_PROBE_H

#include "stdtypes.h"

class LLVertexBuffer;

struct FiredodoFailedGltfGroupsProbe
{
    const LLVertexBuffer* watchBuffer = nullptr;
    S32 watchStart = -1;
    bool forceLegacy = false;

    struct Sample
    {
        U32 viewerFrame = 0;
        U32 explicitReads = 0;
        U32 legacyReads = 0;
        U32 groupMatches = 0;
        U32 objectListScans = 0;
        U32 objectListMatches = 0;
        U32 matchedObjectLocalId = 0;
        S32 matchedFaceIndex = -1;
    } sample;
};

FiredodoFailedGltfGroupsProbe* firedodoExchangeFailedGltfGroupsProbeForTest(
    FiredodoFailedGltfGroupsProbe* probe) noexcept;

#endif
