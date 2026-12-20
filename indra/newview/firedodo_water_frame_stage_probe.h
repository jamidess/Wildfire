// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water_compare.h"
#include "firedodo_water_primitive_stage.h"
#include <cstring>

namespace firedodo_native {
struct WaterFrameStagePixel {
    std::uint32_t x=0,y=0;
    std::array<float,4> before{},production{},baseline{},candidate{};
    float baselineDepth=0,candidateDepth=0,baselineError=0,candidateError=0;
    double errorIncrease=0;
    bool valid=false,interior=false,baselineCovered=false,candidateCovered=false;
};
struct WaterFrameStageRegion {
    std::uint64_t improved=0,worse=0,equal=0,unavailable=0,newMismatches=0,recoveredMismatches=0;
    WaterFrameStagePixel worstRegression;
};
// All arrays are bottom-row-first from the SAME retired capture. Before/after
// production RGB, never candidate coverage, defines the comparison mask.
struct WaterFrameStageTrace {
    WaterColorComparison baseline{},candidate{};
    std::uint64_t comparablePixels=0,unavailablePixels=0,improvedPixels=0,worsePixels=0,equalPixels=0;
    std::uint64_t newMismatches=0,recoveredMismatches=0,changedRGBPixels=0,outsideMaskChangedRGB=0;
    std::uint64_t coverageAdded=0,coverageLost=0,maskCoverageAdded=0,maskCoverageLost=0;
    std::uint64_t changedDepthPixels=0,depthBoundViolations=0;
    double maximumNativeDepthDelta=0;
    // Bounded locations, ordered by descending increase in max absolute RGB
    // error. Equal increases retain bottom-row-first scan order, no threshold.
    std::array<WaterFrameStagePixel,8> largestRegressions{};
    unsigned regressionLocations=0;
    // Newly crossing the SAME fixed tolerance, not merely the largest increases.
    std::array<WaterFrameStagePixel,3> largestNewMismatches{};
    unsigned newMismatchLocations=0;
    std::array<WaterFrameStageRegion,WaterColorComparison::columns*WaterColorComparison::rows> pairedRegions{};
    WaterFrameStagePixel baselineWorst,candidateWorst,worstLostCoverage;
    WaterFrameStagePixel outsideMaskWorst;
    float outsideMaskMaximumRGBDelta=0;
    bool exactRGBA=false,exactDepth=false,complete=false;
};
inline bool waterFrameBitsEqual(const std::vector<float>& a,const std::vector<float>& b) {
    return a.size()==b.size() && !a.empty() && std::memcmp(a.data(),b.data(),a.size()*sizeof(float))==0;
}
inline bool makeWaterFramePairTrace(bool exactControl,const std::vector<float>& before,
    const std::vector<float>& after,const std::vector<float>& baseline,const std::vector<float>& baselineDepth,
    const std::vector<float>& candidate,const std::vector<float>& candidateDepth,
    std::uint32_t width,std::uint32_t height,float tolerance,bool originalBaselineExact,
    bool retiredControlsAccepted,WaterFrameStageTrace& result) {
    result={};
    if(!originalBaselineExact || !retiredControlsAccepted || !width || !height || width>4096 || height>4096)
        return false;
    const auto pixels=std::size_t(width)*height;
    if(baselineDepth.size()!=pixels || candidateDepth.size()!=pixels) return false;
    WaterFrameStageTrace trace;
    if(!compareWaterColor(before,after,baseline,width,height,tolerance,trace.baseline) ||
       !compareWaterColor(before,after,candidate,width,height,tolerance,trace.candidate)) return false;
    trace.exactRGBA=waterFrameBitsEqual(baseline,candidate);
    trace.exactDepth=waterFrameBitsEqual(baselineDepth,candidateDepth);
    if(exactControl && (!trace.exactRGBA || !trace.exactDepth)) return false;
    const auto productionChanged=[&](std::size_t p) {
        for(unsigned c=0;c<3;++c) if(before[p*4+c]!=after[p*4+c]) return true;
        return false;
    };
    const auto pointAt=[&](std::size_t p,float be,float ce) {
        WaterFrameStagePixel point; point.valid=true;
        point.x=std::uint32_t(p%width); point.y=std::uint32_t(p/width);
        point.baselineError=be; point.candidateError=ce; point.errorIncrease=double(ce)-be;
        point.baselineDepth=baselineDepth[p]; point.candidateDepth=candidateDepth[p];
        point.baselineCovered=baseline[p*4+3]>0; point.candidateCovered=candidate[p*4+3]>0;
        for(unsigned c=0;c<4;++c) {
            point.before[c]=before[p*4+c]; point.production[c]=after[p*4+c];
            point.baseline[c]=baseline[p*4+c]; point.candidate[c]=candidate[p*4+c];
        }
        point.interior=point.x>0 && point.y>0 && point.x+1<width && point.y+1<height;
        for(int dy=-1;dy<=1 && point.interior;++dy) for(int dx=-1;dx<=1;++dx)
            point.interior=point.interior && productionChanged(std::size_t(int(point.y)+dy)*width+std::size_t(int(point.x)+dx));
        return point;
    };
    for(std::size_t p=0;p<pixels;++p) {
        const float bd=baselineDepth[p],cd=candidateDepth[p];
        // 1 is legal far/clear depth globally. This native/native observation
        // is NOT the sparse .05 GL/native admission or a full GL depth proof.
        if(!std::isfinite(bd) || !std::isfinite(cd) || bd<0 || bd>1 || cd<0 || cd>1) return false;
        const double depthDelta=std::abs(double(cd)-bd);
        trace.maximumNativeDepthDelta=std::max(trace.maximumNativeDepthDelta,depthDelta);
        trace.changedDepthPixels+=bd!=cd;
        trace.depthBoundViolations+=depthDelta>.05;
        const auto i=p*4;
        const bool bc=baseline[i+3]>0,cc=candidate[i+3]>0;
        trace.coverageAdded+=!bc && cc; trace.coverageLost+=bc && !cc;
        bool mask=false,changed=false; float be=0,ce=0;
        for(unsigned c=0;c<3;++c) {
            mask=mask || before[i+c]!=after[i+c];
            changed=changed || baseline[i+c]!=candidate[i+c];
            be=std::max(be,std::abs(after[i+c]-baseline[i+c]));
            ce=std::max(ce,std::abs(after[i+c]-candidate[i+c]));
        }
        trace.changedRGBPixels+=changed;
        trace.outsideMaskChangedRGB+=!mask && changed;
        if(!mask && changed){
            float delta=0;for(unsigned c=0;c<3;++c)delta=std::max(delta,std::abs(candidate[i+c]-baseline[i+c]));
            if(!trace.outsideMaskWorst.valid || delta>trace.outsideMaskMaximumRGBDelta){
                trace.outsideMaskMaximumRGBDelta=delta;trace.outsideMaskWorst=pointAt(p,be,ce);
            }
        }
        // Coverage loss outside the RGB-change mask also needs an owner probe.
        if(bc && !cc && (!trace.worstLostCoverage.valid || ce>trace.worstLostCoverage.candidateError))
            trace.worstLostCoverage=pointAt(p,be,ce);
        if(!mask) continue;
        const auto x=std::uint32_t(p%width),y=std::uint32_t(p/width);
        const unsigned region=unsigned(std::uint64_t(y)*WaterColorComparison::rows/height)*WaterColorComparison::columns+
            unsigned(std::uint64_t(x)*WaterColorComparison::columns/width);
        auto& pairedRegion=trace.pairedRegions[region];
        if(x==trace.baseline.worst.x && y==trace.baseline.worst.y) trace.baselineWorst=pointAt(p,be,ce);
        if(x==trace.candidate.worst.x && y==trace.candidate.worst.y) trace.candidateWorst=pointAt(p,be,ce);
        trace.maskCoverageAdded+=!bc && cc; trace.maskCoverageLost+=bc && !cc;
        const bool bm=!bc || be>tolerance,cm=!cc || ce>tolerance;
        trace.newMismatches+=!bm && cm; trace.recoveredMismatches+=bm && !cm;
        pairedRegion.newMismatches+=!bm && cm; pairedRegion.recoveredMismatches+=bm && !cm;
        if(!bm && cm)for(unsigned rank=0;rank<trace.largestNewMismatches.size();++rank) {
            if(trace.largestNewMismatches[rank].valid && ce<=trace.largestNewMismatches[rank].candidateError)continue;
            for(unsigned next=unsigned(trace.largestNewMismatches.size())-1;next>rank;--next)
                trace.largestNewMismatches[next]=trace.largestNewMismatches[next-1];
            trace.largestNewMismatches[rank]=pointAt(p,be,ce);
            trace.newMismatchLocations=std::min(trace.newMismatchLocations+1,unsigned(trace.largestNewMismatches.size()));
            break;
        }
        // Never label vanished coverage as improved, even if its clear RGB
        // happens to be numerically closer. Keep it in the fixed denominator.
        if(!bc || !cc) { ++trace.unavailablePixels; ++pairedRegion.unavailable; continue; }
        ++trace.comparablePixels;
        trace.improvedPixels+=ce<be; trace.worsePixels+=ce>be; trace.equalPixels+=ce==be;
        pairedRegion.improved+=ce<be; pairedRegion.worse+=ce>be; pairedRegion.equal+=ce==be;
        if(ce>be) {
            const auto point=pointAt(p,be,ce);
            if(!pairedRegion.worstRegression.valid || point.errorIncrease>pairedRegion.worstRegression.errorIncrease)
                pairedRegion.worstRegression=point;
            for(unsigned rank=0;rank<trace.largestRegressions.size();++rank) {
                if(trace.largestRegressions[rank].valid &&
                   point.errorIncrease<=trace.largestRegressions[rank].errorIncrease) continue;
                for(unsigned next=unsigned(trace.largestRegressions.size())-1;next>rank;--next)
                    trace.largestRegressions[next]=trace.largestRegressions[next-1];
                trace.largestRegressions[rank]=point;
                trace.regressionLocations=std::min(trace.regressionLocations+1,unsigned(trace.largestRegressions.size()));
                break;
            }
        }
    }
    trace.complete=true; result=trace; return true;
}
inline bool makeWaterFrameStageTrace(WaterPrimitiveStage stage,const std::vector<float>& before,
    const std::vector<float>& after,const std::vector<float>& baseline,const std::vector<float>& baselineDepth,
    const std::vector<float>& candidate,const std::vector<float>& candidateDepth,
    std::uint32_t width,std::uint32_t height,float tolerance,bool originalBaselineExact,
    bool retiredControlsAccepted,WaterFrameStageTrace& result) {
    result={};
    if(stage!=WaterPrimitiveStage::PassThrough && stage!=WaterPrimitiveStage::ViewportGate) return false;
    return makeWaterFramePairTrace(stage==WaterPrimitiveStage::PassThrough,before,after,baseline,baselineDepth,
        candidate,candidateDepth,width,height,tolerance,originalBaselineExact,retiredControlsAccepted,result);
}
} // namespace firedodo_native
