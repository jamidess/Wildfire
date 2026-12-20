// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include "firedodo_native_water_precision.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace firedodo_native
{
// Actual production color target immediately before the same water draw.
// This is not the refraction texture, a tonemapped screenshot or another frame.
struct WaterColorReference
{
    Id frame=0,nativeEpochBefore=0;
    std::uint32_t width=0,height=0,framebuffer=0,texture=0,drawBuffer=0;
    std::uint32_t internalFormat=0;
    std::vector<float> color;
    bool valid() const
    {
        return frame && framebuffer && texture && width && height &&
            waterColorPrecisionFromGL(internalFormat)!=WaterColorPrecision::Unspecified &&
            width<=4096 && height<=4096 && color.size()==std::size_t(width)*height*4;
    }
};

struct WaterColorError
{
    std::uint64_t samples=0,mismatchedPixels=0;
    double meanAbsoluteError=0;
    float maximumError=0;
};

struct WaterColorErrorPixel
{
    bool valid=false,interior=false,nativeMissing=false;
    std::uint32_t x=0,y=0; // bottom-row-first, matching the measured GL/native data
    float maximumError=0;
    std::array<float,3> before{},production{},native{};
};

// A candidate maximum is a location, NOT a replacement baseline color. Rebind
// it to the immutable original native raster before original-term admission.
inline bool rebaseWaterProbePoint(const WaterColorErrorPixel& location,
    const std::vector<float>& baseline,std::uint32_t width,std::uint32_t height,
    WaterColorErrorPixel& result)
{
    result={};
    if(!location.valid || !width || !height || width>4096 || height>4096 ||
       location.x>=width || location.y>=height || baseline.size()!=std::size_t(width)*height*4) return false;
    const auto offset=(std::size_t(location.y)*width+location.x)*4;
    WaterColorErrorPixel candidate=location;
    candidate.maximumError=0;
    for(unsigned c=0;c<4;++c) {
        if(!std::isfinite(baseline[offset+c])) return false;
        if(c<3) {
            if(!std::isfinite(location.before[c]) || !std::isfinite(location.production[c])) return false;
            candidate.native[c]=baseline[offset+c];
            const float error=std::abs(candidate.native[c]-candidate.production[c]);
            if(!std::isfinite(error)) return false;
            candidate.maximumError=std::max(candidate.maximumError,error);
        }
    }
    candidate.nativeMissing=baseline[offset+3]<=0;
    result=candidate; return true;
}

struct WaterMissingCoveragePoint
{
    WaterColorErrorPixel pixel;
    // 5x5 neighborhood, bit (dy+2)*5+dx+2, bottom row first. Out-of-image
    // cells have no valid bit; they are not evidence of missing coverage.
    std::uint32_t validMask=0,changedMask=0,nativeMask=0;
    // Chebyshev distance 1 or 2; zero means no covered neighbor within radius 2.
    unsigned nearestDistance=0;
    int nearestDx=0,nearestDy=0;
};

struct WaterCoverageObservation
{
    std::uint64_t nativePixels=0,nativeUnchangedPixels=0,missingInteriorPixels=0;
    std::uint64_t missingViewportBorderPixels=0,missingRows=0,maximumMissingInRow=0;
    // Missing pixels with native coverage at radius 1, radius 2, or none within 2.
    std::array<std::uint64_t,3> missingNeighborCounts{};
    // Half-open bounds, valid only when the comparison has missing pixels.
    std::uint32_t minX=0,minY=0,maxX=0,maxY=0,maximumMissingRow=0;
};

struct WaterColorRegion
{
    WaterColorError raw,interiorRaw;
    std::uint64_t nativeMissingPixels=0,nativeBrighterPixels=0,nativeDarkerPixels=0;
    // Native minus production, averaged per changed pixel, separately for RGB.
    std::array<double,3> signedMeanDelta{};
    WaterColorErrorPixel worst;
    WaterMissingCoveragePoint worstMissing;
};

struct WaterColorComparison
{
    std::uint64_t pixels=0,changedPixels=0,nativeMissingPixels=0,interiorPixels=0;
    WaterColorError raw,clamped,interiorRaw;
    static constexpr unsigned columns=4,rows=4;
    std::array<WaterColorRegion,columns*rows> regions{};
    // Max absolute RGB error per changed pixel, inclusive upper bin boundaries.
    static constexpr std::array<float,6> errorLimits{{.002f,.01f,.05f,.1f,.25f,.5f}};
    std::array<std::uint64_t,7> histogram{},interiorHistogram{};
    WaterColorErrorPixel worst;
    WaterCoverageObservation coverage;
};

// GL RGB before/after changes give a lower bound on visible production water:
// unchanged water pixels are intentionally not claimed as covered. Native
// diagnostic alpha is a coverage marker only, never compared to GL's alpha.
// Missing native coverage remains a mismatch, rather than shrinking the mask.
inline bool compareWaterColor(const std::vector<float>& before,
    const std::vector<float>& after,const std::vector<float>& native,
    std::uint32_t width,std::uint32_t height,float tolerance,WaterColorComparison& result)
{
    result={};
    if(!width || !height || width>4096 || height>4096 ||
       !std::isfinite(tolerance) || tolerance<0.f) return false;
    const std::size_t pixels=std::size_t(width)*height;
    if(before.size()!=pixels*4 || after.size()!=pixels*4 || native.size()!=pixels*4)
        return false;
    std::vector<std::uint8_t> changed(pixels,0);
    for(std::size_t pixel=0;pixel<pixels;++pixel)
    {
        const auto offset=pixel*4;
        for(unsigned channel=0;channel<4;++channel)
        {
            if(!std::isfinite(before[offset+channel]) ||
               !std::isfinite(after[offset+channel]) ||
               !std::isfinite(native[offset+channel])) return false;
            if(channel<3 && before[offset+channel]!=after[offset+channel]) changed[pixel]=1;
        }
    }
    // Publish only a complete finite measurement, including its localization.
    WaterColorComparison candidate;
    candidate.pixels=pixels;
    const auto accumulate=[&](WaterColorError& error,std::size_t offset,bool clamp,bool missing)
    {
        ++error.samples; bool mismatch=missing;
        for(unsigned channel=0;channel<3;++channel)
        {
            const float actual=clamp?std::clamp(native[offset+channel],0.f,1.f):
                native[offset+channel];
            const float delta=std::abs(after[offset+channel]-actual);
            if(!std::isfinite(delta)) return false;
            error.meanAbsoluteError+=delta;
            error.maximumError=std::max(error.maximumError,delta);
            mismatch=mismatch || delta>tolerance;
        }
        error.mismatchedPixels+=mismatch; return true;
    };
    std::uint64_t rowMissing=0;
    for(std::uint32_t y=0;y<height;++y) for(std::uint32_t x=0;x<width;++x)
    {
        const auto pixel=std::size_t(y)*width+x;
        const bool covered=native[pixel*4+3]>0.f;
        candidate.coverage.nativePixels+=covered;
        candidate.coverage.nativeUnchangedPixels+=covered && !changed[pixel];
        // Finish each row even if its last pixel has unchanged production RGB.
        const auto finishRow=[&]() {
            if(x+1!=width) return;
            candidate.coverage.missingRows+=rowMissing!=0;
            if(rowMissing>candidate.coverage.maximumMissingInRow) {
                candidate.coverage.maximumMissingInRow=rowMissing;
                candidate.coverage.maximumMissingRow=y;
            }
            rowMissing=0;
        };
        if(!changed[pixel]) { finishRow(); continue; }
        ++candidate.changedPixels; const auto offset=pixel*4;
        const bool missing=!covered;
        candidate.nativeMissingPixels+=missing;
        if(!accumulate(candidate.raw,offset,false,missing) ||
           !accumulate(candidate.clamped,offset,true,missing)) return false;
        bool interior=x>0 && y>0 && x+1<width && y+1<height;
        for(int dy=-1;dy<=1 && interior;++dy) for(int dx=-1;dx<=1;++dx)
            interior=interior && changed[std::size_t(int(y)+dy)*width+std::size_t(int(x)+dx)];
        if(interior)
        {
            ++candidate.interiorPixels;
            if(!accumulate(candidate.interiorRaw,offset,false,missing)) return false;
        }
        const unsigned column=unsigned(std::uint64_t(x)*WaterColorComparison::columns/width);
        const unsigned row=unsigned(std::uint64_t(y)*WaterColorComparison::rows/height);
        auto& region=candidate.regions[row*WaterColorComparison::columns+column];
        if(!accumulate(region.raw,offset,false,missing) ||
           (interior && !accumulate(region.interiorRaw,offset,false,missing))) return false;
        region.nativeMissingPixels+=missing;
        float maximum=0; bool brighter=false,darker=false;
        for(unsigned channel=0;channel<3;++channel)
        {
            const double signedDelta=double(native[offset+channel])-after[offset+channel];
            region.signedMeanDelta[channel]+=signedDelta;
            brighter=brighter || signedDelta>tolerance;
            darker=darker || signedDelta<-double(tolerance);
            maximum=std::max(maximum,std::abs(after[offset+channel]-native[offset+channel]));
        }
        region.nativeBrighterPixels+=brighter; region.nativeDarkerPixels+=darker;
        unsigned bin=0;
        while(bin<WaterColorComparison::errorLimits.size() &&
              maximum>WaterColorComparison::errorLimits[bin]) ++bin;
        ++candidate.histogram[bin];
        if(interior) ++candidate.interiorHistogram[bin];
        WaterColorErrorPixel point;
        point.valid=true; point.x=x; point.y=y; point.maximumError=maximum;
        point.interior=interior; point.nativeMissing=missing;
        for(unsigned channel=0;channel<3;++channel)
        {
            point.before[channel]=before[offset+channel];
            point.production[channel]=after[offset+channel]; point.native[channel]=native[offset+channel];
        }
        if(!region.worst.valid || maximum>region.worst.maximumError) region.worst=point;
        if(!candidate.worst.valid || maximum>candidate.worst.maximumError) candidate.worst=point;
        if(missing)
        {
            ++rowMissing;
            auto& coverage=candidate.coverage;
            coverage.missingInteriorPixels+=interior;
            coverage.missingViewportBorderPixels+=x==0 || y==0 || x+1==width || y+1==height;
            if(candidate.nativeMissingPixels==1) {
                coverage.minX=x; coverage.minY=y; coverage.maxX=x+1; coverage.maxY=y+1;
            } else {
                coverage.minX=std::min(coverage.minX,x); coverage.minY=std::min(coverage.minY,y);
                coverage.maxX=std::max(coverage.maxX,x+1); coverage.maxY=std::max(coverage.maxY,y+1);
            }
            WaterMissingCoveragePoint neighborhood; neighborhood.pixel=point;
            for(int dy=-2;dy<=2;++dy) for(int dx=-2;dx<=2;++dx)
            {
                const int nx=int(x)+dx,ny=int(y)+dy;
                if(nx<0 || ny<0 || nx>=int(width) || ny>=int(height)) continue;
                const auto bit=std::uint32_t(1)<<unsigned((dy+2)*5+dx+2);
                const auto neighbor=std::size_t(ny)*width+std::size_t(nx);
                neighborhood.validMask|=bit;
                if(changed[neighbor]) neighborhood.changedMask|=bit;
                if(native[neighbor*4+3]<=0.f) continue;
                neighborhood.nativeMask|=bit;
                const auto distance=unsigned(std::max(std::abs(dx),std::abs(dy)));
                if(!neighborhood.nearestDistance || distance<neighborhood.nearestDistance) {
                    neighborhood.nearestDistance=distance;
                    neighborhood.nearestDx=dx; neighborhood.nearestDy=dy;
                }
            }
            ++coverage.missingNeighborCounts[neighborhood.nearestDistance?
                neighborhood.nearestDistance-1:2];
            if(!region.worstMissing.pixel.valid || maximum>region.worstMissing.pixel.maximumError)
                region.worstMissing=neighborhood;
        }
        finishRow();
    }
    const auto finish=[](WaterColorError& error) {
        if(error.samples) error.meanAbsoluteError/=double(error.samples)*3.0; };
    finish(candidate.raw); finish(candidate.clamped); finish(candidate.interiorRaw);
    for(auto& region:candidate.regions)
    {
        finish(region.raw); finish(region.interiorRaw);
        if(region.raw.samples) for(double& delta:region.signedMeanDelta) delta/=double(region.raw.samples);
    }
    if(!candidate.changedPixels) return false;
    result=candidate; return true;
}
}
