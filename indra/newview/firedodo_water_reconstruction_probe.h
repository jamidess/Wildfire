// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cmath>
#include "firedodo_water_coordinate_probe.h"
namespace firedodo_native
{
// GL gl_FragCoord, not reconstructed from attributes or a CPU raster model.
// Positive W rejects the zero/uncovered clear. Admission is independent of
// the existing reconstruction packet; failed raster evidence is not agreement.
inline bool validWaterRasterPosition(const std::array<float,4>& position)
{
    for(float value:position) if(!std::isfinite(value)) return false;
    return position[3]>0;
}
// Provider-input NDC.xyz / returned Z (reference, warp); homogeneous Z/W
// (reference, warp); interpolated reference.xyz / water Z; view-position.xyz / coverage.
using WaterReconstructionPacket=std::array<std::array<float,4>,5>;
inline bool validWaterReconstructionPacket(const WaterReconstructionPacket& p)
{
    for(const auto& row:p) for(float v:row) if(!std::isfinite(v)) return false;
    return p[0][2]>=-1 && p[0][2]<=1 && p[1][2]>=-1 && p[1][2]<=1 &&
        p[2][1]!=0 && p[2][3]!=0 && p[4][3]==1;
}
struct WaterReconstructionObservation
{
    WaterReconstructionPacket packet{};
    WaterCoordinatePacket coordinates{};
    bool coordinatesComplete=false;
    std::array<float,4> rasterPosition{};
    bool rasterPositionComplete=false;
    std::array<float,4> color{};
    bool complete=false;
    bool valid() const {
        if(!complete || !validWaterReconstructionPacket(packet)) return false;
        for(float v:color) if(!std::isfinite(v)) return false;
        return true;
    }
};
}
