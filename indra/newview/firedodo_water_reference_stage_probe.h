// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water.h"
#include <array>
#include <cmath>

namespace firedodo_native
{
// Baseline/GL-mul/separated-precise interpolated reference.xyz;
// their alpha channels are global primitive+1, draw+1, and raw PS SV_Position.w.
// The last is positive for covered fragments; zero clear remains invalid.
// perspective GL/precise UV pairs; homogeneous-linear GL/precise UV pairs.
// The latter cancel the common perspective denominator and apply .2/w after
// interpolation. Arithmetic hypotheses only, not original GL vertex evidence.
using WaterReferenceStagePacket=std::array<std::array<float,4>,5>;
inline bool validWaterReferenceStagePacket(const WaterReferenceStagePacket& packet)
{
    for(const auto& row:packet) for(float value:row) if(!std::isfinite(value)) return false;
    for(unsigned row=0;row<3;++row) if(packet[row][2]==0) return false;
    if(packet[2][3]<=0 || packet[0][3]<1 || packet[0][3]>WaterSnapshot::maxIndices/3 ||
       packet[1][3]<1 || packet[1][3]>WaterSnapshot::maxDraws ||
       std::floor(packet[0][3])!=packet[0][3] || std::floor(packet[1][3])!=packet[1][3]) return false;
    return true;
}
struct WaterFragmentOwnership
{
    std::size_t primitive=0,draw=0,localPrimitive=0;
    bool complete=false;
};
inline bool decodeWaterFragmentOwnership(const WaterReferenceStagePacket& packet,
    const std::vector<WaterDraw>& draws,std::size_t emittedCount,WaterFragmentOwnership& result)
{
    result={};
    if(!validWaterReferenceStagePacket(packet) || draws.empty() || draws.size()>WaterSnapshot::maxDraws ||
       !emittedCount || emittedCount%3 || emittedCount>WaterSnapshot::maxIndices) return false;
    const auto primitive=static_cast<std::size_t>(packet[0][3])-1;
    const auto draw=static_cast<std::size_t>(packet[1][3])-1;
    if(draw>=draws.size() || primitive>=emittedCount/3) return false;
    const auto& range=draws[draw];
    if(range.firstIndex%3 || !range.indexCount || range.indexCount%3 ||
       range.firstIndex>emittedCount || range.indexCount>emittedCount-range.firstIndex ||
       primitive<range.firstIndex/3 || primitive-range.firstIndex/3>=range.indexCount/3) return false;
    result={primitive,draw,primitive-range.firstIndex/3,true}; return true;
}
}
