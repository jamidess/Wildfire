// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cmath>
namespace firedodo_native
{
// Interpolated reference.xyz / raw view distance; quotient.xy / reference UV;
// unnormalized weighted wave.xyz / sqrt(distance); numerator.xy / offset.xy;
// unclamped warp.xy / coverage / reserved. Bottom-left coordinates throughout.
// Separate instrumented expression: color congruence is mandatory, but does
// not prove identical intermediate instruction lowering to the original.
using WaterCoordinatePacket=std::array<std::array<float,4>,5>;
inline bool validWaterCoordinatePacket(const WaterCoordinatePacket& packet)
{
    for(const auto& row:packet) for(float value:row) if(!std::isfinite(value)) return false;
    return packet[0][2]!=0 && packet[0][3]>=0 && packet[2][3]>=0 &&
        packet[4][2]==1 && packet[4][3]==0;
}
}
