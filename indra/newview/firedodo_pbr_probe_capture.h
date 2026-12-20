// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_probe.h"

namespace firedodo_native
{
// Preflight the actual already-owned default cube layout before any local
// radiance pixel readback. All cubes of the same GL array share that layout.
// The existing local payload cap is unchanged and never becomes partial data.
inline WaterProbeArrayCheck pbrLocalRadianceBudget(std::uint64_t valuesPerCube,
    std::size_t localCubeCount,std::uint64_t& requiredValues)
{
    requiredValues=0;
    if(!valuesPerCube || valuesPerCube>WaterProbeSnapshot::maxValues)
        return WaterProbeArrayCheck::InvalidData;
    if(localCubeCount>WaterProbeArraySnapshot::maxCubes)
        return WaterProbeArrayCheck::Limit;
    // Both factors are bounded above before multiplying, including SIZE_MAX
    // supplied by a malformed caller.
    requiredValues=valuesPerCube*localCubeCount;
    return requiredValues>WaterProbeArraySnapshot::maxValues?
        WaterProbeArrayCheck::Limit:WaterProbeArrayCheck::Ready;
}
}
