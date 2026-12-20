// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_uv_folded_frame.h"

static void runUvFoldedFrameAdmission() {
    using namespace firedodo_native;
    constexpr unsigned w=3,h=2;
    std::array<std::vector<float>,5> prior,terms;
    std::array<std::vector<float>,3> baseline,main;
    for(auto& plane:prior) plane.resize(w*h*4);
    for(auto& plane:baseline) plane.resize(w*h*4);
    std::vector<float> owners(w*h*4),depth(w*h,1);
    std::vector<float> calculated(w*h); calculated[0]=-1; calculated[1]=-2;
    for(unsigned p=0;p<2;++p) {
        const auto at=p*4; owners[at+2]=float(p+1); owners[at+3]=1; depth[p]=.4f;
        prior[0][at]=.1f; prior[0][at+1]=.2f;
        prior[1][at]=.3f; prior[1][at+1]=.4f;
        prior[2][at]=prior[2][at+2]=.5f;
        prior[2][at+1]=-2; prior[2][at+3]=p?-1.f:-2.f;
        prior[3][at]=-1.5f; prior[3][at+1]=prior[3][at+2]=1; prior[3][at+3]=p?2.f:1.f;
        prior[4][at]=float(p+1); prior[4][at+1]=1;
        prior[4][at+2]=prior[4][at+3]=prior[2][at+3];
        for(unsigned c=0;c<2;++c) prior[1][at+c+2]=prior[p?0:1][at+c];
        for(unsigned plane=0;plane<3;++plane) for(unsigned c=0;c<4;++c) baseline[plane][at+c]=.5f;
        baseline[0][at+3]=1;
    }
    terms=prior; main=baseline;
    WaterUvFoldedFrameTrace trace;
    const auto check=[&](bool active,bool retired=true) {
        trace.complete=true;
        const bool ok=inspectWaterUvFoldedFrame(w,h,active,terms,prior,owners,depth,depth,main,baseline,calculated,retired,trace);
        require(ok==trace.complete,"folded frame failures clear publication"); return ok;
    };
    require(check(false) && trace.covered==2 && trace.flips==0 && trace.changedWarpZ==0 &&
        trace.changedColor==0 && trace.maxWarpZDelta==0,"inactive full frame and clear pixels unchanged");
    for(unsigned p=0;p<2;++p) {
        const auto at=p*4; terms[3][at+3]=p?1.f:2.f;
        terms[4][at+3]=calculated[p];
        for(unsigned c=0;c<2;++c) terms[1][at+c+2]=terms[p?1:0][at+c];
        main[0][at]+=.1f; main[1][at]+=.2f;
    }
    require(check(true) && trace.flips==2 && trace.changedWarpZ==2 && trace.maxWarpZDelta==1 && trace.changedColor==2 && trace.changedSpecular==2,
        "active both branch directions retain pre-guard inputs, owners, normals, depth and coverage");
    const auto acceptedTerms=terms; const auto acceptedMain=main;
    require(!check(false) && !check(true,false),"active output cannot publish as inactive or unretired");
    terms[0][0]+=.1f; require(!check(true),"reference/clamped warp full-frame exact"); terms=acceptedTerms;
    terms[2][0]+=.1f; require(!check(true),"actual depth and original reconstruction exact"); terms=acceptedTerms;
    terms[4][3]+=1; require(!check(true),"independent calculation output immutable across phases"); terms=acceptedTerms;
    terms[3][3]=1; require(!check(true),"used marker must follow unchanged strict guard"); terms=acceptedTerms;
    terms[1][2]+=.1f; require(!check(true),"final UV must match branch-selected pre-guard coordinate"); terms=acceptedTerms;
    main[0][8]=.1f; require(!check(true),"clear outside-flip color cannot change"); main=acceptedMain;
    main[0][3]=0; require(!check(true),"coverage cannot change"); main=acceptedMain;
    main[2][0]+=.1f; require(!check(true),"whole normals exact"); main=acceptedMain;
    owners[2]=2; require(!check(true),"full ownership anchored to original"); owners[2]=1;
    terms[4][3]=std::numeric_limits<float>::quiet_NaN(); require(!check(true),"nonfinite calculated Z rejected"); terms=acceptedTerms;
    calculated.pop_back(); require(!check(true),"short separate calculation rejects"); calculated.push_back(0);
    calculated[2]=std::numeric_limits<float>::quiet_NaN(); require(!check(true),"separate clear-pixel calculation must also be finite"); calculated[2]=0;
    terms[1].pop_back(); require(!check(true),"short full export rejected");
    std::cout<<"[PASS] UV folded frame admission: inactive parity, both branch directions, full pre-guard/owner/normal/depth/coverage/outside controls and unpublished negatives"<<std::endl;
}
