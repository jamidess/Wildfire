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
// Observations ONLY: never change the raw whole-image anchor or its tolerance.
// Tightly packed decoded RGBA in the same bottom-row-first capture convention.
struct WaterObserverDriftPoint {
    unsigned x=0,y=0;
    std::array<float,4> original{},observer{};
    double rgbDelta=0,alphaDelta=0;
    bool valid=false,inGLMask=false;
};
inline WaterObserverDriftPoint waterObserverDriftPoint(const std::vector<float>& original,
    const std::vector<float>& observer,const std::vector<float>& before,const std::vector<float>& after,
    unsigned width,std::size_t pixel) {
    WaterObserverDriftPoint result;
    if(!width || width>4096 || original.size()%4 || original.size()!=observer.size() ||
        before.size()!=original.size() || after.size()!=original.size() || pixel>=original.size()/4)return result;
    for(unsigned c=0;c<4;++c)if(!std::isfinite(original[pixel*4+c]) || !std::isfinite(observer[pixel*4+c]) ||
        !std::isfinite(before[pixel*4+c]) || !std::isfinite(after[pixel*4+c]))return result;
    result.valid=true;result.x=unsigned(pixel%width);result.y=unsigned(pixel/width);
    const auto at=pixel*4;
    for(unsigned c=0;c<4;++c) {
        result.original[c]=original[at+c];result.observer[c]=observer[at+c];
        const double delta=std::abs(double(observer[at+c])-original[at+c]);
        if(c<3) { result.rgbDelta=std::max(result.rgbDelta,delta);result.inGLMask=result.inGLMask || before[at+c]!=after[at+c]; }
        else result.alphaDelta=delta;
    }
    return result;
}
struct WaterObserverDrift {
    std::uint64_t pixels=0,rgbBitChanged=0,alphaBitChanged=0,rgbaBitChanged=0;
    std::uint64_t maskChanged=0,outsideMaskChanged=0,aboveThreshold=0;
    double maximumRGB=0,maximumAlpha=0;
    std::array<WaterObserverDriftPoint,8> largest{};
    unsigned count=0;
    bool complete=false;
};
inline bool measureWaterObserverDrift(const std::vector<float>& original,const std::vector<float>& observer,
    const std::vector<float>& before,const std::vector<float>& after,unsigned width,unsigned height,
    double threshold,WaterObserverDrift& result) {
    result={};const auto pixels=std::uint64_t(width)*height;
    if(!width || !height || width>4096 || height>4096 || pixels>4194304 ||
        !std::isfinite(threshold) || threshold<=0 || original.size()!=pixels*4 ||
        observer.size()!=original.size() || before.size()!=original.size() || after.size()!=original.size())return false;
    WaterObserverDrift drift;drift.pixels=pixels;
    for(std::size_t pixel=0;pixel<pixels;++pixel) {
        const auto at=pixel*4;bool rgb=false,alpha=false;
        for(unsigned c=0;c<4;++c) {
            if(!std::isfinite(original[at+c]) || !std::isfinite(observer[at+c]) ||
                !std::isfinite(before[at+c]) || !std::isfinite(after[at+c]))return false;
            const bool changed=std::memcmp(&original[at+c],&observer[at+c],sizeof(float))!=0;
            if(c<3)rgb=rgb || changed;else alpha=changed;
        }
        const auto point=waterObserverDriftPoint(original,observer,before,after,width,pixel);
        drift.rgbBitChanged+=rgb;drift.alphaBitChanged+=alpha;drift.rgbaBitChanged+=rgb || alpha;
        drift.maximumRGB=std::max(drift.maximumRGB,point.rgbDelta);drift.maximumAlpha=std::max(drift.maximumAlpha,point.alphaDelta);
        drift.aboveThreshold+=point.rgbDelta>threshold;
        if(!(rgb || alpha))continue;
        if(point.inGLMask)++drift.maskChanged;else ++drift.outsideMaskChanged;
        const double score=std::max(point.rgbDelta,point.alphaDelta);unsigned insert=0;
        // Stable scan-order ties; include bit-only signed-zero changes as well.
        while(insert<drift.count && std::max(drift.largest[insert].rgbDelta,drift.largest[insert].alphaDelta)>=score)++insert;
        if(insert<drift.largest.size()) {
            const unsigned last=std::min<unsigned>(drift.count,unsigned(drift.largest.size()-1));
            for(unsigned p=last;p>insert;--p)drift.largest[p]=drift.largest[p-1];
            drift.largest[insert]=point;drift.count=std::min<unsigned>(drift.count+1,unsigned(drift.largest.size()));
        }
    }
    drift.complete=true;result=drift;return true;
}
} // namespace firedodo_native
