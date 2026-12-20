// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>

namespace firedodo_native
{
inline std::array<float,16> impostorDepthMultiply(const std::array<float,16>& a,const std::array<float,16>& b)
{
    std::array<float,16> result{};
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
        double value=0;
        for(unsigned term=0;term<4;++term) value+=double(a[row*4+term])*b[term*4+column];
        result[row*4+column]=static_cast<float>(value);
    }
    return result;
}
inline bool impostorDepthMatrixMatches(const std::array<float,16>& a,const std::array<float,16>& b)
{
    constexpr double tolerance=64.0*std::numeric_limits<float>::epsilon();
    for(unsigned at=0;at<16;++at) {
        if(!std::isfinite(a[at]) || !std::isfinite(b[at])) return false;
        const double scale=(std::max)({1.0,std::abs(double(a[at])),std::abs(double(b[at]))});
        if(std::abs(double(a[at])-b[at])>tolerance*scale) return false;
    }
    return true;
}
inline bool impostorDepthInverse(const std::array<float,16>& input,std::array<float,16>& output)
{
    double rows[4][8]{};
    for(unsigned row=0;row<4;++row) {
        double scale=0;
        for(unsigned column=0;column<4;++column) {
            const float value=input[row*4+column]; if(!std::isfinite(value)) return false;
            rows[row][column]=value; scale=(std::max)(scale,std::abs(double(value)));
        }
        if(scale==0) return false;
        rows[row][4+row]=1;
        for(double& value:rows[row]) value/=scale;
    }
    for(unsigned column=0;column<4;++column) {
        unsigned pivot=column;
        for(unsigned row=column+1;row<4;++row)
            if(std::abs(rows[row][column])>std::abs(rows[pivot][column])) pivot=row;
        if(std::abs(rows[pivot][column])<1e-12) return false;
        for(unsigned at=0;at<8;++at) std::swap(rows[column][at],rows[pivot][at]);
        const double divisor=rows[column][column];
        for(double& value:rows[column]) value/=divisor;
        for(unsigned row=0;row<4;++row) if(row!=column) {
            const double factor=rows[row][column];
            for(unsigned at=0;at<8;++at) rows[row][at]-=factor*rows[column][at];
        }
    }
    std::array<float,16> result{};
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
        const double value=rows[row][4+column];
        if(!std::isfinite(value) || std::abs(value)>1e12) return false;
        result[row*4+column]=static_cast<float>(value);
    }
    output=result; return true;
}

