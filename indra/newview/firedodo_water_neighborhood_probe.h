// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_frame_stage_probe.h"
#include "firedodo_water_primitive_stage_probe.h"

namespace firedodo_native {
struct WaterNeighborhoodPoint { std::uint32_t x=0,y=0,roles=0; };
struct WaterNeighborhoodSelection {
    std::array<WaterNeighborhoodPoint,17> points{};
    unsigned count=0,omitted=0;
    std::uint32_t anchorX=0,anchorY=0;
    bool lostCoverageAnchor=false,complete=false;
};
// Role bits: anchor neighborhood, original maximum, candidate maximum,
// covered regression. Selection is native-only, not borrowed GL admission.
inline bool selectWaterNeighborhood(const WaterFrameStageTrace& frame,std::uint32_t width,
    std::uint32_t height,WaterNeighborhoodSelection& result) {
    result={};
    if(!frame.complete || !width || !height || width>4096 || height>4096 ||
        frame.regressionLocations>frame.largestRegressions.size()) return false;
    const auto& anchor=frame.worstLostCoverage.valid?frame.worstLostCoverage:frame.candidateWorst;
    if(!anchor.valid || anchor.x>=width || anchor.y>=height) return false;
    WaterNeighborhoodSelection selection;
    selection.anchorX=anchor.x; selection.anchorY=anchor.y;
    selection.lostCoverageAnchor=frame.worstLostCoverage.valid;
    const auto add=[&](std::uint32_t x,std::uint32_t y,std::uint32_t role) {
        for(unsigned p=0;p<selection.count;++p) if(selection.points[p].x==x && selection.points[p].y==y) {
            selection.points[p].roles|=role; return;
        }
        if(selection.count==selection.points.size()) { ++selection.omitted; return; }
        selection.points[selection.count++]={x,y,role};
    };
    add(anchor.x,anchor.y,1);
    for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) {
        const int x=int(anchor.x)+dx,y=int(anchor.y)+dy;
        if(x>=0 && y>=0 && x<int(width) && y<int(height)) add(std::uint32_t(x),std::uint32_t(y),1);
    }
    const auto selected=[&](const WaterFrameStagePixel& point,std::uint32_t role) {
        if(!point.valid) return true;
        if(point.x>=width || point.y>=height) return false;
        add(point.x,point.y,role); return true;
    };
    if(!selected(frame.baselineWorst,2) || !selected(frame.candidateWorst,4)) return false;
    for(unsigned p=0;p<frame.regressionLocations;++p)
        if(!frame.largestRegressions[p].valid || !selected(frame.largestRegressions[p],8)) return false;
    selection.complete=true; result=selection; return true;
}
struct WaterNeighborhoodTrace {
    WaterFragmentOwnership ownership;
    std::array<std::array<float,4>,3> originalSOClip{};
    bool covered=false,originalSOClipped=false,complete=false;
};
inline bool makeWaterNeighborhoodTrace(const WaterPrimitiveStageSample& sample,
    const std::array<float,4>& expectedColor,float expectedDepth,const std::vector<WaterDraw>& draws,
    const std::vector<NativeWaterVertexOutput>& vertices,bool exactRetiredReplay,
    WaterNeighborhoodTrace& result) {
    result={};
    if(!exactRetiredReplay || !sample.complete || !std::isfinite(sample.depth) ||
        sample.depth<0 || sample.depth>1 || !std::isfinite(expectedDepth) ||
        std::memcmp(sample.color.data(),expectedColor.data(),4*sizeof(float)) ||
        std::memcmp(&sample.depth,&expectedDepth,sizeof(float))) return false;
    for(float value:sample.color) if(!std::isfinite(value)) return false;
    for(const auto& row:sample.packet) for(float value:row) if(!std::isfinite(value)) return false;
    WaterNeighborhoodTrace trace;
    trace.covered=sample.color[3]>0;
    if(!trace.covered) {
        // Clear is an observed absence, NOT ownership of primitive zero or
        // agreement. Contradictory packet/color/depth never publishes evidence.
        if(sample.depth!=1) return false;
        for(float value:sample.color) if(value!=0) return false;
        for(const auto& row:sample.packet) for(float value:row) if(value!=0) return false;
    } else {
        if(sample.packet[3][2]<=0 || sample.packet[3][3]<=0 || sample.packet[4][3]<=0) return false;
        WaterReferenceStagePacket packet{};
        for(unsigned row=0;row<3;++row) packet[row]={sample.packet[4][0],sample.packet[4][1],sample.packet[4][2],
            row==0?sample.packet[1][2]:row==1?sample.packet[1][3]:sample.packet[4][3]};
        if(!decodeWaterFragmentOwnership(packet,draws,vertices.size(),trace.ownership)) return false;
        for(unsigned v=0;v<3;++v) {
            const auto& clip=vertices[trace.ownership.primitive*3+v].clip;
            for(float value:clip) if(!std::isfinite(value)) return false;
            trace.originalSOClip[v]=clip;
            trace.originalSOClipped=trace.originalSOClipped || !(clip[3]>0 && std::abs(clip[0])<clip[3] &&
                std::abs(clip[1])<clip[3] && clip[2]>0 && clip[2]<clip[3]);
        }
    }
    trace.complete=true; result=trace; return true;
}
} // namespace firedodo_native
