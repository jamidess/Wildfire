// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cstdint>

namespace firedodo_native {
// Fixed roles, not the first successful callbacks. Failed attempts consume
// their slot; duplicate locations and region-grid points cannot replace them.
// Role -2 uses only an independently rebound original residual LOCATION.
inline int waterReflectionProbeSlot(int region) noexcept {
    return region==-1?0:region==-2?1:-1;
}
class WaterReflectionProbeSchedule {
public:
    static constexpr unsigned pointBound=2;
    static constexpr unsigned passesPerPoint=3;
    bool begin(int region,std::uint32_t x,std::uint32_t y) noexcept {
        const int slot=waterReflectionProbeSlot(region);
        if(slot<0 || mUsed[slot]) return false;
        mUsed[slot]=true;
        for(unsigned i=0;i<pointBound;++i)
            if(mAttempted[i] && mLocations[i]==std::array<std::uint32_t,2>{x,y}) return false;
        mLocations[slot]={x,y}; mAttempted[slot]=true; ++mAttempts;
        return true;
    }
    unsigned attempts() const noexcept { return mAttempts; }
private:
    std::array<bool,pointBound> mUsed{},mAttempted{};
    std::array<std::array<std::uint32_t,2>,pointBound> mLocations{};
    unsigned mAttempts=0;
};
}
