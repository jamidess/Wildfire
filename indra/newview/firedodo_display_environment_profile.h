// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_DISPLAY_ENVIRONMENT_PROFILE_H
#define FIREDODO_DISPLAY_ENVIRONMENT_PROFILE_H

#include <chrono>
#include <cstdint>

namespace firedodo_display_environment
{
using Clock = std::chrono::steady_clock;

struct Sample
{
    std::uint32_t viewerFrame;
    bool snapshot;
    int tile;
    bool updating = false;
    std::uint32_t updates = 0;
    std::uint32_t waterBuilds = 0;
    std::uint32_t skyBuilds = 0;
    std::uint32_t dirtyWrites = 0;
    std::uint32_t legacyLookups = 0;
    std::uint32_t legacyFields = 0;
    std::uint32_t legacySkyReads = 0;
    std::uint32_t fallbacks = 0;
    std::uint32_t publications = 0;
    std::uint32_t constantPacks = 0;
    std::uint32_t shaderRefreshes = 0;
    std::uint32_t hudRefreshes = 0;
    std::uint32_t hudBlendRefreshes = 0;
    std::uint64_t waterNs = 0;
    std::uint64_t skyNs = 0;
    std::uint64_t invalidationNs = 0;
    std::uint64_t lookupNs = 0;
};

inline thread_local Sample* current = nullptr;

inline std::uint64_t elapsedNs(Clock::time_point begin) noexcept
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count());
}
}
#endif
