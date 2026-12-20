// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

namespace firedodo_rr
{
// Opt-in render-thread receipt. The skip is consumed by one normal main swapchain frame.
struct NativeGuideProof
{
    bool skipPrepass = false;
    bool prepassSkipped = false;
    bool gateVisited = false;
    bool freshnessMatched = false;
    bool sdkSetupReached = false;
    std::uint64_t requested = 0;
    std::uint64_t world = 0;
    std::uint64_t guides = 0;
    std::uint64_t reflection = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

NativeGuideProof* exchangeGuideProofForTest(NativeGuideProof* proof) noexcept;
NativeGuideProof* currentGuideProofForTest() noexcept;
}
