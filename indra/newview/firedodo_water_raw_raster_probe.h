// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_reconstruction_probe.h"
namespace firedodo_native
{
// Independent private term clone: only output selection is added. No quotient,
// offset, provider or vertex-expression rewriting; mode zero is measured again.
struct WaterRawRasterObservation
{
    std::array<float,4> color{},reference{},position{};
    bool complete=false;
    bool valid(unsigned x,unsigned y) const {
        if(!complete || reference[3]!=1 || !validWaterRasterPosition(position) ||
           position[0]!=float(x)+.5f || position[1]!=float(y)+.5f) return false;
        for(const auto& row:{color,reference}) for(float value:row)
            if(!std::isfinite(value)) return false;
        return true;
    }
};
}
