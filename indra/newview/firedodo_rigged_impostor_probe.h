// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

namespace firedodo_rigged_impostor
{
enum class Kind { BakeBind, StaleIndexRejected };

struct Event
{
    Kind kind;
    std::uint32_t viewerFrame;
    std::uint32_t avatarLocalId;
    std::uint32_t drawId;
    std::uint64_t sliceKey;
    std::uint32_t firstIndex;
    bool reusedPriorBakeBind;
};

struct Observer
{
    void* owner;
    bool (*injectStaleIndex)(void*, std::uint32_t drawId) noexcept;
    void (*record)(void*, const Event&) noexcept;
};

Observer* exchangeObserverForTest(Observer* observer) noexcept;
} // namespace firedodo_rigged_impostor
