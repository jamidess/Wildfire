// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace firedodo_native {
inline std::uint32_t waterBaselineFloatBits(float value) {
    static_assert(sizeof(float)==sizeof(std::uint32_t),"32-bit float evidence");
    std::uint32_t bits=0; std::memcpy(&bits,&value,sizeof(bits)); return bits;
}
struct WaterBaselinePixel {
    std::uint32_t x=0,y=0;
    std::array<float,4> original{},fresh{},before{},after{};
    std::array<std::uint32_t,4> originalBits{},freshBits{};
    float originalDepth=0,freshDepth=0;
    double rgbDelta=0,alphaDelta=0;
    bool valid=false,productionMask=false,maskInterior=false,imageEdge=false;
    bool originalCovered=false,freshCovered=false;
};
// Observer only. Availability is NOT original-reference admission. All inputs
// are immutable, already retired, bottom-row-first decoded copies. No epsilon,
// GPU pass, image-sized scratch allocation or replacement baseline is used.
struct WaterBaselineTrace {
    std::uint64_t pixels=0,maskPixels=0,rgbaBitPixels=0,rgbBitPixels=0,alphaBitPixels=0,alphaOnlyPixels=0;
    std::uint64_t numericRgbaPixels=0,bitOnlyPixels=0,maskChangedPixels=0,outsideMaskChangedPixels=0;
    std::uint64_t imageEdgeChangedPixels=0,maskBoundaryChangedPixels=0,maskInteriorChangedPixels=0;
    std::uint64_t coverageAdded=0,coverageLost=0,depthBitPixels=0;
    std::array<std::uint64_t,4> channelBitPixels{};
    std::array<double,4> maximumChannelDelta{};
    double maximumDepthDelta=0;
    WaterBaselinePixel first,worstRGB,worstAlpha,firstCoverage,firstOutsideMask;
    bool exactRGBA=false,exactDepth=false,complete=false;
};
inline bool inspectWaterBaseline(const std::vector<float>& original,const std::vector<float>& fresh,
    const std::vector<float>& originalDepth,const std::vector<float>& freshDepth,
    const std::vector<float>& before,const std::vector<float>& after,
    std::uint32_t width,std::uint32_t height,bool retired,WaterBaselineTrace& result) {
    result={};
    if(!retired || !width || !height || width>4096 || height>4096) return false;
    const auto pixels=std::size_t(width)*height;
    if(original.size()!=pixels*4 || fresh.size()!=pixels*4 || before.size()!=pixels*4 || after.size()!=pixels*4 ||
       originalDepth.size()!=pixels || freshDepth.size()!=pixels) return false;
    WaterBaselineTrace trace; trace.pixels=pixels;
    const auto maskAt=[&](std::size_t p) {
        for(unsigned c=0;c<3;++c) if(before[p*4+c]!=after[p*4+c]) return true;
        return false;
    };
    for(std::size_t p=0;p<pixels;++p) {
        const auto i=p*4;
        const float od=originalDepth[p],fd=freshDepth[p];
        if(!std::isfinite(od) || !std::isfinite(fd) || od<0 || od>1 || fd<0 || fd>1) return false;
        trace.depthBitPixels+=waterBaselineFloatBits(od)!=waterBaselineFloatBits(fd);
        trace.maximumDepthDelta=std::max(trace.maximumDepthDelta,std::abs(double(fd)-od));
        bool rgb=false,alpha=false,numeric=false;
        double rgbDelta=0,alphaDelta=0;
        for(unsigned c=0;c<4;++c) {
            if(!std::isfinite(original[i+c]) || !std::isfinite(fresh[i+c]) ||
               !std::isfinite(before[i+c]) || !std::isfinite(after[i+c])) return false;
            const bool bits=waterBaselineFloatBits(original[i+c])!=waterBaselineFloatBits(fresh[i+c]);
            const double delta=std::abs(double(fresh[i+c])-original[i+c]);
            trace.channelBitPixels[c]+=bits;
            trace.maximumChannelDelta[c]=std::max(trace.maximumChannelDelta[c],delta);
            numeric=numeric || original[i+c]!=fresh[i+c];
            if(c<3) { rgb=rgb || bits; rgbDelta=std::max(rgbDelta,delta); }
            else { alpha=bits; alphaDelta=delta; }
        }
        const bool mask=maskAt(p),changed=rgb || alpha;
        trace.maskPixels+=mask;
        trace.rgbaBitPixels+=changed; trace.rgbBitPixels+=rgb; trace.alphaBitPixels+=alpha;
        trace.alphaOnlyPixels+=alpha && !rgb; trace.numericRgbaPixels+=numeric;
        trace.bitOnlyPixels+=changed && !numeric;
        const bool oc=original[i+3]>0,fc=fresh[i+3]>0;
        trace.coverageAdded+=!oc && fc; trace.coverageLost+=oc && !fc;
        if(!changed) continue;
        WaterBaselinePixel point; point.valid=true;
        point.x=std::uint32_t(p%width); point.y=std::uint32_t(p/width);
        point.imageEdge=point.x==0 || point.y==0 || point.x+1==width || point.y+1==height;
        point.productionMask=mask; point.maskInterior=mask && !point.imageEdge;
        for(int dy=-1;dy<=1 && point.maskInterior;++dy) for(int dx=-1;dx<=1;++dx)
            point.maskInterior=point.maskInterior &&
                maskAt(std::size_t(int(point.y)+dy)*width+std::size_t(int(point.x)+dx));
        point.originalDepth=od; point.freshDepth=fd; point.originalCovered=oc; point.freshCovered=fc;
        point.rgbDelta=rgbDelta; point.alphaDelta=alphaDelta;
        for(unsigned c=0;c<4;++c) {
            point.original[c]=original[i+c]; point.fresh[c]=fresh[i+c];
            point.before[c]=before[i+c]; point.after[c]=after[i+c];
            point.originalBits[c]=waterBaselineFloatBits(original[i+c]); point.freshBits[c]=waterBaselineFloatBits(fresh[i+c]);
        }
        trace.maskChangedPixels+=mask; trace.outsideMaskChangedPixels+=!mask;
        trace.imageEdgeChangedPixels+=point.imageEdge;
        trace.maskBoundaryChangedPixels+=mask && !point.maskInterior;
        trace.maskInteriorChangedPixels+=point.maskInterior;
        if(!trace.first.valid) trace.first=point;
        if(rgb && (!trace.worstRGB.valid || rgbDelta>trace.worstRGB.rgbDelta)) trace.worstRGB=point;
        if(alpha && (!trace.worstAlpha.valid || alphaDelta>trace.worstAlpha.alphaDelta)) trace.worstAlpha=point;
        if(oc!=fc && !trace.firstCoverage.valid) trace.firstCoverage=point;
        if(!mask && !trace.firstOutsideMask.valid) trace.firstOutsideMask=point;
    }
    trace.exactRGBA=trace.rgbaBitPixels==0; trace.exactDepth=trace.depthBitPixels==0;
    trace.complete=true; result=trace; return true;
}
} // namespace firedodo_native
