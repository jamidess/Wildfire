// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstdint>
namespace firedodo_dlss
{
// Render-thread diagnostic only. Tracks setter calls, never changes camera state.
struct HistoryProbe
{
    static constexpr std::uint64_t windowFrames=6000, sampleInterval=10;
    std::uint64_t current=0,previous=0,jitterFrame=0,start=0;
    unsigned updates=0,jitterUpdates=0;
    bool valid=false,armed=false;
    void matrix(std::uint64_t frame)
    {
        previous=current;
        updates=valid && current==frame ? updates+1 : 1;
        current=frame; valid=true;
    }
    void jitter(std::uint64_t frame)
    {
        jitterUpdates=jitterUpdates && jitterFrame==frame ? jitterUpdates+1 : 1;
        jitterFrame=frame;
    }
    void arm(std::uint64_t frame) { start=frame; armed=true; }
    bool active(std::uint64_t frame) const
    {
        return armed && frame>=start && frame-start<windowFrames
            && (frame-start)%sampleInterval==0;
    }
};
inline HistoryProbe& historyProbe() { static HistoryProbe probe; return probe; }
}
