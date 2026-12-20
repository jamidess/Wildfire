// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_wave_probe.h"
#include "firedodo_water_refraction_probe.h"
#include "firedodo_water_frame_stage_probe.h"
#include <cstring>
#include <cstring>

namespace firedodo_native {
// Retain the prior regression ranks for downstream guard controls, then append
// the current residual maximum if distinct. Selection is diagnostic, not a
// production admission or an intervention chosen from oracle RGB.
struct WaterUvOpticsLocations {
    std::array<WaterFrameStagePixel,9> points{};
    unsigned count=0,regressions=0,residualIndex=0;
    bool complete=false;
};
inline bool makeWaterUvOpticsLocations(const WaterFrameStageTrace& trace,
    unsigned width,unsigned height,bool retiredControls,WaterUvOpticsLocations& result) {
    result={};
    if(!retiredControls || !trace.complete || !width || !height || width>4096 || height>4096 ||
        trace.regressionLocations>trace.largestRegressions.size() || !trace.candidateWorst.valid) return false;
    const auto valid=[&](const WaterFrameStagePixel& point) {
        if(!point.valid || point.x>=width || point.y>=height ||
            !std::isfinite(point.baselineError) || !std::isfinite(point.candidateError) ||
            point.baselineError<0 || point.candidateError<0) return false;
        for(const auto& rgba:{point.before,point.production,point.baseline,point.candidate})
            for(float value:rgba) if(!std::isfinite(value)) return false;
        return true;
    };
    WaterUvOpticsLocations locations;
    locations.regressions=trace.regressionLocations;
    for(unsigned i=0;i<trace.regressionLocations;++i) {
        const auto& point=trace.largestRegressions[i];
        if(!valid(point)) return false;
        for(unsigned j=0;j<i;++j)
            if(locations.points[j].x==point.x && locations.points[j].y==point.y) return false;
        locations.points[locations.count++]=point;
    }
    if(!valid(trace.candidateWorst)) return false;
    locations.residualIndex=locations.count;
    for(unsigned i=0;i<locations.count;++i)
        if(locations.points[i].x==trace.candidateWorst.x && locations.points[i].y==trace.candidateWorst.y)
            locations.residualIndex=i;
    if(locations.residualIndex==locations.count) locations.points[locations.count++]=trace.candidateWorst;
    locations.complete=true; result=locations; return true;
}
struct WaterUvOpticsSample {
    WaterWavePacket waves{};
    WaterSamplingPacket sampling{};
    WaterRefractionPacket refraction{};
};
struct WaterUvOpticsTrace {
    WaterWaveError waveDelta{};
    WaterSamplingError samplingDelta{};
    WaterRefractionError refractionDelta{};
    std::array<double,3> weightedNormalDelta{};
    std::array<double,2> warpTexelDelta{},finalTexelDelta{};
    bool referenceExact=false,waterZExact=false,complete=false;
};
// Bit-exact retained inputs; only final UV, chromatic UV and the marker may
// change. Packet depth remains the ACTUAL UV-corrected sample, not the literal.
inline bool waterUvGuardInputsExact(const WaterRefractionPacket& baseline,
    const WaterRefractionPacket& controlled,float literalZ,bool active) {
    if(!validWaterRefractionPacket(baseline) || !validWaterRefractionPacket(controlled) ||
        !std::isfinite(literalZ)) return false;
    for(unsigned row=0;row<4;++row) for(unsigned c=0;c<4;++c) {
        if((row==1 && c>=2) || (row==3 && c==3)) continue;
        if(std::memcmp(&baseline[row][c],&controlled[row][c],sizeof(float))!=0) return false;
    }
    const float z=active?literalZ:baseline[2][3];
    return controlled[3][3]==(baseline[3][0]<z-.05f?2.f:1.f);
}
// Same owned resources, pixel, original indexed VS and UV GS mode. Each of the
// six export replays must FIRST retain all3 whole main MRTs and D32 against its
// original/interpolation phase. Exported query LOD is not a mip/footprint oracle.
// No GL pixel admission or causal conclusion is synthesized from this pair.
inline bool makeWaterUvOpticsTrace(const WaterUvOpticsSample& original,
    const WaterUvOpticsSample& candidate,unsigned width,unsigned height,
    bool retiredMainControlsExact,WaterUvOpticsTrace& result) {
    result={};
    if(!retiredMainControlsExact || !width || !height || width>4096 || height>4096) return false;
    WaterUvOpticsTrace trace;
    if(!compareWaterWaves(original.waves,candidate.waves,trace.waveDelta) ||
       !compareWaterSampling(original.sampling,candidate.sampling,trace.samplingDelta) ||
       !compareWaterRefraction(original.refraction,candidate.refraction,trace.refractionDelta)) return false;
    const double weights[]={.5,.2,.3};
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c)
        trace.weightedNormalDelta[c]+=weights[wave]*
            (double(candidate.waves[wave+2][c])-original.waves[wave+2][c]);
    trace.referenceExact=original.refraction[0][0]==candidate.refraction[0][0] &&
        original.refraction[0][1]==candidate.refraction[0][1];
    trace.waterZExact=original.refraction[3][0]==candidate.refraction[3][0];
    for(unsigned c=0;c<2;++c) {
        const unsigned extent=c?height:width;
        trace.warpTexelDelta[c]=(double(candidate.refraction[1][c])-original.refraction[1][c])*extent;
        trace.finalTexelDelta[c]=(double(candidate.refraction[1][c+2])-original.refraction[1][c+2])*extent;
    }
    trace.complete=true; result=trace; return true;
}
} // namespace firedodo_native
