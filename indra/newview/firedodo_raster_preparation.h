// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstddef>
#include <limits>

namespace firedodo_bridge
{
// Keep whole-batch validation even for isolated draws. Preparation itself has
// no submission/history side effects and need only touch the selected draw.
template<typename Validate, typename Prepare>
bool prepareRasterDraws(std::size_t count, std::size_t selected,
                       Validate validate, Prepare prepare, bool legacy = false)
{
    const bool isolated = selected != (std::numeric_limits<std::size_t>::max)();
    if (isolated && selected >= count) return false;
    if (legacy)
    {
        // Diagnostic reconstruction of the pre-optimization loop, including
        // interleaved validation and preparation of unselected groups.
        for (std::size_t i = 0; i < count; ++i)
        {
            if (!validate(i)) return false;
            prepare(i);
        }
        return true;
    }
    for (std::size_t i = 0; i < count; ++i)
        if (!validate(i)) return false;
    if (isolated) prepare(selected);
    else for (std::size_t i = 0; i < count; ++i) prepare(i);
    return true;
}
}
