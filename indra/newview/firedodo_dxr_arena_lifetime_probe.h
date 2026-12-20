// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

namespace firedodo_dxr_arena_lifetime
{
struct Event
{
    std::uint64_t arenaGeneration;
    std::uint32_t frame;
    std::int32_t baseVertex;
    std::uint32_t firstIndex;
    std::uint32_t vertices;
    std::uint32_t indices;
    bool retired;
    bool reusedVertices;
    bool reusedIndices;
};

struct Observer
{
    void* owner;
    void (*record)(void*, const Event&) noexcept;
};

Observer* exchangeObserverForTest(Observer* observer) noexcept;
} // namespace firedodo_dxr_arena_lifetime
