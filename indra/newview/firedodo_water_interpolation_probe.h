// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_raw_raster_probe.h"
#include "firedodo_water_reference_stage_probe.h"
#include <string>

namespace firedodo_native
{
// Private shader exports, not a measurement of the original hardware's hidden
// numerator. Adding a varying/relinking can change compilation and setup.
inline bool waterInterpolationVertex(const std::string& source,std::string& result)
{
    result.clear();
    const std::string main="void main()";
    const auto start=source.find(main),open=source.find('{',start);
    if(source.size()>2*1024*1024 || start==std::string::npos || open==std::string::npos ||
       source.find(main,start+1)!=std::string::npos || source.find("firedodoWaveLinear")!=std::string::npos) return false;
    unsigned depth=1; auto close=open+1;
    for(;close<source.size() && depth;++close) {
        if(source[close]=='{') ++depth; else if(source[close]=='}') --depth;
    }
    if(depth || source.find("refCoord")==std::string::npos || source.find("littleWave")==std::string::npos ||
       source.find("view")==std::string::npos || source.find("gl_Position")==std::string::npos) return false;
    result=source;
    result.insert(close-1,
        "\n    firedodoWaveLinear0 = vec4(refCoord.w, view.w, littleWave.xy) / gl_Position.w;"
        "\n    firedodoWaveLinear1 = vec4(littleWave.zw, 1, 0) / gl_Position.w;\n");
    result.insert(start,"noperspective out vec4 firedodoWaveLinear0;\nnoperspective out vec4 firedodoWaveLinear1;\n");
    return true;
}
using WaterInterpolationPacket=std::array<std::array<float,4>,5>;
struct WaterGLInterpolationObservation
{
    std::array<float,4> color{},reference{},position{};
    std::array<std::array<float,4>,2> wave{},linear{};
    bool complete=false;
    bool valid(std::uint32_t x,std::uint32_t y) const
    {
        if(!complete || !validWaterRasterPosition(position) || position[0]!=float(x)+.5f ||
           position[1]!=float(y)+.5f || reference[2]==0 || reference[3]!=1 || linear[1][2]<=0 || linear[1][3]!=0) return false;
        for(const auto* row:{&color,&reference,&position,&wave[0],&wave[1],&linear[0],&linear[1]})
            for(float value:*row) if(!std::isfinite(value)) return false;
        return true;
    }
};
inline std::array<float,6> waterInterpolationUV(const std::array<std::array<float,4>,2>& wave)
{ return {wave[0][0],wave[0][1],wave[0][2],wave[0][3],wave[1][0],wave[1][1]}; }
struct WaterInterpolationTrace
{
    std::array<double,6> glNumerator{},nativeNumerator{},numeratorDelta{},
        glQuotientResidual{},nativeQuotientResidual{},glProductResidual{},nativeProductResidual{};
    double glLinearReciprocal=0,nativeLinearReciprocal=0,glHardwareReciprocal=0,
        nativeShaderReciprocal=0,nativeRawPositionW=0;
    bool complete=false;
};
inline bool makeWaterInterpolationTrace(const WaterGLInterpolationObservation& gl,
    const WaterRawRasterObservation& raw,const std::array<float,4>& glColor,
    const std::array<float,6>& glUV,const WaterInterpolationPacket& native,
    const std::array<float,4>& nativeColor,const std::array<float,3>& baselineNativeColor,
    const std::array<float,3>& nativeReference,const std::array<float,6>& nativeUV,
    const std::vector<WaterDraw>& draws,std::size_t emittedIndices,
    const WaterFragmentOwnership& expected,std::uint32_t x,std::uint32_t y,WaterInterpolationTrace& result)
{
    result={};
    if(!gl.valid(x,y) || !raw.valid(x,y) || gl.color!=glColor || gl.reference!=raw.reference ||
       gl.position!=raw.position || waterInterpolationUV(gl.wave)!=glUV || !expected.complete) return false;
    for(const auto& row:native) for(float value:row) if(!std::isfinite(value)) return false;
    WaterReferenceStagePacket ownershipPacket{};
    for(unsigned row=0;row<3;++row) {
        ownershipPacket[row]={native[4][0],native[4][1],native[4][2],
            row==0?native[1][2]:row==1?native[1][3]:native[4][3]};
    }
    WaterFragmentOwnership ownership;
    if(!decodeWaterFragmentOwnership(ownershipPacket,draws,emittedIndices,ownership) ||
       ownership.primitive!=expected.primitive || ownership.draw!=expected.draw ||
       native[3][2]<=0 || native[3][3]<=0) return false;
    for(unsigned c=0;c<3;++c) if(nativeColor[c]!=baselineNativeColor[c] || native[4][c]!=nativeReference[c]) return false;
    const std::array<float,6> freshUV={native[0][0],native[0][1],native[0][2],native[0][3],native[1][0],native[1][1]};
    if(freshUV!=nativeUV) return false;
    WaterInterpolationTrace trace;
    trace.glLinearReciprocal=gl.linear[1][2]; trace.nativeLinearReciprocal=native[3][2];
    trace.glHardwareReciprocal=gl.position[3]; trace.nativeShaderReciprocal=native[3][3];
    trace.nativeRawPositionW=native[4][3];
    for(unsigned c=0;c<6;++c) {
        trace.glNumerator[c]=c<4?gl.linear[0][c]:gl.linear[1][c-4];
        trace.nativeNumerator[c]=c<4?native[2][c]:native[3][c-4];
        trace.numeratorDelta[c]=trace.nativeNumerator[c]-trace.glNumerator[c];
        trace.glQuotientResidual[c]=double(glUV[c])-trace.glNumerator[c]/trace.glLinearReciprocal;
        trace.nativeQuotientResidual[c]=double(nativeUV[c])-trace.nativeNumerator[c]/trace.nativeLinearReciprocal;
        // Separately label product arithmetic: this is NOT the GPU numerator.
        trace.glProductResidual[c]=double(glUV[c])*trace.glHardwareReciprocal-trace.glNumerator[c];
        trace.nativeProductResidual[c]=double(nativeUV[c])*trace.nativeShaderReciprocal-trace.nativeNumerator[c];
        for(double value:{trace.glQuotientResidual[c],trace.nativeQuotientResidual[c],
            trace.glProductResidual[c],trace.nativeProductResidual[c]}) if(!std::isfinite(value)) return false;
    }
    trace.complete=true; result=trace; return true;
}
}
