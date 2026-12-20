// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <algorithm>
#include <cmath>
#include "firedodo_bridge_testable.h"

namespace firedodo_bridge
{
// Exact submitted draw-space AABB and row-vector clip matrix. Reject clipping
// plane crossings rather than approximate the clipped silhouette. Returned
// coordinates are GL bottom-left pixels; the viewport and UVs stay unchanged.
inline bool liveCompositeRect(const float* lo, const float* hi, const float* clip,
                              int width, int height, int* rect)
{
    if (width <= 0 || height <= 0) return false;
    for (unsigned i=0; i<3; ++i)
        if (!std::isfinite(lo[i]) || !std::isfinite(hi[i]) || lo[i]>hi[i]) return false;
    for (unsigned i=0; i<16; ++i) if (!std::isfinite(clip[i])) return false;
    for (unsigned corner=0; corner<8; ++corner)
    {
        const double p[4]={corner&1 ? hi[0]:lo[0], corner&2 ? hi[1]:lo[1],
                           corner&4 ? hi[2]:lo[2], 1.};
        double z=0, w=0;
        for (unsigned i=0; i<4; ++i) { z+=p[i]*clip[i*4+2]; w+=p[i]*clip[i*4+3]; }
        if (!std::isfinite(z) || !std::isfinite(w) || w<=1.e-5 || z+w<=1.e-5 || w-z<=1.e-5)
            return false;
    }
    float b[4];
    if (!liveSceneRasterBounds(lo,hi,clip,float(width),float(height),b)) return false;
    // Outward rounding plus a three-pixel margin for raster precision and
    // private-target filtering. Clamp BEFORE integer conversion.
    const auto edge=[](double value,int extent) { return int(std::max(0.,std::min(double(extent),value))); };
    const int left=edge(std::floor(double(b[0])-3),width);
    const int right=edge(std::ceil(double(b[2])+3),width);
    const int top=edge(std::floor(double(b[1])-3),height);
    const int bottom=edge(std::ceil(double(b[3])+3),height);
    if (right<=left || bottom<=top) return false; // do not skip a draw on uncertain coverage
    rect[0]=left; rect[1]=height-bottom; rect[2]=right-left; rect[3]=bottom-top;
    return true;
}
}
