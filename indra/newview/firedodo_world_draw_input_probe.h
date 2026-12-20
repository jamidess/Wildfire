// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_WORLD_DRAW_INPUT_PROBE_H
#define FIREDODO_WORLD_DRAW_INPUT_PROBE_H

#include "stdtypes.h"
#include <array>

enum class FiredodoWorldDrawInputAuthority : U8
{
    Unobserved,
    Completed,
    CompatibilityNoCarrier,
    CompatibilityStale,
    CompatibilityIneligible,
};

enum class FiredodoWorldDrawInputKind : U8
{
    Opaque,
    Invisible,
    Glow,
};

struct FiredodoWorldDrawInputProof
{
    U32 viewerFrame = 0;
    FiredodoWorldDrawInputAuthority authority = FiredodoWorldDrawInputAuthority::Unobserved;
    std::array<U32, 3> nativeReads{};
    std::array<U32, 3> legacyRanges{};
    U64 eepLightingHarvest = 0;
    U64 typedEepLightingRevision = 0;
};

FiredodoWorldDrawInputProof* firedodoExchangeWorldDrawInputProofForTest(FiredodoWorldDrawInputProof*) noexcept;

#endif
