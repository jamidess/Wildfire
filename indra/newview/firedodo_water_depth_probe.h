// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_refraction_probe.h"
#include "firedodo_native_water_sampling.h"
#include <algorithm>
#include <vector>
#include <cstring>

namespace firedodo_native
{
// Reference, clamped warp, and post-fade/pre-guard warp. Each input contains
// literal float32 UV.xy and integer texel.xy; outputs are sampled/fetched depth,
// reserved zero, coverage marker one. Exact fetch does not depend on filtering.
using WaterDepthInputs=std::array<std::array<float,4>,3>;
using WaterDepthSamples=std::array<std::array<float,4>,3>;
inline bool validWaterDepthInputs(const WaterDepthInputs& inputs,unsigned width,unsigned height)
{
    if(!width || !height || width>4096 || height>4096) return false;
    for(const auto& p:inputs) {
        for(float v:p) if(!std::isfinite(v)) return false;
        if(p[2]<0 || p[3]<0 || p[2]>=width || p[3]>=height ||
           std::floor(p[2])!=p[2] || std::floor(p[3])!=p[3]) return false;
    }
    return true;
}
inline bool validWaterDepthSamples(const WaterDepthSamples& samples)
{
    for(const auto& p:samples) {
        for(float v:p) if(!std::isfinite(v)) return false;
        if(p[0]<0 || p[0]>1 || p[1]<0 || p[1]>1 || p[2]!=0 || p[3]!=1) return false;
    }
    return true;
}
// Request carries the certified sampler/format/extent from the original GL
// observation. A separate literal replay fills samples transactionally, without
// claiming to reproduce the production expression's coordinate arithmetic.
struct WaterLiteralDepthObservation
{
    WaterDepthInputs inputs{};
    WaterDepthSamples samples{};
    unsigned format=0,width=0,height=0;
    WaterSceneSampler sampler;
    bool complete=false;
    bool valid() const { return complete && format && sampler.valid() &&
        validWaterDepthInputs(inputs,width,height) && validWaterDepthSamples(samples); }
};
inline bool makeWaterDepthInputs(const WaterRefractionPacket& stages,unsigned width,unsigned height,
    const WaterSceneSampler& sampler,WaterDepthInputs& result)
{
    result={};
    if(!validWaterRefractionPacket(stages) || !sampler.valid() || !width || !height ||
       width>4096 || height>4096) return false;
    WaterDepthInputs candidate{};
    for(unsigned sample=0;sample<3;++sample) for(unsigned axis=0;axis<2;++axis) {
        const float uv=stages[sample==2?1:0][axis+(sample==1?2:0)];
        candidate[sample][axis]=uv;
        double addressed=uv;
        const auto wrap=axis==0?sampler.u:sampler.v;
        if(wrap==WaterSceneAddress::Repeat) addressed-=std::floor(addressed);
        else if(wrap==WaterSceneAddress::Mirror) {
            addressed-=std::floor(addressed/2)*2;
            if(addressed>1) addressed=2-addressed;
        } else addressed=std::clamp(addressed,0.,1.);
        const unsigned extent=axis==0?width:height;
        candidate[sample][axis+2]=static_cast<float>(std::min(double(extent-1),std::floor(addressed*extent)));
    }
    if(!validWaterDepthInputs(candidate,width,height)) return false;
    result=candidate; return true;
}
struct WaterDepthSelectionEvidence
{
    std::array<unsigned,2> expected{},uniqueLocalMatch{};
    float expectedDepth=0;
    unsigned matchingLocalTexels=0;
    bool expectedMatches=false;
    std::array<std::array<unsigned,2>,9> localTexels{};
    std::array<float,9> localDepths{};
    unsigned localCount=0;
};
// Value evidence in an addressed 3x3 neighborhood, not a texture-coordinate tag.
// Repeated equal depths cannot identify the selected texel. No global uniqueness claim.
inline bool waterDepthSelectionEvidence(const std::array<float,2>& uv,float sampled,
    unsigned width,unsigned height,const WaterSceneSampler& sampler,
    const std::vector<float>& source,WaterDepthSelectionEvidence& result)
{
    result={};
    if(sampler.filter!=WaterSceneFilter::Point || !std::isfinite(sampled) || sampled<0 || sampled>1 ||
       source.size()!=std::size_t(width)*height) return false;
    WaterRefractionPacket stages{};
    stages[0]={uv[0],uv[1],uv[0],uv[1]}; stages[1]={uv[0],uv[1],uv[0],uv[1]}; stages[3][3]=1;
    WaterDepthInputs inputs{};
    if(!makeWaterDepthInputs(stages,width,height,sampler,inputs)) return false;
    WaterDepthSelectionEvidence candidate;
    candidate.expected={unsigned(inputs[0][2]),unsigned(inputs[0][3])};
    candidate.expectedDepth=source[std::size_t(candidate.expected[1])*width+candidate.expected[0]];
    const auto equal=[](float a,float b) { return std::memcmp(&a,&b,sizeof(float))==0; };
    const auto address=[](int i,int extent,WaterSceneAddress mode) {
        if(mode==WaterSceneAddress::Clamp) return std::clamp(i,0,extent-1);
        const int period=mode==WaterSceneAddress::Repeat?extent:extent*2;
        i=((i%period)+period)%period;
        return i<extent?i:period-1-i;
    };
    std::array<std::size_t,9> visited{}; unsigned count=0;
    for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) {
        const unsigned x=address(int(candidate.expected[0])+dx,int(width),sampler.u);
        const unsigned y=address(int(candidate.expected[1])+dy,int(height),sampler.v);
        const std::size_t index=std::size_t(y)*width+x;
        if(std::find(visited.begin(),visited.begin()+count,index)!=visited.begin()+count) continue;
        visited[count++]=index;
        const float depth=source[index];
        if(!std::isfinite(depth) || depth<0 || depth>1) return false;
        candidate.localTexels[candidate.localCount]={x,y};
        candidate.localDepths[candidate.localCount++]=depth;
        if(equal(depth,sampled)) { ++candidate.matchingLocalTexels; candidate.uniqueLocalMatch={x,y}; }
    }
    candidate.expectedMatches=equal(candidate.expectedDepth,sampled);
    if(candidate.matchingLocalTexels!=1) candidate.uniqueLocalMatch={};
    result=candidate; return true;
}
}
