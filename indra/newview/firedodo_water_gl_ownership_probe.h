// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_raw_raster_probe.h"
#include "firedodo_water_reference_stage_probe.h"
#include <cstring>

namespace firedodo_native
{
// Indexed GL_TRIANGLES in original draw order. No restart, geometry shader or
// instancing is admitted. Global primitive is an offset mapping, never a CPU
// coverage prediction. Only firstIndex/indexCount participate in this mapping.
inline bool validWaterGLDrawRanges(const std::vector<WaterDraw>& draws)
{
    if(draws.empty() || draws.size()>WaterSnapshot::maxDraws) return false;
    std::size_t end=0;
    for(const auto& draw:draws) {
        if(draw.firstIndex!=end || !draw.indexCount || draw.indexCount%3 ||
           draw.indexCount>WaterSnapshot::maxIndices-end) return false;
        end+=draw.indexCount;
    }
    return true;
}
struct WaterGLFragmentOwnershipObservation
{
    WaterRawRasterObservation raster;
    // Actual fragment gl_PrimitiveID + offset + 1, draw + 1, local ID + 1,
    // triangles in that original GL draw. Floating integers are exact at bound.
    std::array<float,4> packet{};
    std::array<float,4> storedColor{},originalColor{};
    std::uint32_t storageFormat=0;
    std::vector<WaterDraw> draws;
    bool complete=false;
};
inline bool decodeWaterGLFragmentOwnership(const WaterGLFragmentOwnershipObservation& value,
    unsigned x,unsigned y,WaterFragmentOwnership& result)
{
    result={};
    if(!value.complete || !value.raster.valid(x,y) || !validWaterGLDrawRanges(value.draws)) return false;
    for(float channel:value.packet)
        if(!std::isfinite(channel) || channel<1 || channel>WaterSnapshot::maxIndices ||
           std::floor(channel)!=channel) return false;
    const auto primitive=std::size_t(value.packet[0])-1,draw=std::size_t(value.packet[1])-1;
    const auto local=std::size_t(value.packet[2])-1;
    if(draw>=value.draws.size()) return false;
    const auto& range=value.draws[draw];
    if(local>=range.indexCount/3 || value.packet[3]!=float(range.indexCount/3) ||
       primitive!=range.firstIndex/3+local) return false;
    result={primitive,draw,local,true}; return true;
}
inline bool admitWaterGLFragmentOwnership(const WaterGLFragmentOwnershipObservation& value,
    const WaterRawRasterObservation& raw,const std::array<float,4>& baseline,unsigned x,unsigned y,
    WaterFragmentOwnership& result)
{
    result={}; WaterFragmentOwnership candidate;
    if(waterColorPrecisionFromGL(value.storageFormat)==WaterColorPrecision::Unspecified ||
       !raw.valid(x,y) || !decodeWaterGLFragmentOwnership(value,x,y,candidate) ||
       value.raster.color!=baseline || raw.color!=baseline ||
       value.raster.reference!=raw.reference || value.raster.position!=raw.position) return false;
    for(unsigned c=0;c<4;++c)
        if(!std::isfinite(value.storedColor[c]) || !std::isfinite(value.originalColor[c])) return false;
    if(std::memcmp(value.storedColor.data(),value.originalColor.data(),sizeof(value.storedColor))) return false;
    result=candidate; return true;
}
inline bool waterGLDrawRangesMatch(const std::vector<WaterDraw>& gl,const std::vector<WaterDraw>& native)
{
    if(!validWaterGLDrawRanges(gl) || !validWaterGLDrawRanges(native) || gl.size()!=native.size()) return false;
    for(std::size_t i=0;i<gl.size();++i)
        if(gl[i].firstIndex!=native[i].firstIndex || gl[i].indexCount!=native[i].indexCount) return false;
    return true;
}
}
