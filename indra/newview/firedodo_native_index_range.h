// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounds only: callers retain empty-draw, topology and triangle-count rules.
#pragma once
#include <cstdint>

namespace firedodo_native
{
inline bool nativeDrawIndexRangeFits(std::uint32_t first, std::uint32_t count,
    std::uint64_t available) noexcept
{
    return first <= available && count <= available - first;
}
}
