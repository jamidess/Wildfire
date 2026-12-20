// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water_vertex_output.h"
#include <cmath>
#include <cstring>
#include <vector>
#include <utility>

namespace firedodo_native {
// Observed IDs are anchored to the no-GS interpolation replay. Original SO
// classifies conservative fallback only; it does not observe inserted-GS gates.
struct WaterUvOwnerTrace {
    std::vector<unsigned char> originalSOFallback;
    std::uint64_t changedPixels=0,covered=0,clippedPixels=0;
    bool exact=false,complete=false;
};
inline bool makeWaterUvOwnerTrace(const std::vector<float>& baseline,const std::vector<float>& candidate,
    const std::vector<WaterDraw>& draws,const std::vector<NativeWaterVertexOutput>& vertices,
    std::uint32_t extentWidth,std::uint32_t extentHeight,bool retired,WaterUvOwnerTrace& result) {
    result={};
    if(!retired || !extentWidth || !extentHeight || extentWidth>4096 || extentHeight>4096 ||
        baseline.size()!=std::size_t(extentWidth)*extentHeight*4 || baseline.size()!=candidate.size() ||
        vertices.empty() || vertices.size()%3 || draws.empty()) return false;
    const auto decode=[&](const std::vector<float>& values,std::size_t at,std::size_t& primitive) {
        for(unsigned c=0;c<4;++c) if(!std::isfinite(values[at+c])) return false;
        const float id=values[at+2],drawId=values[at+3];
        if(id==0) { primitive=vertices.size()/3; return drawId==0; }
        if(id<=0 || id!=std::floor(id) || id>float(vertices.size()/3) || drawId<=0 ||
            drawId!=std::floor(drawId) || drawId>float(draws.size())) return false;
        primitive=std::size_t(id)-1;
        const auto& draw=draws[std::size_t(drawId)-1];
        return draw.firstIndex%3==0 && draw.indexCount%3==0 && draw.indexCount>0 &&
            primitive>=draw.firstIndex/3 && primitive-draw.firstIndex/3<draw.indexCount/3;
    };
    WaterUvOwnerTrace trace;
    trace.originalSOFallback.resize(std::size_t(extentWidth)*extentHeight);
    for(std::size_t p=0;p<trace.originalSOFallback.size();++p) {
        const auto at=p*4;
        std::size_t primitive=0,other=0;
        if(!decode(baseline,at,primitive) || !decode(candidate,at,other)) return false;
        trace.changedPixels+=std::memcmp(&baseline[at+2],&candidate[at+2],2*sizeof(float))!=0;
        if(primitive==vertices.size()/3) continue;
        ++trace.covered; bool clipped=false;
        for(unsigned v=0;v<3;++v) {
            const auto& clip=vertices[primitive*3+v].clip;
            for(float component:clip) if(!std::isfinite(component)) return false;
            clipped=clipped || !(clip[3]>0 && std::abs(clip[0])<clip[3] &&
                std::abs(clip[1])<clip[3] && clip[2]>0 && clip[2]<clip[3]);
        }
        trace.originalSOFallback[p]=clipped?1:0; trace.clippedPixels+=clipped;
    }
    trace.exact=trace.changedPixels==0 && trace.covered>0; trace.complete=true;
    result=std::move(trace); return true;
}
} // namespace firedodo_native
