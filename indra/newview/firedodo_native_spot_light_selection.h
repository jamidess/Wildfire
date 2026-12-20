// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstddef>
#include <limits>

namespace firedodo_native
{
struct NativeSpotLightSelection
{
    static constexpr std::size_t none=std::numeric_limits<std::size_t>::max();
    bool selected=false;
    std::size_t selectedOrdinal=none;
    int channel=-1;
    std::size_t visitedPrefix=0;
    std::size_t attemptedShadowed=0;
    std::size_t attemptedOrdinary=0;
    std::size_t rejected=0;
};

struct NativeSpotLightCollection
{
    std::size_t visitedPrefix=0;
    std::size_t attemptedShadowed=0;
    std::size_t attemptedOrdinary=0;
    std::size_t admitted=0;
    std::size_t admittedShadowed=0;
    std::size_t admittedOrdinary=0;
    std::size_t rejected=0;
};

// Aggregate capture keeps the exact source prefix and source order. The
// admission callback owns asset deduplication, byte limits and complete light
// validation; rejecting one light never changes the classification or retries
// that shadowed light against an unrelated unshadowed plane.
template<class Iterator,class Classify,class Admit>
NativeSpotLightCollection collectNativeSpotLights(Iterator first,Iterator last,
    std::size_t limit,Classify classify,Admit admit)
{
    NativeSpotLightCollection result;
    for(auto iter=first;iter!=last && result.visitedPrefix<limit;
        ++iter,++result.visitedPrefix)
    {
        const int channel=classify(*iter);
        const bool shadowed=channel==2 || channel==3;
        if(!shadowed && channel!=-1) continue;
        if(shadowed) ++result.attemptedShadowed;
        else ++result.attemptedOrdinary;
        if(!admit(*iter,channel)) { ++result.rejected; continue; }
        ++result.admitted;
        if(shadowed) ++result.admittedShadowed;
        else ++result.admittedOrdinary;
    }
    return result;
}

// Classification observes metadata only: -2 (or any unsupported class) skips,
// -1 is an ordinary spotlight, and 2/3 are the current shadow slots. Admission
// must validate and publish a complete owned one-light packet before returning
// true. Every source occurrence counts against the same prefix in both phases;
// an invalid shadow candidate is never retried as an ordinary spotlight.
template<class Iterator,class Classify,class Admit>
NativeSpotLightSelection selectNativeSpotLight(Iterator first,Iterator last,
    std::size_t limit,bool prioritizeShadowed,Classify classify,Admit admit)
{
    NativeSpotLightSelection result;
    const unsigned phases=prioritizeShadowed?2u:1u;
    for(unsigned phase=0;phase<phases;++phase)
    {
        std::size_t ordinal=0;
        for(auto iter=first;iter!=last && ordinal<limit;++iter,++ordinal)
        {
            if(result.visitedPrefix<ordinal+1) result.visitedPrefix=ordinal+1;
            const int channel=classify(*iter);
            const bool shadowed=channel==2 || channel==3;
            if(!shadowed && channel!=-1) continue;
            if(prioritizeShadowed && ((phase==0)!=shadowed)) continue;
            if(shadowed) ++result.attemptedShadowed;
            else ++result.attemptedOrdinary;
            if(!admit(*iter,channel)) { ++result.rejected; continue; }
            result.selected=true;
            result.selectedOrdinal=ordinal;
            result.channel=channel;
            return result;
        }
    }
    return result;
}
}
