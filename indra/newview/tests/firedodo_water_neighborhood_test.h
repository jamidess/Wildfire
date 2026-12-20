// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_neighborhood_probe.h"
static void runWaterNeighborhoodAdmission() {
    using namespace firedodo_native;
    WaterFrameStageTrace frame; frame.complete=true;
    frame.worstLostCoverage.valid=true; frame.worstLostCoverage.x=10; frame.worstLostCoverage.y=10;
    frame.candidateWorst=frame.worstLostCoverage;
    frame.baselineWorst.valid=true; frame.baselineWorst.x=25; frame.baselineWorst.y=25;
    frame.regressionLocations=8;
    for(unsigned i=0;i<8;++i) { auto& p=frame.largestRegressions[i]; p.valid=true; p.x=i; p.y=2; }
    WaterNeighborhoodSelection selection;
    require(selectWaterNeighborhood(frame,30,30,selection) && selection.count==17 && selection.omitted==1 &&
        selection.points[0].x==10 && selection.points[0].y==10 && selection.points[0].roles==5 &&
        selection.points[9].roles==2 && selection.lostCoverageAnchor,
        "lost coverage first, 3x3 neighbors, role deduplication, original maximum and explicit 17-point cap");
    frame.worstLostCoverage={}; frame.baselineWorst={}; frame.regressionLocations=0;
    frame.candidateWorst.x=0; frame.candidateWorst.y=0;
    require(selectWaterNeighborhood(frame,30,20,selection) && selection.count==4 && !selection.lostCoverageAnchor,
        "corner neighborhood clips without borrowing or clamping duplicate pixels");
    frame.candidateWorst.x=30;
    require(!selectWaterNeighborhood(frame,30,20,selection) && !selection.complete && !selection.count,
        "invalid selection clears all publication");
    frame.candidateWorst.x=0; frame.complete=false;
    require(!selectWaterNeighborhood(frame,30,20,selection),"incomplete full-frame observation cannot select replay points");
    frame.complete=true; frame.regressionLocations=9;
    require(!selectWaterNeighborhood(frame,30,20,selection),"invalid regression count rejects");
    frame.regressionLocations=1;
    frame.largestRegressions[0]={};
    require(!selectWaterNeighborhood(frame,30,20,selection),"unavailable ranked location rejects");
    WaterPrimitiveStageSample sample; sample.complete=true; sample.depth=.4f; sample.color={.1f,.2f,.3f,1};
    sample.packet[1]={0,0,3,2}; sample.packet[3]={0,0,1,1}; sample.packet[4]={.2f,.3f,.4f,1};
    std::vector<WaterDraw> draws(2); draws[0].indexCount=6; draws[1].firstIndex=6; draws[1].indexCount=3;
    std::vector<NativeWaterVertexOutput> vertices(9); for(auto& v:vertices) v.clip={0,0,.5f,1};
    const auto original=sample;
    WaterNeighborhoodTrace trace;
    const auto check=[&](const WaterPrimitiveStageSample& s,bool retired=true) {
        trace.complete=true; trace.ownership.complete=true;
        const bool ok=makeWaterNeighborhoodTrace(s,s.color,s.depth,draws,vertices,retired,trace);
        require(ok==trace.complete && (ok || !trace.ownership.complete),"failed native-only observer clears owner publication");
        return ok;
    };
    require(check(sample) && trace.covered && trace.ownership.primitive==2 && trace.ownership.draw==1 &&
        trace.ownership.localPrimitive==0 && !trace.originalSOClipped,"native-only two-draw owner and original SO classification");
    vertices[6].clip[0]=2;
    require(check(sample) && trace.originalSOClipped,"original clipped SO remains observation, not candidate-owner rejection");
    vertices[6].clip[0]=0;
    require(!check(sample,false),"unretired or inexact full replay never publishes neighborhood evidence");
    require(!makeWaterNeighborhoodTrace(sample,{.2f,.2f,.3f,1},sample.depth,draws,vertices,true,trace) && !trace.complete,
        "selected RGBA must match original paired capture bit-exactly");
    sample.depth=-0.f;
    require(!makeWaterNeighborhoodTrace(sample,sample.color,0.f,draws,vertices,true,trace),"depth signed-zero bits cannot masquerade as exact replay");
    for(float d:{-1.f,1.1f,std::numeric_limits<float>::quiet_NaN()}) {
        sample=original; sample.depth=d; require(!check(sample),"invalid or nonfinite native depth rejects");
    }
    for(unsigned r=0;r<5;++r) for(unsigned c=0;c<4;++c) {
        sample=original; sample.packet[r][c]=std::numeric_limits<float>::infinity();
        require(!check(sample),"all twenty packet components finite");
    }
    for(unsigned c=0;c<4;++c) { sample=original; sample.color[c]=std::numeric_limits<float>::quiet_NaN();
        require(!check(sample),"all paired color components finite"); }
    for(auto bad:{std::array<float,2>{3.5f,2},std::array<float,2>{3,1},std::array<float,2>{4,2},std::array<float,2>{0,0}}) {
        sample=original; sample.packet[1][2]=bad[0]; sample.packet[1][3]=bad[1];
        require(!check(sample),"fractional/range/wrong-draw/clear owner metadata rejected");
    }
    sample=original; sample.complete=false; require(!check(sample),"incomplete point copy rejected");
    sample=original; vertices[6].clip[1]=std::numeric_limits<float>::quiet_NaN(); require(!check(sample),"nonfinite original SO rejected");
    vertices[6].clip[1]=0;
    sample={}; sample.complete=true; sample.depth=1;
    require(check(sample) && !trace.covered && !trace.ownership.complete,"exact all-clear pixel observed as missing, never primitive zero");
    sample.packet[0][0]=1; require(!check(sample),"clear color with surviving packet is contradictory");
    sample.packet={}; sample.depth=.9f; require(!check(sample),"clear color with nonclear depth rejected");
    sample.depth=1; sample.color[0]=.1f; require(!check(sample),"alpha-clear with nonclear RGB rejected");
    std::cout<<"[PASS] Native-only neighborhood: bounded selection, exact paired replay, finite ownership/SO, two draws, clear absence, contradictory/missing/unretired negatives"<<std::endl;
}
