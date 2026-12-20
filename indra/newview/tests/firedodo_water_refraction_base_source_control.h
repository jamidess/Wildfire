// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstring>
#include <string>
#include <utility>

// Test-only first diffuse assignment. Never alter the viewer's default source.
// "precise" may propagate upstream; its actual scope is compiler evidence.
inline bool waterOfflineRefractionBasePolicy(const char* policy) {
    return policy && (std::strcmp(policy,"color-refraction-base-mad")==0 ||
        std::strcmp(policy,"color-refraction-base-precise")==0 ||
        std::strcmp(policy,"color-refraction-base-zero")==0);
}
inline bool waterOfflineRefractionBaseSource(const char* source,const char* policy,std::string& result) {
    result.clear();
    if(!source || !waterOfflineRefractionBasePolicy(policy)) return false;
    const std::string marker="output.diffuse=float4(refracted*(1-fresnel),1);";
    const std::string replacement=std::strcmp(policy,"color-refraction-base-mad")==0?
        "output.diffuse=float4(mad(-refracted,fresnel,refracted),1);":
        std::strcmp(policy,"color-refraction-base-precise")==0?
        "precise float3 refractionBase=refracted*(1-fresnel); output.diffuse=float4(refractionBase,1);":
        "output.diffuse=float4(0,0,0,1);";
    std::string candidate=source;
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos ||
        candidate.find(replacement)!=std::string::npos || candidate.find("refractionBase")!=std::string::npos) return false;
    candidate.replace(position,marker.size(),replacement);
    result=std::move(candidate);
    return true;
}
