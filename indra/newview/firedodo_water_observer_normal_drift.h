// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_observer_drift.h"

namespace firedodo_native {
// Read-only MAIN RT2 observation. Values are decoded packed-normal XYZW,
// NOT unpacked direction vectors, RGB colors, angular errors or half-float ULPs.
struct WaterObserverNormalDrift {
    WaterObserverDrift image;
    std::array<std::uint64_t,4> changedComponents{};
    std::array<double,4> maximumComponents{};
};
inline std::array<std::uint32_t,4> waterObserverNormalBits(const std::array<float,4>& values) {
    std::array<std::uint32_t,4> bits{};
    static_assert(sizeof(bits)==sizeof(values),"decoded float32 bit tuples");
    std::memcpy(bits.data(),values.data(),sizeof(bits));return bits;
}
inline bool measureWaterObserverNormalDrift(const std::vector<float>& original,const std::vector<float>& observer,
    const std::vector<float>& before,const std::vector<float>& after,unsigned width,unsigned height,
    WaterObserverNormalDrift& result) {
    result={};WaterObserverNormalDrift candidate;
    // Reuse bounded scan/ranking and the immutable GL COLOR-change mask. The
    // helper's numerical threshold count is unused: RT2 admission stays bit exact.
    if(!measureWaterObserverDrift(original,observer,before,after,width,height,.002,candidate.image))return false;
    for(std::size_t at=0;at<original.size();++at) {
        const unsigned component=unsigned(at%4);
        candidate.changedComponents[component]+=std::memcmp(&original[at],&observer[at],sizeof(float))!=0;
        candidate.maximumComponents[component]=std::max(candidate.maximumComponents[component],
            std::abs(double(observer[at])-original[at]));
    }
    result=candidate;return true;
}
} // namespace firedodo_native
