// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_frame_stage_probe.h"

namespace firedodo_native {
struct WaterUvFoldedFrameTrace {
    std::uint64_t covered=0,flips=0,changedColor=0,changedSpecular=0,changedWarpZ=0;
    double maxWarpZDelta=0;
    bool complete=false;
};
// terms: reference/clamped UV, pre/final UV, sampled depths/original Z,
// water Z/fade/mask/used marker, actual plus-one owners/original/calculated Z.
// Inactive exports original Z twice. Active must match the separately retired
// full-frame native calculation exactly; only its guard consumes that result.
inline bool inspectWaterUvFoldedFrame(unsigned width,unsigned height,bool active,
    const std::array<std::vector<float>,5>& terms,const std::array<std::vector<float>,5>& baselineTerms,
    const std::vector<float>& originalOwners,const std::vector<float>& depth,const std::vector<float>& baselineDepth,
    const std::array<std::vector<float>,3>& main,const std::array<std::vector<float>,3>& baselineMain,
    const std::vector<float>& calculatedZ,bool retiredControls,WaterUvFoldedFrameTrace& result) {
    result={};
    if(!retiredControls || !width || !height || width>4096 || height>4096) return false;
    const auto pixels=std::size_t(width)*height;
    if(originalOwners.size()!=pixels*4 || depth.size()!=pixels || baselineDepth.size()!=pixels) return false;
    if(active && calculatedZ.size()!=pixels) return false;
    for(unsigned plane=0;plane<5;++plane)
        if(terms[plane].size()!=pixels*4 || baselineTerms[plane].size()!=pixels*4) return false;
    for(unsigned plane=0;plane<3;++plane)
        if(main[plane].size()!=pixels*4 || baselineMain[plane].size()!=pixels*4) return false;
    if(!waterFrameBitsEqual(depth,baselineDepth) || !waterFrameBitsEqual(main[2],baselineMain[2]) ||
        !waterFrameBitsEqual(terms[0],baselineTerms[0])) return false;
    WaterUvFoldedFrameTrace trace;
    for(std::size_t p=0;p<pixels;++p) {
        const auto at=p*4;
        if(!std::isfinite(depth[p]) || depth[p]<0 || depth[p]>1) return false;
        for(unsigned plane=0;plane<5;++plane) for(unsigned c=0;c<4;++c)
            if(!std::isfinite(terms[plane][at+c]) || !std::isfinite(baselineTerms[plane][at+c])) return false;
        for(unsigned c=0;c<4;++c) if(!std::isfinite(originalOwners[at+c])) return false;
        const auto& owner=terms[4];
        if(std::memcmp(&baselineTerms[4][at+2],&baselineTerms[4][at+3],sizeof(float))!=0 ||
            (active && (!std::isfinite(calculatedZ[p]) || std::memcmp(&owner[at+3],&calculatedZ[p],sizeof(float))!=0)) ||
            (!active && std::memcmp(&owner[at+3],&owner[at+2],sizeof(float))!=0)) return false;
        const bool covered=originalOwners[at+2]>0;
        // Pre-guard inputs and actual owners/original Z remain bit-identical;
        // calculated Z separately matches the retired compute vector above.
        for(unsigned plane=1;plane<5;++plane) {
            const unsigned columns=plane==1?2:(plane==3 || plane==4)?3:4;
            if(std::memcmp(&terms[plane][at],&baselineTerms[plane][at],columns*sizeof(float))!=0) return false;
        }
        bool flip=false;
        if(covered) {
            if(originalOwners[at+2]!=std::floor(originalOwners[at+2]) || originalOwners[at+3]<1 ||
                originalOwners[at+3]!=std::floor(originalOwners[at+3]) ||
                owner[at]!=originalOwners[at+2] || owner[at+1]!=originalOwners[at+3] ||
                owner[at+2]!=terms[2][at+3]) return false;
            const float waterZ=terms[3][at];
            const float originalMarker=waterZ<owner[at+2]-.05f?2.f:1.f;
            const float foldedMarker=waterZ<owner[at+3]-.05f?2.f:1.f;
            if(baselineTerms[3][at+3]!=originalMarker || terms[3][at+3]!=(active?foldedMarker:originalMarker)) return false;
            for(unsigned c=0;c<2;++c) {
                const auto& selected=terms[3][at+3]==2?terms[0]:terms[1];
                if(std::memcmp(&terms[1][at+c+2],&selected[at+c],sizeof(float))!=0) return false;
            }
            ++trace.covered; flip=originalMarker!=foldedMarker; trace.flips+=flip;
            trace.changedWarpZ+=owner[at+2]!=owner[at+3];
            trace.maxWarpZDelta=std::max(trace.maxWarpZDelta,std::abs(double(owner[at+3])-owner[at+2]));
        } else {
            if(originalOwners[at+2]!=0 || originalOwners[at+3]!=0 || depth[p]!=1) return false;
            for(unsigned plane=0;plane<5;++plane) for(unsigned c=0;c<4;++c)
                if(terms[plane][at+c]!=0) return false;
        }
        if(std::memcmp(&main[0][at+3],&baselineMain[0][at+3],sizeof(float))!=0) return false;
        for(unsigned plane=0;plane<3;++plane) {
            bool changed=false;
            for(unsigned c=0;c<4;++c) {
                if(!std::isfinite(main[plane][at+c]) || !std::isfinite(baselineMain[plane][at+c])) return false;
                changed=changed || std::memcmp(&main[plane][at+c],&baselineMain[plane][at+c],sizeof(float))!=0;
            }
            if(changed && (!active || !flip || plane==2)) return false;
            if(plane==0) trace.changedColor+=changed;
            if(plane==1) trace.changedSpecular+=changed;
        }
        for(unsigned c=2;c<4;++c) if((!active || !flip) &&
            std::memcmp(&terms[1][at+c],&baselineTerms[1][at+c],sizeof(float))!=0) return false;
    }
    trace.complete=true; result=trace; return true;
}
} // namespace firedodo_native
