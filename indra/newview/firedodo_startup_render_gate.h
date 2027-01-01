// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bound loading-screen GPU submissions without delaying startup/network work.
#pragma once

#include <chrono>

namespace firedodo_startup
{
template<class Clock = std::chrono::steady_clock>
class RenderGate
{
public:
    using TimePoint = typename Clock::time_point;
    static constexpr auto minimumInterval = std::chrono::ceil<typename Clock::duration>(
        std::chrono::duration<double>(1.0 / 60.0));

    bool shouldRender(TimePoint now, typename Clock::duration interval = minimumInterval)
    {
        if (mHasRendered && now - mLastRendered < interval) return false;
        mLastRendered = now;
        mHasRendered = true;
        return true;
    }

    void reset() { mHasRendered = false; }

private:
    TimePoint mLastRendered{};
    bool mHasRendered = false;
};
}
