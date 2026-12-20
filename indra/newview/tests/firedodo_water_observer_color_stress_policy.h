// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>
namespace firedodo_native_test {
inline unsigned observerColorStressPolicy=0;
inline bool observerColorStressTransform(std::string& shader,bool refraction,bool buffered) {
    if(!refraction || !buffered)return true;
    if(observerColorStressPolicy==0)return true; // Unchanged deployed observer.
    const std::string clamp="refractionReference.zw=clamp(screenUv+waveRaw.xy*3*refScale/max(sqrt(distanceToEye),1)*2,0,.999);\n";
    const std::string call="                distorted=productionWaterDistort(screenUv,waveRaw,refScale,distanceToEye,fade);";
    for(const auto& marker:{clamp,call}) {
        const auto at=shader.find(marker);
        if(at==std::string::npos || shader.find(marker,at+marker.size())!=std::string::npos)return false;
    }
    if(observerColorStressPolicy==1) {
        // Same equation, after the unmodified color helper instead of before it.
        shader.erase(shader.find(clamp),clamp.size());
        const auto at=shader.find(call)+call.size();shader.insert(at,"\n                "+clamp);
        return true;
    }
    if(observerColorStressPolicy==2) {
        // Negative/exploratory arithmetic control only; NOT a deployable policy.
        shader.replace(shader.find(clamp),clamp.size(),
            "precise float2 observerColorClamp=clamp(screenUv+waveRaw.xy*3*refScale/max(sqrt(distanceToEye),1)*2,0,.999);\n"
            "                refractionReference.zw=observerColorClamp;\n");
        return true;
    }
    return false;
}
}
#define FIREDODO_WATER_FRAME_TEST_SOURCE_TRANSFORM firedodo_native_test::observerColorStressTransform
