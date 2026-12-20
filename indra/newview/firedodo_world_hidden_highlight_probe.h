// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"
#include <array>
#include <cstddef>

class LLDrawable;

struct FiredodoWorldHiddenHighlightProof
{
    enum class Stage : std::size_t { Red, Mark, Palette, Count };
    static constexpr std::size_t slotCount = 5u;
    static constexpr U64 digestOffset = 14695981039346656037ull;

    struct Visit
    {
        U32 nativeRanges = 0;
        U32 legacyRanges = 0;
        U32 rows = 0;
        U32 effects = 0;
        U32 watchedRows = 0;
        U32 watchedEffects = 0;
        U32 watchedSkinnedEffects = 0;
        U64 orderedDigest = digestOffset;
        U64 effectDigest = digestOffset;
    };

    // Slot order follows InvisibleRigged through AlphaInvisibleRigged.
    std::array<const LLDrawable*, slotCount> watched{};
    std::array<std::array<Visit, static_cast<std::size_t>(Stage::Count)>, slotCount> slots{};
    U32 viewerFrame = 0;
    bool highlight = false;
    bool rigged = false;
};

FiredodoWorldHiddenHighlightProof* firedodoExchangeWorldHiddenHighlightProofForTest(
    FiredodoWorldHiddenHighlightProof*) noexcept;