// Explicit native camera metadata, independent of the stock planar billboard.
// Projection/view are row-major matrices multiplying COLUMN vectors; projection
// already names native depth [0,1], and view maps agent coordinates to eye.
struct ImpostorDepthCamera
{
    bool enabled=false;
    Id frame=0;
    Extent extent;
    std::array<float,16> projection{},view{};
    std::array<double,3> coordinateOrigin{};
    std::array<float,3> anchor{};
    bool valid() const
    {
        if(!enabled) return true;
        if(!frame || frame==invalidCompletion || !extent.valid()) return false;
        for(const auto& matrix:{projection,view})
            for(float value:matrix) if(!std::isfinite(value) || std::abs(value)>1e12f) return false;
        for(double value:coordinateOrigin) if(!std::isfinite(value)) return false;
        for(float value:anchor) if(!std::isfinite(value)) return false;
        // The admitted camera is a finite or infinite-far perspective frustum.
        if(projection[0]<=0 || projection[5]<=0 || projection[14]!=-1 || projection[15]!=0 ||
           projection[1]!=0 || projection[3]!=0 || projection[4]!=0 || projection[7]!=0 ||
           projection[8]!=0 || projection[9]!=0 || projection[12]!=0 || projection[13]!=0 ||
           projection[10]>-1 || projection[11]>=0) return false;
        if(view[12]!=0 || view[13]!=0 || view[14]!=0 || view[15]!=1) return false;
        constexpr double rigidTolerance=1e-4;
        for(unsigned a=0;a<3;++a) for(unsigned b=0;b<3;++b) {
            double dot=0; for(unsigned lane=0;lane<3;++lane) dot+=double(view[a*4+lane])*view[b*4+lane];
            if(std::abs(dot-(a==b?1.0:0.0))>rigidTolerance) return false;
        }
        const double determinant=double(view[0])*(double(view[5])*view[10]-double(view[6])*view[9])-
            double(view[1])*(double(view[4])*view[10]-double(view[6])*view[8])+
            double(view[2])*(double(view[4])*view[9]-double(view[5])*view[8]);
        if(std::abs(determinant-1)>rigidTolerance) return false;
        std::array<float,16> inverse{}; return impostorDepthInverse(projection,inverse) && impostorDepthInverse(view,inverse);
    }
    bool validFor(Id expectedFrame,Extent expectedExtent) const
    {
        return !enabled || (valid() && frame==expectedFrame && extent.width==expectedExtent.width &&
            extent.height==expectedExtent.height);
    }
};
struct ImpostorDepthReprojection
{
    std::array<float,16> inverseSourceProjection{},sourceEyeToMainClip{},sourceEyeToMainEye{};
};
inline bool buildImpostorDepthReprojection(const ImpostorDepthCamera& source,const ImpostorDepthCamera& main,
    const std::array<float,16>& observedMvp,const std::array<float,16>& textureMatrix,
    ImpostorDepthReprojection& output,std::string* diagnostic=nullptr)
{
    if(diagnostic) diagnostic->clear();
    const auto fail=[&](const char* reason) { if(diagnostic) *diagnostic=reason; return false; };
    if(!source.enabled || !main.enabled || !source.valid() || !main.valid() || source.frame>main.frame)
        return fail("invalid-impostor-depth-camera");
    if(source.coordinateOrigin!=main.coordinateOrigin || source.anchor!=main.anchor)
        return fail("impostor-depth-coordinate-origin-or-anchor-changed");
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
        if(textureMatrix[row*4+column]!=(row==column?1.f:0.f)) return fail("unsupported-impostor-depth-texture-matrix");
    if(!impostorDepthMatrixMatches(impostorDepthMultiply(main.projection,main.view),observedMvp))
        return fail("impostor-depth-main-mvp-camera-mismatch");
    std::array<float,16> sourceInverseView{},mainInverseView{};
    ImpostorDepthReprojection result;
    if(!impostorDepthInverse(source.projection,result.inverseSourceProjection) ||
       !impostorDepthInverse(source.view,sourceInverseView) || !impostorDepthInverse(main.view,mainInverseView))
        return fail("singular-impostor-depth-camera");
    for(unsigned lane=0;lane<3;++lane)
        if(std::abs(double(sourceInverseView[lane*4+3])-mainInverseView[lane*4+3])>1e-4)
            return fail("impostor-depth-camera-origin-moved");
    result.sourceEyeToMainEye=impostorDepthMultiply(main.view,sourceInverseView);
    result.sourceEyeToMainClip=impostorDepthMultiply(main.projection,result.sourceEyeToMainEye);
    const auto transform=[](const std::array<float,16>& matrix,const std::array<double,4>& p) {
        std::array<double,4> transformed{};
        for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
            transformed[row]+=double(matrix[row*4+column])*p[column];
        return transformed;
    };
    for(unsigned y=0;y<2;++y) for(unsigned x=0;x<2;++x) {
        auto eye=transform(result.inverseSourceProjection,{{x?1.0:-1.0,y?1.0:-1.0,.5,1}});
        if(!std::isfinite(eye[3]) || eye[3]<=1e-8) return fail("impostor-depth-source-frustum-w");
        for(unsigned lane=0;lane<3;++lane) eye[lane]/=eye[3]; eye[3]=1;
        const auto clip=transform(result.sourceEyeToMainClip,eye);
        for(double value:clip) if(!std::isfinite(value)) return fail("nonfinite-impostor-depth-frustum");
        if(clip[3]<=1e-5) return fail("impostor-depth-frustum-behind-main-eye");
    }
    output=result; return true;
}
}
