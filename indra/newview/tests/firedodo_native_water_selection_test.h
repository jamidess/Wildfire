// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_compute_fixture.h"
#include "../firedodo_native_water_selection.h"
#include <array>
#include <vector>

namespace firedodo_native_test
{
inline void runProductionWaterSelection(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using I4=std::array<int,4>; using F4=std::array<float,4>;
    struct Input { I4 meta; F4 position; std::array<I4,40> identities;
        std::array<F4,40> spheres; std::array<int,128> neighbors; };
    struct Output { int count; std::array<int,34> selected; };
    const auto base=[](int count) {
        Input i{}; i.meta={{count,1,3,0}};
        for(auto& id:i.identities) id={{0,-1,0,0}};
        for(auto& sphere:i.spheres) sphere={{0,0,0,10}};
        return i; };
    std::vector<Input> cases;
    cases.push_back(base(4)); // only automatic, duplicate void after fallback
    cases.push_back(base(4)); cases.back().identities[2][3]=1; // manual before auto
    cases.push_back(base(4)); cases.back().identities[2][3]=-1; // box plus void
    cases.push_back(base(4)); cases.back().identities[2][3]=1;
    cases.back().spheres[2]={{20,0,0,1}}; // manual outside -> automatic fallback
    cases.push_back(base(4)); for(auto& s:cases.back().spheres) s={{20,0,0,1}};
    cases.push_back(base(4)); cases.back().meta[2]=0; // REFMAP_LEVEL=0 -> void twice
    cases.push_back(base(5)); cases.back().identities[1]={{0,0,3,1}};
    cases.back().identities[3][3]=1; cases.back().identities[4][3]=-1;
    cases.back().neighbors[0]=2; cases.back().neighbors[1]=3; cases.back().neighbors[2]=4;
    cases.push_back(base(5)); cases.back().identities[1]={{0,0,3,0}};
    cases.back().identities[3][3]=-1;
    cases.back().neighbors[0]=2; cases.back().neighbors[1]=3; cases.back().neighbors[2]=4;
    // First pass finds the box while skipping automatic first/second probes.
    cases.push_back(base(5)); cases.back().identities[1]={{0,0,0,1}};
    cases.push_back(base(5)); cases.back().meta[1]=3;
    cases.back().identities[2][3]=1; // bucket skips the manual sphere
    cases.push_back(base(5)); cases.back().meta[1]=6;
    cases.push_back(base(1));
    cases.push_back(base(4)); cases.back().identities[2][3]=-1;
    cases.back().position={{1,0,0,0}}; // inclusive box boundary
    cases.push_back(cases.back()); cases.back().position[0]=1.001f;
    cases.push_back(base(4)); cases.back().identities[2][3]=1;
    cases.back().position={{10,0,0,0}}; // inclusive sphere boundary
    cases.push_back(cases.back()); cases.back().position[0]=10.001f;
    cases.push_back(base(40)); // bounded dense automatic scan, 32 + two voids
    cases.push_back(base(40));
    cases.back().identities[1]={{0,0,38,1}};
    for(int n=0;n<38;++n) { cases.back().neighbors[n]=n+2;
        cases.back().identities[n+2][3]=1; }
    cases.push_back(base(4)); cases.back().identities[2][3]=-1;
    cases.back().spheres[2]={{20,0,0,10}}; // outside box, inside automatic spheres
    cases.push_back(base(4)); cases.back().meta[2]=1;
    cases.push_back(base(4)); cases.back().meta[2]=2;
    const std::string shader=std::string(R"(
struct Input { int4 meta; float4 position; int4 identities[40]; float4 spheres[40]; int neighbors[128]; };
struct Output { int count; int selected[34]; };
StructuredBuffer<Input> inputs:register(t0); RWStructuredBuffer<Output> outputs:register(u0);
static uint fixture;
int4 probeI4(uint unused,int index) { return inputs[fixture].identities[index]; }
int waterProbeNeighbor(int block,int index) { return inputs[fixture].neighbors[block*4+index]; }
bool probeContains(int index,float3 position,inout bool automatic) {
    int priority=inputs[fixture].identities[index].w;
    float4 sphere=inputs[fixture].spheres[index]; float3 delta=position-sphere.xyz;
    if(priority<0) { if(any(abs(delta)>1)) return false; automatic=false; return true; }
    if(priority==0 && !automatic) return false;
    return dot(delta,delta)<=sphere.w*sphere.w; }
)")+firedodo_native::nativeWaterSelectionShader()+R"(
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) {
    fixture=id.x; Input i=inputs[id.x]; Output o;
    o.count=productionWaterSelectProbes(i.position.xyz,i.meta.x,i.meta.y,i.meta.z,o.selected);
    outputs[id.x]=o; }
)";
    const auto actual=computeFixture<Input,Output>(device,queue,shader,cases);
    for(std::size_t index=0;index<cases.size();++index) {
        const auto& i=cases[index]; std::vector<int> expected; bool automatic=false;
        const auto contains=[&](int probe) {
            const auto& s=i.spheres[probe]; const int priority=i.identities[probe][3];
            double d2=0; bool inBox=true;
            for(unsigned k=0;k<3;++k) { double d=double(i.position[k])-s[k];
                d2+=d*d; inBox=inBox && std::abs(d)<=1; }
            if(priority<0) { if(!inBox) return false; automatic=false; return true; }
            return (priority!=0 || automatic) && d2<=double(s[3])*s[3]; };
        const auto pre=[&]() {
            if(i.meta[2]==0) { expected.push_back(0); return; }
            for(int probe=i.meta[1];probe<i.meta[0] && expected.size()<32;++probe) {
                if(!contains(probe)) continue;
                expected.push_back(probe); const auto& identity=i.identities[probe];
                if(identity[1]>=0) {
                    for(int n=0;n<identity[2] && expected.size()<32;++n) {
                        int neighbor=i.neighbors[identity[1]*4+n];
                        if(contains(neighbor)) expected.push_back(neighbor); }
                    break; }
            }
            if(automatic) expected.push_back(0); };
        pre(); if(expected.empty()) { automatic=true; pre(); }
        expected.push_back(0);
        require(actual[index].count==static_cast<int>(expected.size()),"production water selection count oracle");
        for(unsigned selected=0;selected<expected.size();++selected)
            require(actual[index].selected[selected]==expected[selected],"production water ordered selection oracle");
    }
    require(actual[0].count==5 && actual[0].selected[3]==0 && actual[0].selected[4]==0,
        "automatic fallback preserves duplicate void weight");
    require(actual[1].count==2 && actual[1].selected[0]==2 && actual[1].selected[1]==0,
        "manual-first water selection excludes automatic spheres");
    require(actual[16].count==34 && actual[17].count==33,
        "dense and neighbor selection retain reserved void slots without out-of-bounds writes");
    std::cout<<"[PASS] Production water selection: 21 CPU/GPU ordered-list oracles, manual-first/indoor fallback, boxes, neighbors, buckets, level zero and bounded duplicate void slots"<<std::endl;
}
}
