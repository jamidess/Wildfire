// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace firedodo_native
{
// Own the effective softenLight uniforms, not an image or an inferred water
// height. inverseProjection uses native depth [0,1] and ROW-vector multiply.
struct WaterAbsorptionSnapshot
{
    Id frame=0;
    Extent extent;
    std::array<float,4> waterPlane{};
    std::array<float,16> inverseProjection{};

    bool valid() const
    {
        if(!frame || frame==invalidCompletion || !extent.valid()) return false;
        double normalLength=0;
        for(unsigned index=0;index<4;++index) {
            if(!std::isfinite(waterPlane[index])) return false;
            if(index<3) normalLength+=double(waterPlane[index])*waterPlane[index];
        }
        if(std::abs(normalLength-1.0)>.001) return false;
        // Scale each row before elimination so camera units do not impose a
        // determinant threshold on an otherwise ordinary projection matrix.
        double matrix[4][4]{};
        for(unsigned row=0;row<4;++row) {
            double scale=0;
            for(unsigned column=0;column<4;++column) {
                const float value=inverseProjection[row*4+column];
                if(!std::isfinite(value)) return false;
                matrix[row][column]=value;
                scale=(std::max)(scale,std::abs(double(value)));
            }
            if(scale==0) return false;
            for(double& value:matrix[row]) value/=scale;
        }
        for(unsigned column=0;column<4;++column) {
            unsigned pivot=column;
            for(unsigned row=column+1;row<4;++row)
                if(std::abs(matrix[row][column])>std::abs(matrix[pivot][column])) pivot=row;
            if(std::abs(matrix[pivot][column])<1e-12) return false;
            for(unsigned at=column;at<4;++at) std::swap(matrix[column][at],matrix[pivot][at]);
            for(unsigned row=column+1;row<4;++row) {
                const double factor=matrix[row][column]/matrix[column][column];
                for(unsigned at=column+1;at<4;++at)
                    matrix[row][at]-=factor*matrix[column][at];
            }
        }
        return true;
    }
};

// The linked GL inverse is depth-remapped after inversion; existing local/PBR
// packets invert the remapped projection instead. Permit a small float rounding
// envelope for these equivalent routes, while retaining one authoritative
// inverse (the captured packet) for all eye-position reconstruction.
inline bool waterAbsorptionProjectionMatches(const std::array<float,16>& a,
    const std::array<float,16>& b)
{
    constexpr double epsilon=32.0*std::numeric_limits<float>::epsilon();
    for(unsigned index=0;index<16;++index) {
        if(!std::isfinite(a[index]) || !std::isfinite(b[index])) return false;
        const double scale=(std::max)({1.0,std::abs(double(a[index])),std::abs(double(b[index]))});
        if(std::abs(double(a[index])-b[index])>epsilon*scale) return false;
    }
    return true;
}
}
