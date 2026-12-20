// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <string>
#include <utility>

namespace firedodo_native {
// Private frame observer ONLY. Keep the color path's original five-argument
// distortion helper instead of making its return share an exported out value.
// Observe the same pre-fade clamp independently. Exact whole-image anchors,
// not this source rewrite, decide whether the resulting observer is admissible.
inline bool waterDetachedRefractionObserverSource(const char* original,std::string& result) {
    result.clear();
    if(!original)return false;
    std::string source=original;
    constexpr const char* identity="// WATER_DETACHED_REFRACTION_OBSERVER";
    if(source.find(identity)!=std::string::npos)return false;
    const std::array<std::pair<std::string,std::string>,3> edits={{
        {"#ifdef WATER_REFRACTION\n    ,out float2 observedClampedWarp\n#endif\n", ""},
        {"#ifdef WATER_REFRACTION\n    observedClampedWarp=distorted;\n#endif\n", ""},
        {"distorted=productionWaterDistort(screenUv,waveRaw,refScale,distanceToEye,fade,refractionReference.zw);",
         "refractionReference.zw=clamp(screenUv+waveRaw.xy*3*refScale/max(sqrt(distanceToEye),1)*2,0,.999);\n"
         "                distorted=productionWaterDistort(screenUv,waveRaw,refScale,distanceToEye,fade);"}
    }};
    // Validate all markers before publishing anything; partial/ambiguous input
    // is unavailable, not a fallback to the old observer.
    for(const auto& edit:edits) {
        const auto at=source.find(edit.first);
        if(at==std::string::npos || source.find(edit.first,at+edit.first.size())!=std::string::npos)return false;
    }
    for(const auto& edit:edits)source.replace(source.find(edit.first),edit.first.size(),edit.second);
    result=std::string(identity)+"\n"+source;return true;
}
} // namespace firedodo_native
