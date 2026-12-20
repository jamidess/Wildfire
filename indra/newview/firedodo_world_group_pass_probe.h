// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"

#include <array>
#include <cstddef>

class LLViewerObject;

struct FiredodoWorldGroupPassProbe
{
    enum class Source : U8
    {
        Unobserved,
        Native,
        LegacyForced,
        CompatibilityHighlight,
        CompatibilityNoCarrier,
        CompatibilityStale,
        CompatibilityIneligible,
        CompatibilityUnready
    };

    static constexpr std::size_t passCount = 5u;
    static constexpr U64 digestSeed = 14695981039346656037ULL;

    struct Pass
    {
        U32 nativeReads = 0;
        U32 legacyFinds = 0;
        U32 presentGroups = 0;
        U32 emptyGroups = 0;
        U32 drawRows = 0;
        U32 effects = 0;
        U32 watchedRows = 0;
        U32 watchedEffects = 0;
        U64 orderedDigest = digestSeed;
    };

    struct Sample
    {
        U32 viewerFrame = 0;
        Source source = Source::Unobserved;
        bool complete = false;
        F64 alphaMs = 0.0;
        F64 glowMs = 0.0;
        // Unrigged alpha followed by the four ordered world glow passes.
        std::array<Pass, passCount> passes{};
    } sample;

    const LLViewerObject* watched = nullptr;
    bool forceLegacy = false;
    bool collectDigest = true;
};

FiredodoWorldGroupPassProbe* firedodoSetWorldGroupPassProbe(FiredodoWorldGroupPassProbe* probe) noexcept;
