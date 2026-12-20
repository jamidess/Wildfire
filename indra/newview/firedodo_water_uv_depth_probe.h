// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_depth_probe.h"

namespace firedodo_native {
// Eight rows per point: literal original/UV/cross Load, center/cross control,
// then both addressed 3x3 neighborhoods. Two points fit the existing 3x17 probe.
struct WaterUvDepthControl {
    std::array<WaterDepthInputs,8> inputs{};
    std::array<float,2> rasterDepth{};
    unsigned width=0,height=0;
    bool complete=false;
};
inline int waterUvDepthAddress(int i,int extent,WaterSceneAddress mode) {
    if(mode==WaterSceneAddress::Clamp) return std::clamp(i,0,extent-1);
    const int period=mode==WaterSceneAddress::Repeat?extent:extent*2;
    i=((i%period)+period)%period;
    return i<extent?i:period-1-i;
}
inline bool makeWaterUvDepthControl(const WaterRefractionPacket& original,
    const WaterRefractionPacket& candidate,unsigned width,unsigned height,
    const WaterSceneSampler& sampler,WaterUvDepthControl& result) {
    result={};
    if(sampler.filter!=WaterSceneFilter::Point) return false;
    WaterDepthInputs a{},b{};
    if(!makeWaterDepthInputs(original,width,height,sampler,a) ||
       !makeWaterDepthInputs(candidate,width,height,sampler,b)) return false;
    WaterUvDepthControl control;
    control.width=width; control.height=height;
    control.rasterDepth={original[2][2],candidate[2][2]};
    control.inputs[0]={a[2],b[2],{b[2][0],b[2][1],a[2][2],a[2][3]}};
    control.inputs[1][0]={(a[2][2]+.5f)/width,(a[2][3]+.5f)/height,a[2][2],a[2][3]};
    control.inputs[1][1]={(b[2][2]+.5f)/width,(b[2][3]+.5f)/height,b[2][2],b[2][3]};
    control.inputs[1][2]={a[2][0],a[2][1],b[2][2],b[2][3]};
    for(unsigned mode=0;mode<2;++mode) {
        const auto& input=mode?b[2]:a[2];
        for(unsigned n=0;n<9;++n) {
            const int x=waterUvDepthAddress(int(input[2])+int(n%3)-1,int(width),sampler.u);
            const int y=waterUvDepthAddress(int(input[3])+int(n/3)-1,int(height),sampler.v);
            control.inputs[2+mode*3+n/3][n%3]={input[0],input[1],float(x),float(y)};
        }
    }
    for(const auto& row:control.inputs) if(!validWaterDepthInputs(row,width,height)) return false;
    control.complete=true; result=control; return true;
}
struct WaterUvDepthTrace {
    std::array<bool,2> rasterExact{},floorMatches{},centerExact{};
    std::array<unsigned,2> matchingLocalTexels{};
    std::array<std::array<unsigned,2>,2> uniqueLocalMatch{};
    bool loadsCpuExact=false,repeatedSamplesExact=false,complete=false;
};
inline bool inspectWaterUvDepthControl(const WaterUvDepthControl& control,
    const std::array<WaterDepthSamples,8>& samples,const std::vector<float>& source,
    bool retiredPriorControlsExact,WaterUvDepthTrace& result) {
    result={};
    if(!retiredPriorControlsExact || !control.complete || !control.width || !control.height ||
        control.width>4096 || control.height>4096 ||
        source.size()!=std::size_t(control.width)*control.height) return false;
    const auto equal=[](float a,float b) { return std::memcmp(&a,&b,sizeof(float))==0; };
    WaterUvDepthTrace trace; trace.loadsCpuExact=true; trace.repeatedSamplesExact=true;
    for(unsigned row=0;row<8;++row) {
        if(!validWaterDepthInputs(control.inputs[row],control.width,control.height) ||
           !validWaterDepthSamples(samples[row])) return false;
        for(unsigned column=0;column<3;++column) {
            const auto& input=control.inputs[row][column];
            const float depth=source[std::size_t(input[3])*control.width+unsigned(input[2])];
            if(!std::isfinite(depth) || depth<0 || depth>1) return false;
            trace.loadsCpuExact=trace.loadsCpuExact && equal(samples[row][column][1],depth);
            if(row>=2) trace.repeatedSamplesExact=trace.repeatedSamplesExact &&
                equal(samples[row][column][0],samples[0][row>=5?1:0][0]);
        }
    }
    trace.repeatedSamplesExact=trace.repeatedSamplesExact && equal(samples[0][2][0],samples[0][1][0]) &&
        equal(samples[1][2][0],samples[0][0][0]);
    for(unsigned mode=0;mode<2;++mode) {
        trace.rasterExact[mode]=equal(control.rasterDepth[mode],samples[0][mode][0]);
        trace.floorMatches[mode]=equal(samples[0][mode][0],samples[0][mode][1]);
        trace.centerExact[mode]=equal(samples[1][mode][0],samples[1][mode][1]);
        std::array<std::size_t,9> visited{}; unsigned count=0;
        for(unsigned n=0;n<9;++n) {
            const unsigned row=2+mode*3+n/3,column=n%3;
            const auto& input=control.inputs[row][column];
            const auto index=std::size_t(input[3])*control.width+unsigned(input[2]);
            if(std::find(visited.begin(),visited.begin()+count,index)!=visited.begin()+count) continue;
            visited[count++]=index;
            if(equal(samples[row][column][1],samples[0][mode][0])) {
                ++trace.matchingLocalTexels[mode];
                trace.uniqueLocalMatch[mode]={unsigned(input[2]),unsigned(input[3])};
            }
        }
        if(trace.matchingLocalTexels[mode]!=1) trace.uniqueLocalMatch[mode]={};
    }
    // Floor mismatch is an OBSERVATION, not a failed control or an invented
    // address. Equal depth values cannot independently identify a texel ID.
    if(!trace.loadsCpuExact || !trace.repeatedSamplesExact || !trace.rasterExact[0] ||
       !trace.rasterExact[1] || !trace.centerExact[0] || !trace.centerExact[1]) return false;
    trace.complete=true; result=trace; return true;
}
} // namespace firedodo_native
