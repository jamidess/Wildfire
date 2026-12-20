// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace firedodo_native
{
// Original GL column-vector camera arithmetic, stored row-major for HLSL mul.
// This is independent of directional-shadow ownership and of the terrain
// lighting packet's D3D row-vector reconstruction convention.
struct WaterSourceCamera
{
    Id frame=0,revision=0;
    std::array<float,16> projection{},inverseProjection{};
    bool captured=false;

    static bool finiteInvertible(const std::array<float,16>& value)
    {
        double rows[4][4]{};
        for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col) {
            if(!std::isfinite(value[row*4+col]))return false;
            rows[row][col]=value[row*4+col];
        }
        for(unsigned col=0;col<4;++col) {
            unsigned pivot=col;
            for(unsigned row=col+1;row<4;++row)
                if(std::abs(rows[row][col])>std::abs(rows[pivot][col]))pivot=row;
            if(rows[pivot][col]==0 || !std::isfinite(rows[pivot][col]))return false;
            if(pivot!=col)for(unsigned c=col;c<4;++c)std::swap(rows[pivot][c],rows[col][c]);
            for(unsigned row=col+1;row<4;++row) {
                const double scale=rows[row][col]/rows[col][col];
                for(unsigned c=col;c<4;++c)rows[row][c]-=scale*rows[col][c];
            }
        }
        return true;
    }
    static bool productMatches(const std::array<float,16>& a,const std::array<float,16>& b,
        const std::array<float,16>& expected)
    {
        // Account only for float matrix storage/multiply rounding, relative to
        // the original four products. This is metadata validation, not an
        // image-comparison tolerance or an alternate projection calculation.
        constexpr double rounding=16.0*std::numeric_limits<float>::epsilon();
        for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col) {
            double value=0,magnitude=0;
            for(unsigned k=0;k<4;++k) {
                const double term=double(a[row*4+k])*b[k*4+col];
                value+=term;magnitude+=std::abs(term);
            }
            const double wanted=expected[row*4+col];
            if(!std::isfinite(value) || !std::isfinite(wanted) ||
                std::abs(value-wanted)>rounding*std::max(1.0,magnitude))return false;
        }
        return true;
    }
    bool valid() const
    {
        if(!captured || !frame || !revision || !finiteInvertible(projection) ||
            !finiteInvertible(inverseProjection))return false;
        std::array<float,16> identity{};for(unsigned i=0;i<4;++i)identity[i*5]=1;
        return productMatches(projection,inverseProjection,identity) &&
            productMatches(inverseProjection,projection,identity);
    }
    bool empty() const
    {
        if(captured || frame || revision)return false;
        for(float value:projection)if(value!=0)return false;
        for(float value:inverseProjection)if(value!=0)return false;
        return true;
    }
    bool matches(Id expectedFrame,Id expectedRevision) const
    {return valid() && frame==expectedFrame && revision==expectedRevision;}
    bool matchesProjectionGL(const std::array<float,16>& columnMajor) const
    {
        if(!valid())return false;
        for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col)
            if(projection[row*4+col]!=columnMajor[col*4+row])return false;
        return true;
    }
    bool matchesDraw(const std::array<float,16>& modelView,const std::array<float,16>& glClip) const
    {return valid() && finiteInvertible(modelView) && finiteInvertible(glClip) && productMatches(projection,modelView,glClip);}
    bool capture(Id sourceFrame,Id sourceRevision,const std::array<float,16>& originalProjection,
        const std::array<float,16>& originalInverse)
    {
        *this={};WaterSourceCamera candidate;candidate.frame=sourceFrame;candidate.revision=sourceRevision;
        candidate.projection=originalProjection;candidate.inverseProjection=originalInverse;candidate.captured=true;
        if(!candidate.valid())return false;*this=candidate;return true;
    }
};
}
