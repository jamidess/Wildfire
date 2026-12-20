// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"

struct FiredodoHudBlinnPrepProof
{
    bool forceLegacy = false;
    bool timingOnly = false;
    U32 hudPools = 0;
    U32 ordinary = 0;
    U32 fallback = 0;
    U32 completedEmpty = 0;
    U32 skippedPrograms = 0;
    U32 legacyPrograms = 0;
    U32 recursivePrepares = 0;
    U32 classicDraws = 0;
    U32 blinnDraws = 0;
    U32 gltfDraws = 0;
    U32 otherDraws = 0;
    U32 timedLoops = 0;
    U64 loopNs = 0;
};

FiredodoHudBlinnPrepProof* firedodoExchangeHudBlinnPrepProofForTest(FiredodoHudBlinnPrepProof*) noexcept;
