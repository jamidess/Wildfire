// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstring>
#include <string>
#include <utility>

// Test-only multiplication grouping and active-contribution negatives.
// Algebraic equivalence does not imply FP32 or driver-lowering equivalence.
inline bool waterOfflineLightProductPolicy(const char* policy) {
    return policy && (std::strcmp(policy,"color-direct-product-grouped")==0 ||
        std::strcmp(policy,"color-reflection-product-grouped")==0 ||
        std::strcmp(policy,"color-direct-contribution-zero")==0 ||
        std::strcmp(policy,"color-reflection-contribution-zero")==0);
}
inline bool waterOfflineLightProductSource(const char* source,const char* policy,std::string& result) {
    result.clear();
    if(!source || !waterOfflineLightProductPolicy(policy)) return false;
    const bool directGroup=std::strcmp(policy,"color-direct-product-grouped")==0;
    const bool directZero=std::strcmp(policy,"color-direct-contribution-zero")==0;
    const std::string marker=directGroup?
        "punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),\n"
        "                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*\n"
        "                        productionSunlit*productionAtten;":directZero?
        "output.diffuse.rgb+=punctual;":
        "float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;";
    const std::string replacement=directGroup?
        "punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),\n"
        "                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*\n"
        "                        (productionSunlit*productionAtten);":directZero?
        "punctual=0; output.diffuse.rgb+=punctual;":
        std::strcmp(policy,"color-reflection-product-grouped")==0?
        "float3 reflectedLight=(radiance*probeScale)*(fresnel*radianceFactor);":
        "float3 reflectedLight=float3(0,0,0);";
    std::string candidate=source;
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos ||
        candidate.find(replacement)!=std::string::npos) return false;
    candidate.replace(position,marker.size(),replacement);
    result=std::move(candidate);
    return true;
}
