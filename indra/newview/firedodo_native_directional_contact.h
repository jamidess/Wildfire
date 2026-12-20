// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include "firedodo_native_sky_texture.h"
#include <array>
#include <cmath>

namespace firedodo_native
{
// Effective linked main-eye shadowUtil metadata. Matrices are raw GL row-major
// matrices multiplying column vectors, including GL clip depth [-1,1]. These
// describe native opaque geometry; the packet cannot carry a GL depth image.
// Disabled contact mode still retains the actual perspective/sampler metadata:
// PCF consumes screen_res independently of gl_FragCoord and the render extent.
struct DirectionalContactShadowParameters
{
    Id frame=0;
    Extent extent;
    bool enabled=false,depthLinear=false;
    std::array<float,16> projection{},inverseProjection{};
    std::array<float,2> screenResolution{};
    SkyTextureWrap depthWrapU=SkyTextureWrap::Clamp,depthWrapV=SkyTextureWrap::Clamp;
    bool valid() const
    {
        if(!frame || frame==invalidCompletion || !extent.valid()) return false;
        const auto finite=[](float value) { return std::isfinite(value) && std::abs(value)<=1e12f; };
        for(float value:projection) if(!finite(value)) return false;
        for(float value:inverseProjection) if(!finite(value)) return false;
        for(float value:screenResolution) if(!std::isfinite(value) || value<=0 || value>16384) return false;
        for(auto wrap:{depthWrapU,depthWrapV})
            if(static_cast<unsigned>(wrap)>static_cast<unsigned>(SkyTextureWrap::Mirror)) return false;
        // The main world deferred pass uses an optionally off-centre perspective
        // frustum. A D3D-converted matrix or unrelated inverse is not equivalent.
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
    bool validFor(Id expectedFrame,Extent expectedExtent) const
    {
        return valid() && frame==expectedFrame && extent.width==expectedExtent.width &&
            extent.height==expectedExtent.height;
    }
};
}
