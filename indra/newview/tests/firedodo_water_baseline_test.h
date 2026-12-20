// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_baseline_probe.h"

static void runWaterBaselineAdmission() {
    using namespace firedodo_native;
    constexpr unsigned w=5,h=3;
    std::vector<float> before(w*h*4,0),after(w*h*4,.5f),original=after,fresh=original;
    std::vector<float> depth(w*h,.4f),freshDepth=depth;
    for(unsigned p=0;p<w*h;++p) original[p*4+3]=1;
    // Last corner is outside the fixed RGB-change mask and clear.
    for(unsigned c=0;c<4;++c) before[14*4+c]=after[14*4+c]=original[14*4+c]=0;
    fresh=original;
    WaterBaselineTrace result;
    const auto check=[&](bool retired=true) {
        result.complete=true; result.first.valid=true;
        const bool available=inspectWaterBaseline(original,fresh,depth,freshDepth,before,after,w,h,retired,result);
        require(available==result.complete,"baseline diagnostic clears unavailable publication"); return available;
    };
    require(check() && result.exactRGBA && result.exactDepth && result.pixels==15 && result.maskPixels==14 &&
        result.rgbaBitPixels==0 && !result.first.valid && !result.worstRGB.valid && !result.worstAlpha.valid,
        "exact non-square baseline has no invented points");
    fresh[4+3]=.75f; // alpha-only, still covered
    fresh[6*4]=.75f; fresh[8*4]=.75f; // equal RGB maxima, first bottom-origin tie wins
    fresh[7*4+3]=0; // mask-interior coverage loss
    fresh[14*4]=-0.f; fresh[14*4+3]=-0.f; // two changed bits, no numeric delta/coverage
    freshDepth[14]=-0.f; depth[14]=0;
    const auto savedOriginal=original,savedFresh=fresh,savedBefore=before,savedAfter=after;
    require(check() && !result.exactRGBA && !result.exactDepth && result.rgbaBitPixels==5 &&
        result.rgbBitPixels==3 && result.alphaBitPixels==3 && result.alphaOnlyPixels==2 &&
        result.numericRgbaPixels==4 && result.bitOnlyPixels==1 && result.maskChangedPixels==4 &&
        result.outsideMaskChangedPixels==1 && result.channelBitPixels==std::array<std::uint64_t,4>{3,0,0,3} &&
        result.maximumChannelDelta==std::array<double,4>{.25,0,0,1} && result.depthBitPixels==1 &&
        result.maximumDepthDelta==0 && result.coverageLost==1 && result.coverageAdded==0,
        "RGB/alpha-only/signed-zero, per-channel bits versus numeric deltas, immutable mask and depth bits");
    require(result.first.x==1 && result.first.y==0 && result.worstRGB.x==1 && result.worstRGB.y==1 &&
        result.worstAlpha.x==2 && result.worstAlpha.y==1 && result.firstCoverage.x==2 && result.firstCoverage.y==1 &&
        result.firstOutsideMask.x==4 && result.firstOutsideMask.y==2 &&
        result.firstOutsideMask.originalBits[0]==0 && result.firstOutsideMask.freshBits[0]==0x80000000u &&
        result.firstOutsideMask.imageEdge && !result.firstOutsideMask.productionMask &&
        result.maskInteriorChangedPixels==2 && result.maskBoundaryChangedPixels==2 && result.imageEdgeChangedPixels==2,
        "five bounded roles, stable ties, opposite signed-zero bits, interior and boundary locations");
    require(std::memcmp(original.data(),savedOriginal.data(),original.size()*sizeof(float))==0 &&
        std::memcmp(fresh.data(),savedFresh.data(),fresh.size()*sizeof(float))==0 && before==savedBefore && after==savedAfter,
        "inspection cannot mutate baseline or inputs");
    before[5*4]=after[5*4]; before[5*4+1]=after[5*4+1]; before[5*4+2]=after[5*4+2];
    require(check() && !result.worstRGB.maskInterior && result.maskInteriorChangedPixels==1,
        "production-mask hole, not replay alpha, determines interior");
    fresh=original; fresh[14*4+3]=1; freshDepth=depth;
    require(check() && result.alphaOnlyPixels==1 && result.coverageAdded==1 && result.coverageLost==0 &&
        result.firstCoverage.x==4 && result.firstCoverage.y==2 && !result.firstCoverage.productionMask,
        "alpha-only gained coverage outside fixed mask remains visible");
    require(!check(false) && !result.first.valid && result.pixels==0,"unretired copies cannot appear equal");
    const auto reject=[&](const std::vector<float>& o,const std::vector<float>& f,const std::vector<float>& od,
        const std::vector<float>& fd,const std::vector<float>& b,const std::vector<float>& a,unsigned width=5,unsigned height=3) {
        result.complete=true; result.first.valid=true; result.rgbaBitPixels=99;
        require(!inspectWaterBaseline(o,f,od,fd,b,a,width,height,true,result) && !result.complete &&
            !result.first.valid && result.rgbaBitPixels==0 && !result.exactRGBA && !result.exactDepth,
            "invalid baseline arrays clear every statistic and agreement flag");
    };
    auto shortColor=fresh; shortColor.pop_back(); auto shortDepth=depth; shortDepth.pop_back();
    reject(shortColor,fresh,depth,depth,before,after); reject(original,shortColor,depth,depth,before,after);
    reject(original,fresh,shortDepth,depth,before,after); reject(original,fresh,depth,shortDepth,before,after);
    reject(original,fresh,depth,depth,shortColor,after); reject(original,fresh,depth,depth,before,shortColor);
    reject(original,fresh,depth,depth,before,after,0); reject(original,fresh,depth,depth,before,after,w,0);
    reject(original,fresh,depth,depth,before,after,4097); reject(original,fresh,depth,depth,before,after,w,4097);
    for(float bad:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        auto invalid=fresh; invalid.back()=bad;
        reject(invalid,fresh,depth,depth,before,after); reject(original,invalid,depth,depth,before,after);
        reject(original,fresh,depth,depth,invalid,after); reject(original,fresh,depth,depth,before,invalid);
    }
    for(float bad:{-1.f,1.01f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        auto invalid=depth; invalid.back()=bad;
        reject(original,fresh,invalid,depth,before,after); reject(original,fresh,depth,invalid,before,after);
    }
    before=after; fresh=original;
    require(check() && result.maskPixels==0 && result.exactRGBA,
        "empty production mask does not hide global observer evidence or invent correction admission");
    std::cout<<"[PASS] Original baseline localization: RGB/alpha/signed-zero, channel bits/deltas, fixed-mask boundaries/holes, five stable roles, coverage, depth, immutable inputs and unavailable negatives"<<std::endl;
}
