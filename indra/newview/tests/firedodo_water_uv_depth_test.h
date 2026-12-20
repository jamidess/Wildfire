// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_uv_depth_probe.h"

inline void runWaterUvDepthAdmission() {
    using namespace firedodo_native;
    constexpr unsigned w=5,h=3;
    std::vector<float> source(w*h);
    for(unsigned i=0;i<source.size();++i) source[i]=.1f+.01f*i;
    WaterSceneSampler sampler; sampler.filter=WaterSceneFilter::Point;
    WaterRefractionPacket a{},b{};
    a[3][3]=b[3][3]=1;
    a[1]={std::nextafter(.4f,0.f),.5f,0,0}; b[1]={std::nextafter(.4f,1.f),.5f,0,0};
    a[2][2]=source[6]; b[2][2]=source[7];
    WaterUvDepthControl control;
    require(makeWaterUvDepthControl(a,b,w,h,sampler,control) && control.complete &&
        control.inputs[0][0][2]==1 && control.inputs[0][1][2]==2 &&
        control.inputs[0][2][2]==1 && control.inputs[1][2][2]==2,
        "UV depth pair preserves literal float32 UV and opposite/cross Loads at non-square X boundary");
    const auto mock=[](const WaterUvDepthControl& c,const std::vector<float>& data) {
        std::array<WaterDepthSamples,8> samples{};
        for(unsigned row=0;row<8;++row) for(unsigned column=0;column<3;++column) {
            const auto& in=c.inputs[row][column];
            const float load=data[std::size_t(in[3])*c.width+unsigned(in[2])];
            const float sample=row==0?c.rasterDepth[column==0?0:1]:
                row==1?(column<2?load:c.rasterDepth[0]):c.rasterDepth[row<5?0:1];
            samples[row][column]={sample,load,0,1};
        }
        return samples;
    };
    auto samples=mock(control,source); WaterUvDepthTrace trace;
    require(inspectWaterUvDepthControl(control,samples,source,true,trace) && trace.complete &&
        trace.floorMatches==std::array<bool,2>{true,true} && trace.matchingLocalTexels==std::array<unsigned,2>{1,1} &&
        trace.uniqueLocalMatch==std::array<std::array<unsigned,2>,2>{{{1,1},{2,1}}},
        "unique local depth value is evidence within each addressed neighborhood only");
    auto shifted=control; shifted.rasterDepth[0]=source[7];
    require(inspectWaterUvDepthControl(shifted,mock(shifted,source),source,true,trace) &&
        !trace.floorMatches[0] && trace.floorMatches[1] && trace.uniqueLocalMatch[0]==std::array<unsigned,2>{2,1},
        "floor mismatch is published observation, not rejected or declared an actual texel ID");
    auto flat=source; std::fill(flat.begin(),flat.end(),.25f);
    auto ambiguous=control; ambiguous.rasterDepth={.25f,.25f};
    require(inspectWaterUvDepthControl(ambiguous,mock(ambiguous,flat),flat,true,trace) &&
        trace.matchingLocalTexels==std::array<unsigned,2>{9,9} &&
        trace.uniqueLocalMatch==std::array<std::array<unsigned,2>,2>{},"equal depths never synthesize uniqueness");
    const auto reject=[&](const WaterUvDepthControl& c,const std::array<WaterDepthSamples,8>& s,
        const std::vector<float>& data,bool retired=true) {
        trace.complete=true; trace.loadsCpuExact=true;
        require(!inspectWaterUvDepthControl(c,s,data,retired,trace) && !trace.complete && !trace.loadsCpuExact,
            "failed UV depth control clears every published field");
    };
    reject(control,samples,source,false);
    auto bad=samples; bad[4][2][1]=std::nextafter(bad[4][2][1],1.f); reject(control,bad,source);
    bad=samples; bad[6][1][0]+=.01f; reject(control,bad,source);
    bad=samples; bad[1][0][0]+=.01f; reject(control,bad,source);
    bad=samples; bad[0][0][0]+= .01f; reject(control,bad,source);
    bad=samples; bad[2][1][3]=0; reject(control,bad,source);
    auto invalid=control; invalid.complete=false; reject(invalid,samples,source);
    invalid=control; invalid.inputs[3][0][2]=1.5f; reject(invalid,samples,source);
    auto shortSource=source; shortSource.pop_back(); reject(control,samples,shortSource);
    auto badSource=source; badSource[6]=std::numeric_limits<float>::quiet_NaN(); reject(control,samples,badSource);
    sampler.filter=WaterSceneFilter::Linear;
    require(!makeWaterUvDepthControl(a,b,w,h,sampler,invalid) && !invalid.complete,"linear depth is unsupported, not silently point sampled");
    sampler.filter=WaterSceneFilter::Point;
    for(auto mode:{WaterSceneAddress::Clamp,WaterSceneAddress::Repeat,WaterSceneAddress::Mirror}) {
        sampler.u=sampler.v=mode;
        a[1]={-1.2f,2.3f,0,0}; b[1]={1.4f,-2.1f,0,0};
        require(makeWaterUvDepthControl(a,b,w,h,sampler,invalid),"out-of-range UV addressed neighborhoods remain valid");
        for(const auto& row:invalid.inputs) require(validWaterDepthInputs(row,w,h),"all wrapped integer Loads in range");
    }
    require(waterUvDepthAddress(-1,5,WaterSceneAddress::Clamp)==0 &&
        waterUvDepthAddress(-1,5,WaterSceneAddress::Repeat)==4 &&
        waterUvDepthAddress(-1,5,WaterSceneAddress::Mirror)==0 &&
        waterUvDepthAddress(5,5,WaterSceneAddress::Mirror)==4,"integer neighborhood edge addressing independent oracle");
    std::cout<<"[PASS] UV depth CPU controls: non-square near-boundary/cross requests, unique versus repeated value evidence, observable floor mismatch, all exact sample/Load/center gates, finite/marker/size/retirement rejection and three address modes"<<std::endl;
}
