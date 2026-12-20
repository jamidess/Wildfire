// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

struct IDXGISwapChain3;

struct FiredodoNativePresentObservation
{
    IDXGISwapChain3* swapChain = nullptr;
    std::uint64_t ordinal = 0;
    std::int64_t qpcBegin = 0;
    std::int64_t qpcEnd = 0;
    std::uint32_t syncInterval = 0;
    std::uint32_t flags = 0;
    std::int32_t result = 0;
};

struct FiredodoNativePresentObserver
{
    using Callback = void (*)(void*, const FiredodoNativePresentObservation&) noexcept;
    Callback callback = nullptr;
    void* context = nullptr;
};

// Called synchronously on the registering thread. The swapchain is borrowed.
FiredodoNativePresentObserver firedodoExchangeNativePresentObserverForTest(
    FiredodoNativePresentObserver observer) noexcept;
