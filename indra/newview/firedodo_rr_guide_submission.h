// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

namespace firedodo_rr
{
// All values identify scene submissions, even when the same resources are reused.
constexpr bool sameSubmittedFrame(std::uint64_t requested, std::uint64_t world,
                                  std::uint64_t guides, std::uint64_t reflection) noexcept
{
    return requested != 0u && requested == world && requested == guides && requested == reflection;
}
}
