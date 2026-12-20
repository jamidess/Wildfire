// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstring>
#include <string>
#include <utility>

// Offline source-shape controls only. No arithmetic, semantics, macros or flags
// are changed. Measure compiled signatures/whole streams; source order is not
// a guarantee of machine instruction order or physical register lifetimes.
inline bool waterOfflineOutputShapePolicy(const char* policy) {
    return policy && (std::strcmp(policy,"observer-field-order")==0 ||
        std::strcmp(policy,"observer-export-order")==0);
}
inline bool waterOfflineOutputShape(const char* source,const char* policy,std::string& result) {
    result.clear();
    if(!source || !waterOfflineOutputShapePolicy(policy)) return false;
    std::string candidate=source;
    if(std::strcmp(policy,"observer-field-order")==0) {
        const std::string marker="float4 termDirect:SV_Target4; float4 termReflection:SV_Target5;";
        const auto position=candidate.find(marker);
        if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos)
            return false;
        candidate.replace(position,marker.size(),
            "float4 termReflection:SV_Target5; float4 termDirect:SV_Target4;");
    } else {
        const std::string direct="#if WATER_OBSERVER_EXPORT_MASK & 2\n";
        const std::string reflection="#if WATER_OBSERVER_EXPORT_MASK & 4\n";
        const std::string next="#if WATER_OBSERVER_EXPORT_MASK & 8\n";
        const auto begin=candidate.find(direct),middle=candidate.find(reflection),end=candidate.find(next);
        if(begin==std::string::npos || middle==std::string::npos || end==std::string::npos ||
            begin>=middle || middle>=end || candidate.find(direct,begin+direct.size())!=std::string::npos ||
            candidate.find(reflection,middle+reflection.size())!=std::string::npos ||
            candidate.find(next,end+next.size())!=std::string::npos) return false;
        // Swap two complete adjacent conditional blocks, retaining nested
        // component selection and every original character within each block.
        const std::string replacement=candidate.substr(middle,end-middle)+candidate.substr(begin,middle-begin);
        candidate.replace(begin,end-begin,replacement);
    }
    result=std::move(candidate);
    return true;
}
