// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

namespace firedodo_rigged_bind_diagnostics
{
enum class Reason : std::uint8_t
{
    FirstObserved,
    TextureWaiting,
    Expired,
    GeometryChanged,
    Pressure,
    ArenaReset,
    Other,
    Count
};

enum class PressureCause : std::uint8_t
{
    None,
    RetentionBytes,
    RetentionSlices,
    BindVertexArena,
    BindIndexArena,
    SkinnedOutputArena,
    Count
};

struct Event
{
    Reason reason;
    std::uint32_t viewerFrame;
    std::uint32_t avatarLocalId;
    std::uint64_t sliceKey;
    std::uint64_t uploadedBytes;
    bool impostorBake;
    PressureCause pressureCause = PressureCause::None;
};

struct Observer
{
    void* owner;
    void (*record)(void*, const Event&) noexcept;
    std::uint64_t retentionBytes = 0;
    bool preferRecentlyBaked = false;
};

Observer* exchangeObserverForTest(Observer*) noexcept;
}
