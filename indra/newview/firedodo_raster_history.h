// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstddef>

namespace firedodo_bridge
{
// Call only after the whole validated submission succeeds. The old per-record
// loop overwrote every object's history; its final record's scale wins even
// when the two slots have different viewport scales.
template<typename Objects, typename Transforms, typename Matrix, typename Records, typename Slots>
void publishRasterHistory(Objects& objects, const Transforms& transforms,
                          const Matrix& camera, const Records& records,
                          unsigned count, const Slots& slots)
{
    if (!count) return;
    const auto& last = slots[records[count - 1].slotIndex];
    for (std::size_t i = 0; i < objects.size(); ++i)
    {
        objects[i].previousClip = transforms[i];
        objects[i].previousClip *= camera;
        objects[i].previousViewportScale[0] = last.viewportScale[0];
        objects[i].previousViewportScale[1] = last.viewportScale[1];
        objects[i].havePreviousClip = true;
    }
}
}
