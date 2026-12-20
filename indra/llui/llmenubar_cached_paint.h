// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "llfontgl.h"
#include "llrect.h"
#include <vector>

struct LLMenuBarCachedPaint
{
    static constexpr std::size_t MAX_ITEMS = 16u;
    static constexpr std::size_t MAX_LABEL_CHARS = 128u;
    struct Run
    {
        LLRect rect;
        LLColor4 color;
        std::size_t firstBatch = 0u, batchCount = 0u;
    };
    LLRect bounds;
    const LLFontGL* font = nullptr;
    LLFontGL::CachedGlyphGeometry glyphs;
    std::vector<Run> runs; // Batch count zero denotes a solid rectangle.
};
