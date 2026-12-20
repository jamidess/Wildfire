// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_d3d12_startup_ui
{
inline thread_local bool sPresentDraw = false;

class ScopedPresentDraw
{
public:
    ScopedPresentDraw() noexcept : mPrevious(sPresentDraw) { sPresentDraw = true; }
    ~ScopedPresentDraw() { sPresentDraw = mPrevious; }
    ScopedPresentDraw(const ScopedPresentDraw&) = delete;
    ScopedPresentDraw& operator=(const ScopedPresentDraw&) = delete;

private:
    const bool mPrevious;
};

inline bool isPresentDraw() noexcept { return sPresentDraw; }
}
