// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_uv_folded_frame.h"

namespace firedodo_native {
struct WaterUvLoadFrameTrace {
    std::uint64_t covered=0,changedDepth=0;
    double maxDepthDelta=0;
    bool complete=false;
};
// Evidence = calculated Z, consumed depth, explicit bottom-origin integer X/Y.
// Validate every owned pixel against the actual uploaded scene floats, not RGB.
// A hardware SampleLevel/Load difference is an observation, never a failed gate.
inline bool inspectWaterUvLoadFrame(unsigned width,unsigned height,bool floorDepth,
    const std::array<std::vector<float>,5>& inactive,
    const std::vector<std::array<float,4>>& evidence,const std::vector<float>& scene,
    bool retired,WaterUvLoadFrameTrace& result) {
    result={};
    if(!retired || !width || !height || width>4096 || height>4096) return false;
    const auto pixels=std::size_t(width)*height;
    if(evidence.size()!=pixels || scene.size()!=pixels) return false;
    for(const auto& plane:inactive) if(plane.size()!=pixels*4) return false;
    WaterUvLoadFrameTrace trace;
    for(std::size_t p=0;p<pixels;++p) {
        const auto at=p*4; const auto& e=evidence[p];
        for(float v:e) if(!std::isfinite(v)) return false;
        if(inactive[4][at]==0) {
            for(float v:e) if(v!=0) return false;
            continue;
        }
        const float u=inactive[1][at],v=inactive[1][at+1],sampled=inactive[2][at+2];
        if(!std::isfinite(u) || !std::isfinite(v) || !std::isfinite(sampled) ||
            sampled<0 || sampled>1) return false;
        // Deliberate float32 multiply, matching the precise GPU calculation.
        const float sx=std::clamp(u,0.f,1.f)*float(width),sy=std::clamp(v,0.f,1.f)*float(height);
        const unsigned x=unsigned(std::clamp(int(std::floor(sx)),0,int(width)-1));
        const unsigned y=unsigned(std::clamp(int(std::floor(sy)),0,int(height)-1));
        if(e[2]!=float(x) || e[3]!=float(y)) return false;
        const float expected=floorDepth?scene[std::size_t(y)*width+x]:sampled;
        if(!std::isfinite(expected) || expected<0 || expected>1 ||
            std::memcmp(&e[1],&expected,sizeof(float))!=0) return false;
        ++trace.covered;
        trace.changedDepth+=e[1]!=sampled;
        trace.maxDepthDelta=std::max(trace.maxDepthDelta,std::abs(double(e[1])-sampled));
    }
    trace.complete=true; result=trace; return true;
}
}
