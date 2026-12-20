// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <string>
#include <utility>

// Offline only: replace the six implicit normal-map samples, not coordinates,
// filtering state, depth, color arithmetic, compile flags or observer exports.
// Explicit derivatives are a sampling intervention, NOT an equivalence claim.
inline bool waterOfflineNormalGradients(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::array<const char*,3> coordinates{{"input.bigWave","input.littleWave.xy","input.littleWave.zw"}};
    for(int map=0;map<2;++map) for(const char* coordinate:coordinates) {
        const std::string texture="normalMap"+std::to_string(map);
        const std::string sampler="normalSampler"+std::to_string(map);
        const std::string marker=texture+".Sample("+sampler+","+coordinate+")";
        const auto position=candidate.find(marker);
        if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos)
            return false;
        candidate.replace(position,marker.size(),texture+".SampleGrad("+sampler+","+coordinate+
            ",ddx("+coordinate+"),ddy("+coordinate+"))");
    }
    result=std::move(candidate);
    return true;
}
