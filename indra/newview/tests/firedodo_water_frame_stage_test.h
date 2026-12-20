// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_frame_stage_probe.h"
#include "../firedodo_water_uv_optics_probe.h"

static void runFrameStageAdmission() {
    using namespace firedodo_native;
    constexpr unsigned w=5,h=3;
    std::vector<float> before(w*h*4,0),after(w*h*4,0),baseline(w*h*4,0),depth(w*h,1);
    for(unsigned p=0;p<14;++p) {
        for(unsigned c=0;c<3;++c) after[p*4+c]=baseline[p*4+c]=.5f;
        baseline[p*4+3]=1; depth[p]=.4f;
    }
    baseline[0]=.6f;
    WaterFrameStageTrace result;
    const auto check=[&](WaterPrimitiveStage stage,const std::vector<float>& color,const std::vector<float>& d,
        bool exact=true,bool controls=true) {
        result.complete=true;
        const bool ok=makeWaterFrameStageTrace(stage,before,after,baseline,depth,color,d,w,h,.002f,exact,controls,result);
        require(ok==result.complete,"full-frame failure clears publication"); return ok;
    };
    require(check(WaterPrimitiveStage::PassThrough,baseline,depth) && result.exactRGBA && result.exactDepth &&
        result.baseline.changedPixels==14 && result.baseline.interiorPixels==2 && result.comparablePixels==14 &&
        result.equalPixels==14,"fixed non-square mask, eroded interior, legal clear depth and exact pass-through");
    auto color=baseline; auto d=depth;
    color[0]=.5f; color[4]=.7f; color[8+3]=0; color[14*4]=.3f; color[14*4+3]=1;
    d[4]=.46f;
    require(check(WaterPrimitiveStage::ViewportGate,color,d) && result.improvedPixels==1 && result.worsePixels==1 &&
        result.equalPixels==11 && result.unavailablePixels==1 && result.comparablePixels==13 &&
        result.newMismatches==2 && result.recoveredMismatches==1 && result.maskCoverageLost==1 &&
        result.coverageLost==1 && result.coverageAdded==1 && result.maskCoverageAdded==0 &&
        result.changedRGBPixels==3 && result.outsideMaskChangedRGB==1 &&
        result.candidate.changedPixels==14 && result.candidate.raw.samples==14 && result.candidate.nativeMissingPixels==1 &&
        result.changedDepthPixels==1 && result.depthBoundViolations==1 && result.maximumNativeDepthDelta>.05,
        "mixed improvement/regression, missing coverage stays mismatch, outside-mask change and depth regression are measured");
    require(result.candidate.worst.x==1 && result.candidate.worst.y==0 &&
        result.candidate.histogram[4]==1 && result.candidate.regions[0].raw.mismatchedPixels==1,
        "bottom-row-first worst location, regional and histogram evidence preserved");
    require(result.regressionLocations==1 && result.largestRegressions[0].valid &&
        result.largestRegressions[0].x==1 && result.largestRegressions[0].y==0 && !result.largestRegressions[0].interior &&
        result.largestRegressions[0].baseline[0]==.5f && result.largestRegressions[0].candidate[0]==.7f &&
        result.largestRegressions[0].production[0]==.5f && result.largestRegressions[0].before[0]==0 &&
        result.largestRegressions[0].baselineDepth==depth[1] && result.largestRegressions[0].candidateDepth==d[1] &&
        result.baselineWorst.x==0 && result.baselineWorst.candidateError==0 && result.candidateWorst.x==1 &&
        result.pairedRegions[0].worstRegression.valid && result.pairedRegions[0].improved==1 &&
        result.pairedRegions[0].worse==1,"paired extrema/regression retain literal colors, depths and regional attribution");
    require(result.outsideMaskWorst.valid && result.outsideMaskWorst.x==4 && result.outsideMaskWorst.y==2 &&
        result.outsideMaskWorst.before[0]==result.outsideMaskWorst.production[0] && result.outsideMaskMaximumRGBDelta==.3f,
        "outside-mask maximum localized without treating unchanged GL RGB as a coverage oracle");
    require(!check(WaterPrimitiveStage::PassThrough,color,depth) && !check(WaterPrimitiveStage::PassThrough,baseline,d),
        "full pass-through must preserve every RGBA and depth bit");
    color=baseline; color[14*4+3]=-0.f;
    require(!check(WaterPrimitiveStage::PassThrough,color,depth),"signed-zero difference is not bit-exact control");
    color=baseline; color[14*4]=std::numeric_limits<float>::quiet_NaN();
    require(!check(WaterPrimitiveStage::ViewportGate,color,depth),"nonfinite outside-mask color cannot disappear from measurement");
    for(float bad:{-1.f,1.01f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        d=depth; d[14]=bad;
        require(!check(WaterPrimitiveStage::ViewportGate,baseline,d),"global depth bounds and finite values include clear pixels");
    }
    d=depth; d.pop_back(); color=baseline; color.pop_back();
    require(!check(WaterPrimitiveStage::ViewportGate,baseline,d) && !check(WaterPrimitiveStage::ViewportGate,color,depth) &&
        !check(WaterPrimitiveStage::None,baseline,depth) && !check(static_cast<WaterPrimitiveStage>(99),baseline,depth) &&
        !check(WaterPrimitiveStage::ViewportGate,baseline,depth,false) &&
        !check(WaterPrimitiveStage::ViewportGate,baseline,depth,true,false),"size, selector and prior control negatives");
    color=baseline; color[8+3]=0; color[8]=.5f;
    require(check(WaterPrimitiveStage::ViewportGate,color,depth) && result.improvedPixels==0 &&
        result.unavailablePixels==1 && result.newMismatches==1,"perfect RGB without coverage is not improved/agreed");
    color=baseline; color[8+3]=0;
    baseline[8+3]=0; color[8+3]=1;
    require(check(WaterPrimitiveStage::ViewportGate,color,depth) && result.maskCoverageAdded==1 &&
        result.recoveredMismatches==1 && result.unavailablePixels==1,"recovered coverage retained separately from comparable RGB");
    after=before;
    require(!check(WaterPrimitiveStage::ViewportGate,color,depth),"empty production mask is unavailable not agreement");
    require(!result.baselineWorst.valid && !result.candidateWorst.valid && !result.worstLostCoverage.valid && result.regressionLocations==0 &&
        !result.largestRegressions[0].valid && !result.pairedRegions[0].worstRegression.valid,
        "failed measurement clears all newly localized evidence");
    std::cout<<"[PASS] Full-frame fixed-mask admission: mixed improvements/regressions, coverage loss/recovery, exact controls, regions, clear depth and unpublished negatives"<<std::endl;
}

static void runFrameStageLocalization() {
    using namespace firedodo_native;
    constexpr unsigned w=20,h=3;
    std::vector<float> before(w*h*4,0),after(w*h*4,.5f),baseline=after,candidate=after,depth(w*h,.4f);
    for(unsigned p=0;p<w*h;++p) baseline[p*4+3]=candidate[p*4+3]=1;
    for(unsigned p=0;p<12;++p) candidate[p*4]+=.01f*float(p+1);
    candidate[10*4]=candidate[11*4]; // equal largest increase: stable scan-order tie
    WaterFrameStageTrace result;
    require(makeWaterFrameStageTrace(WaterPrimitiveStage::ViewportGate,before,after,baseline,depth,candidate,depth,
        w,h,.002f,true,true,result) && result.worsePixels==12 && result.regressionLocations==8 &&
        result.largestRegressions[0].x==10 && result.largestRegressions[1].x==11 &&
        result.largestRegressions[7].x==4 && result.candidateWorst.x==10,
        "bounded top-eight regression ranking and deterministic bottom-row-first ties");
    std::uint64_t regionalWorse=0,regionalEqual=0,regionalNew=0;
    for(const auto& region:result.pairedRegions) {
        regionalWorse+=region.worse; regionalEqual+=region.equal; regionalNew+=region.newMismatches;
    }
    require(regionalWorse==result.worsePixels && regionalEqual==result.equalPixels && regionalNew==result.newMismatches &&
        result.pairedRegions[0].worstRegression.x==4 && result.pairedRegions[1].worstRegression.x==9 &&
        result.pairedRegions[2].worstRegression.x==10,"all localized region counts sum to fixed-mask full-frame totals");
    WaterUvOpticsLocations optics;
    require(makeWaterUvOpticsLocations(result,w,h,true,optics) && optics.count==8 &&
        optics.regressions==8 && optics.residualIndex==0 && optics.points[7].x==4,
        "residual maximum already ranked: deduplicated without changing top-eight indices");
    // A large unchanged residual is not a regression and must not be omitted.
    baseline[(w*h-1)*4]=candidate[(w*h-1)*4]=.75f;
    WaterFrameStageTrace distinct;
    require(makeWaterFrameStageTrace(WaterPrimitiveStage::ViewportGate,before,after,baseline,depth,candidate,depth,
        w,h,.002f,true,true,distinct) && distinct.candidateWorst.x==w-1 && distinct.candidateWorst.y==h-1 &&
        makeWaterUvOpticsLocations(distinct,w,h,true,optics) && optics.count==9 && optics.regressions==8 &&
        optics.residualIndex==8 && optics.points[8].baselineError==optics.points[8].candidateError &&
        optics.points[0].x==10 && optics.points[7].x==4,
        "unchanged residual maximum appended with literal paired evidence and stable prior ranks");
    auto maximumOnly=distinct; maximumOnly.regressionLocations=0;
    require(makeWaterUvOpticsLocations(maximumOnly,w,h,true,optics) && optics.count==1 &&
        optics.regressions==0 && optics.residualIndex==0,"residual-only bounded selection");
    const auto reject=[&](const WaterFrameStageTrace& trace,bool retired=true) {
        optics.complete=true; optics.count=9;
        require(!makeWaterUvOpticsLocations(trace,w,h,retired,optics) && !optics.complete && optics.count==0,
            "invalid optics location input clears publication");
    };
    reject(distinct,false);
    auto invalid=distinct; invalid.complete=false; reject(invalid);
    invalid=distinct; invalid.candidateWorst.valid=false; reject(invalid);
    invalid=distinct; invalid.candidateWorst.x=w; reject(invalid);
    invalid=distinct; invalid.regressionLocations=9; reject(invalid);
    invalid=distinct; invalid.candidateWorst.production[0]=std::numeric_limits<float>::quiet_NaN(); reject(invalid);
    invalid=distinct; invalid.candidateWorst.candidateError=-1; reject(invalid);
    invalid=distinct; invalid.largestRegressions[1]=invalid.largestRegressions[0]; reject(invalid);
    std::cout<<"[PASS] UV optics locations: stable top-eight, deduplicated/appended residual maximum, residual-only and unpublished negatives"<<std::endl;
    baseline[(w*h-1)*4]=.5f;
    candidate=baseline; candidate[(w+8)*4]+=.1f;
    require(makeWaterFrameStageTrace(WaterPrimitiveStage::ViewportGate,before,after,baseline,depth,candidate,depth,
        w,h,.002f,true,true,result) && result.largestRegressions[0].x==8 && result.largestRegressions[0].y==1 &&
        result.largestRegressions[0].interior,"non-square bottom-row location and unchanged production-mask erosion");
    before[(w+7)*4]=after[(w+7)*4]; before[(w+7)*4+1]=after[(w+7)*4+1]; before[(w+7)*4+2]=after[(w+7)*4+2];
    require(makeWaterFrameStageTrace(WaterPrimitiveStage::ViewportGate,before,after,baseline,depth,candidate,depth,
        w,h,.002f,true,true,result) && !result.largestRegressions[0].interior,
        "production-mask hole, not candidate coverage, determines localized boundary");
    baseline[(w+8)*4+3]=0;
    require(makeWaterFrameStageTrace(WaterPrimitiveStage::ViewportGate,before,after,baseline,depth,candidate,depth,
        w,h,.002f,true,true,result) && result.unavailablePixels==1 && result.worsePixels==0 &&
        result.regressionLocations==0 && !result.largestRegressions[0].valid && result.candidateWorst.valid &&
        !result.candidateWorst.baselineCovered,"unavailable coverage remains explicit at residual maximum, never ranked regression");
    baseline=after; candidate=after;
    for(unsigned p=0;p<w*h;++p) baseline[p*4+3]=candidate[p*4+3]=1;
    const unsigned lost=w*h-1;
    for(unsigned c=0;c<3;++c) before[lost*4+c]=after[lost*4+c];
    for(unsigned c=0;c<4;++c) candidate[lost*4+c]=0;
    candidate[0]=2;
    auto candidateDepth=depth; candidateDepth[lost]=1;
    require(makeWaterFrameStageTrace(WaterPrimitiveStage::ViewportGate,before,after,baseline,depth,candidate,candidateDepth,
        w,h,.002f,true,true,result) && result.coverageLost==1 && result.maskCoverageLost==0 &&
        result.worstLostCoverage.valid && result.worstLostCoverage.x==w-1 && result.worstLostCoverage.y==h-1 &&
        !result.worstLostCoverage.candidateCovered && result.worstLostCoverage.candidateDepth==1 &&
        result.candidateWorst.x==0,"missing outside fixed production mask remains selectable even when RGB maximum is elsewhere");
    std::cout<<"[PASS] Full-frame localization: bounded top-eight/stable ties, paired original/candidate maxima, literal RGBA/depth, regional sums, mask-hole interior and unavailable coverage"<<std::endl;
}
