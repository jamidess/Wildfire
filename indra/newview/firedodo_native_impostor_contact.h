// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <array>
#include <algorithm>
#include <cmath>

namespace firedodo_native
{
// Actual linked GL source projection and viewport for the independently owned
// avatar-source depth snapshot. These multiply column vectors and preserve GL
// clip depth [-1,1]; main-eye and converted D3D inverse matrices cannot replace
// them. This packet owns metadata only, never a rendered GL depth image.
struct ImpostorContactShadowParameters
{
    bool enabled=false;
    std::array<float,16> projection{},inverseProjection{};
    std::array<float,4> viewport{};
    bool valid() const
    {
        if(!enabled) return valid(Extent{});
        for(float value:viewport) if(!std::isfinite(value)) return false;
        if(viewport[2]<1 || viewport[2]>512 || viewport[3]<1 || viewport[3]>512 ||
           viewport[2]!=std::floor(viewport[2]) || viewport[3]!=std::floor(viewport[3])) return false;
        return valid({static_cast<std::uint32_t>(viewport[2]),static_cast<std::uint32_t>(viewport[3])});
    }
    bool valid(Extent sourceExtent) const
    {
        const auto finite=[](float value) { return std::isfinite(value) && std::abs(value)<=1e12f; };
        for(float value:projection) if(!finite(value)) return false;
        for(float value:inverseProjection) if(!finite(value)) return false;
        for(float value:viewport) if(!finite(value)) return false;
        if(!enabled) {
            for(float value:projection) if(value!=0) return false;
            for(float value:inverseProjection) if(value!=0) return false;
            for(float value:viewport) if(value!=0) return false;
            return true;
        }
        if(!sourceExtent.width || !sourceExtent.height || sourceExtent.width>512 || sourceExtent.height>512 ||
           viewport[0]!=0 || viewport[1]!=0 || viewport[2]!=float(sourceExtent.width) ||
           viewport[3]!=float(sourceExtent.height)) return false;
        // Source generation uses an off-center GL perspective frustum.
        // The row-major layout is deliberately explicit and independently
        // checked against both orders of the actual linked inverse.
        if(projection[0]<=0 || projection[5]<=0 || projection[14]!=-1 || projection[15]!=0 ||
           projection[1]!=0 || projection[3]!=0 || projection[4]!=0 || projection[7]!=0 ||
           projection[8]!=0 || projection[9]!=0 || projection[12]!=0 || projection[13]!=0 ||
           projection[10]>-1 || projection[11]>=0) return false;
        for(unsigned order=0;order<2;++order) {
            const auto& a=order?inverseProjection:projection;
            const auto& b=order?projection:inverseProjection;
            for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
                double value=0;
                for(unsigned term=0;term<4;++term) value+=double(a[row*4+term])*b[term*4+column];
                if(!std::isfinite(value) || std::abs(value-(row==column?1.0:0.0))>1e-3) return false;
            }
        }
        return true;
    }
};
}
