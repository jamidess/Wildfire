// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_interpolation_probe.h"
#include "firedodo_water_primitive_stage.h"
#include "firedodo_native_water_vertex_output.h"

namespace firedodo_native {
struct WaterPrimitiveStageSample {
    WaterInterpolationPacket packet{};
    std::array<float,4> color{};
    float depth=0;
    bool complete=false;
};
struct WaterPrimitiveStageTrace {
    double baselineUVError=0,candidateUVError=0,baselineRGBError=0,candidateRGBError=0,
        nativeReferenceDelta=0,depthDelta=0;
    bool baselineSOClipped=false,unchanged=false,complete=false;
};
inline bool makeWaterPrimitiveStageTrace(WaterPrimitiveStage stage,const WaterPrimitiveStageSample& baseline,
    const WaterPrimitiveStageSample& candidate,const std::array<float,4>& glColor,const std::array<float,6>& glUV,
    const std::vector<WaterDraw>& draws,const std::vector<NativeWaterVertexOutput>& baselineVertices,
    const WaterFragmentOwnership& expected,bool originalAdmission,bool passThroughAccepted,WaterPrimitiveStageTrace& result) {
    result={};
    if((stage!=WaterPrimitiveStage::PassThrough && stage!=WaterPrimitiveStage::ViewportGate) ||
        !originalAdmission || !passThroughAccepted || !baseline.complete || !candidate.complete ||
        !expected.complete || !std::isfinite(baseline.depth) || !std::isfinite(candidate.depth) ||
        baseline.depth<0 || baseline.depth>=1 || candidate.depth<0 || candidate.depth>=1 ||
        std::abs(double(candidate.depth)-baseline.depth)>.05 || baselineVertices.size()%3 ||
        baselineVertices.size()/3<=expected.primitive) return false;
    for(float value:glColor) if(!std::isfinite(value)) return false;
    for(float value:glUV) if(!std::isfinite(value)) return false;
    for(const auto* sample:{&baseline,&candidate}) {
        for(const auto& row:sample->packet) for(float value:row) if(!std::isfinite(value)) return false;
        for(float value:sample->color) if(!std::isfinite(value)) return false;
        if(sample->packet[3][2]<=0 || sample->packet[3][3]<=0 || sample->packet[4][3]<=0) return false;
        WaterReferenceStagePacket ownershipPacket{};
        for(unsigned row=0;row<3;++row) ownershipPacket[row]={sample->packet[4][0],sample->packet[4][1],sample->packet[4][2],
            row==0?sample->packet[1][2]:row==1?sample->packet[1][3]:sample->packet[4][3]};
        WaterFragmentOwnership actual;
        if(!decodeWaterFragmentOwnership(ownershipPacket,draws,baselineVertices.size(),actual) ||
            actual.primitive!=expected.primitive || actual.draw!=expected.draw ||
            actual.localPrimitive!=expected.localPrimitive) return false;
    }
    WaterPrimitiveStageTrace trace;
    for(unsigned v=0;v<3;++v) {
        const auto& clip=baselineVertices[expected.primitive*3+v].clip;
        for(float value:clip) if(!std::isfinite(value)) return false;
        trace.baselineSOClipped=trace.baselineSOClipped || !(clip[3]>0 && std::abs(clip[0])<clip[3] &&
            std::abs(clip[1])<clip[3] && clip[2]>0 && clip[2]<clip[3]);
    }
    trace.unchanged=baseline.packet==candidate.packet && baseline.color==candidate.color && baseline.depth==candidate.depth;
    // Baseline SO is an independently compiled observer, not the inserted
    // stage's own hidden clip output. Rejection is conservative, not a proof of
    // the GPU gate's decision. Never fit a threshold or admit changed fallback.
    if((stage==WaterPrimitiveStage::PassThrough || trace.baselineSOClipped) && !trace.unchanged) return false;
    for(unsigned c=0;c<6;++c) {
        const float before=c<4?baseline.packet[0][c]:baseline.packet[1][c-4];
        const float after=c<4?candidate.packet[0][c]:candidate.packet[1][c-4];
        trace.baselineUVError=std::max(trace.baselineUVError,std::abs(double(before)-glUV[c]));
        trace.candidateUVError=std::max(trace.candidateUVError,std::abs(double(after)-glUV[c]));
    }
    for(unsigned c=0;c<3;++c) {
        trace.baselineRGBError=std::max(trace.baselineRGBError,std::abs(double(baseline.color[c])-glColor[c]));
        trace.candidateRGBError=std::max(trace.candidateRGBError,std::abs(double(candidate.color[c])-glColor[c]));
        trace.nativeReferenceDelta=std::max(trace.nativeReferenceDelta,
            std::abs(double(candidate.packet[4][c])-baseline.packet[4][c]));
    }
    trace.depthDelta=std::abs(double(candidate.depth)-baseline.depth);
    trace.complete=true; result=trace; return true;
}
} // namespace firedodo_native
