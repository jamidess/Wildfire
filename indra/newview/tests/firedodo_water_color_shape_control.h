// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstring>
#include <string>
#include <utility>

// Test-only terminal color-expression controls, never viewer shader defaults.
// No precise propagation or global compiler flags. Floating-point equivalence
// and native GPU lowering remain measurements, not algebraic assumptions.
inline bool waterOfflineColorShapePolicy(const char* policy) {
    return policy && (std::strcmp(policy,"color-direct-add-reverse")==0 ||
        std::strcmp(policy,"color-reflection-add-reverse")==0 ||
        std::strcmp(policy,"color-shoreline-mad")==0 ||
        std::strcmp(policy,"color-shoreline-zero-weight")==0);
}
inline bool waterOfflineColorShape(const char* source,const char* policy,std::string& result) {
    result.clear();
    if(!source || !waterOfflineColorShapePolicy(policy)) return false;
    const bool direct=std::strcmp(policy,"color-direct-add-reverse")==0;
    const bool reflection=std::strcmp(policy,"color-reflection-add-reverse")==0;
    const std::string marker=direct?"output.diffuse.rgb+=punctual;":reflection?
        "output.diffuse.rgb+=reflectedLight;":
        "output.diffuse.rgb=saturate(lerp(refracted,output.diffuse.rgb,min(1,fade*60)));";
    const std::string replacement=direct?"output.diffuse.rgb=punctual+output.diffuse.rgb;":reflection?
        "output.diffuse.rgb=reflectedLight+output.diffuse.rgb;":
        std::strcmp(policy,"color-shoreline-zero-weight")==0?"output.diffuse.rgb=saturate(refracted);":
        "output.diffuse.rgb=saturate(mad(output.diffuse.rgb-refracted,min(1,fade*60),refracted));";
    std::string candidate=source;
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos ||
        candidate.find(replacement)!=std::string::npos) return false;
    candidate.replace(position,marker.size(),replacement);
    result=std::move(candidate);
    return true;
}
