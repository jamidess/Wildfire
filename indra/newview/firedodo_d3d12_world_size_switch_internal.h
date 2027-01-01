// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_world_size_switch_internal.h
 * @brief Dynamic resolution: gives everything that has the size of the world another size between two pictures.
 *
 * It takes no wait and no new memory (see firedodo_d3d12_kept_surfaces_internal.h), and what the filters have gathered
 * over the latest pictures is resampled to the new size. Otherwise the noise would be seen again after each change.
 */
#pragma once

#include "firedodo_d3d12_cutover_internal.h"

namespace firedodo_d3d12_cutover
{
    // The programs that resample. Made while everything is rebuilt anyway. False: the world has to keep one size.
    bool prepareWorldSizeSwitchLocked(ID3D12Device* dev) noexcept;

    // A change is begun, the world's color and depth surface are made at the new size, and the rest is done by finish.
    // slot is the part of the views that belongs to the picture about to be recorded. False: rebuild everything.
    void beginWorldSizeSwitchLocked(U32 renderW, U32 renderH) noexcept;
    bool finishWorldSizeSwitchLocked(FiredodoD3D12NativeCutoverState& st, U32 renderW, U32 renderH, U32 slot) noexcept;

    void releaseWorldSizeSwitchLocked() noexcept;
}
