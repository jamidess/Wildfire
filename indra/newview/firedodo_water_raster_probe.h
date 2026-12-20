// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_reconstruction_probe.h"
#include "firedodo_water_reference_stage_probe.h"
#include "firedodo_water_raw_raster_probe.h"
namespace firedodo_native
{
struct WaterRasterDenominator
{
    double glReciprocalW=0,nativePositionW=0,nativeReciprocalW=0,delta=0;
    bool complete=false;
};
struct WaterRawRasterPair
{
    WaterRasterDenominator denominator;
    std::array<double,3> referenceDelta{};
    bool complete=false;
};
// The caller must independently admit original GL production color and decode
// native ownership. This gate is independent of reconstruction/CPU primitive
// hypotheses: exact private GL RGBA and fresh native RGB remain mandatory.
inline bool waterRawRasterPair(const WaterRawRasterObservation& gl,const std::array<float,4>& baselineGL,
    const WaterReferenceStagePacket& native,const std::array<float,4>& nativeColor,
    const std::array<float,3>& baselineNative,unsigned x,unsigned y,WaterRawRasterPair& output)
{
    output={};
    if(!gl.valid(x,y) || !validWaterReferenceStagePacket(native)) return false;
    for(unsigned c=0;c<4;++c)
        if(!std::isfinite(baselineGL[c]) || gl.color[c]!=baselineGL[c]) return false;
    for(unsigned c=0;c<3;++c)
        if(!std::isfinite(nativeColor[c]) || !std::isfinite(baselineNative[c]) ||
           nativeColor[c]!=baselineNative[c]) return false;
    WaterRawRasterPair candidate;
    auto& d=candidate.denominator;
    d.glReciprocalW=gl.position[3]; d.nativePositionW=native[2][3];
    d.nativeReciprocalW=1./d.nativePositionW; d.delta=d.nativeReciprocalW-d.glReciprocalW;
    if(!std::isfinite(d.nativeReciprocalW) || !std::isfinite(d.delta)) return false;
    for(unsigned c=0;c<3;++c) candidate.referenceDelta[c]=double(native[0][c])-double(gl.reference[c]);
    d.complete=candidate.complete=true; output=candidate; return true;
}
// Preserve both raw hardware conventions. Conversion of D3D PS position W
// to 1/w is a DOUBLE CPU calculation, not an observed shader reciprocal.
inline bool waterRasterDenominator(const WaterReconstructionObservation& gl,
    const WaterReferenceStagePacket& native,unsigned x,unsigned y,WaterRasterDenominator& output)
{
    output={};
    if(!gl.valid() || !gl.coordinatesComplete || !validWaterCoordinatePacket(gl.coordinates) ||
       !gl.rasterPositionComplete || !validWaterRasterPosition(gl.rasterPosition) ||
       gl.rasterPosition[0]!=float(x)+.5f || gl.rasterPosition[1]!=float(y)+.5f ||
       !validWaterReferenceStagePacket(native)) return false;
    WaterRasterDenominator candidate;
    candidate.glReciprocalW=gl.rasterPosition[3]; candidate.nativePositionW=native[2][3];
    candidate.nativeReciprocalW=1./candidate.nativePositionW;
    candidate.delta=candidate.nativeReciprocalW-candidate.glReciprocalW;
    if(!std::isfinite(candidate.nativeReciprocalW) || !std::isfinite(candidate.delta)) return false;
    candidate.complete=true; output=candidate; return true;
}
}
