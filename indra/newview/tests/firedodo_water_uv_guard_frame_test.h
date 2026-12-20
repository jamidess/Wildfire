// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_uv_guard_frame.h"
inline void runWaterUvGuardFrameAdmission() {
    using namespace firedodo_native;
    WaterIdentity id{1,2,3,4};
    std::vector<float> original(60),candidate(60),owners(60),baselineOwners(60),depth(15,1);
    std::array<std::vector<float>,3> main,baseline;
    for(auto& p:main) p.resize(60);
    for(unsigned p=0;p<14;++p) {
        original[p*4]=candidate[p*4]=-3; original[p*4+1]=candidate[p*4+1]=.5f;
        original[p*4+2]=candidate[p*4+2]=1;
        const float a=p%2?2.f:1.f,b=p%3?a:3.f-a;
        original[p*4+3]=a; candidate[p*4+3]=b;
        baselineOwners[p*4+2]=owners[p*4]=float(p+1);
        baselineOwners[p*4+3]=owners[p*4+1]=1;
        owners[p*4+2]=a; owners[p*4+3]=b; depth[p]=.6f;
        for(auto& plane:main) plane[p*4+3]=1;
    }
    baseline=main;
    WaterUvGuardFrame frame;
    require(makeWaterUvGuardFrame(id,5,3,original,candidate,true,frame) && frame.valid() && frame.words.size()==2,
        "guard frame packs both directions and padded non-square rows without RGB thresholds");
    WaterUvGuardFrameTrace trace;
    require(inspectWaterUvGuardFrame(frame,candidate,candidate,owners,baselineOwners,depth,depth,main,baseline,true,trace) &&
        trace.covered==14 && trace.flips==5 && !trace.changedColor,"inactive whole frame controls exact");
    frame.active=true;
    for(unsigned p=0;p<14;++p) if(frame.marker(p,false)!=frame.marker(p,true)) main[0][p*4]+=.1f;
    require(inspectWaterUvGuardFrame(frame,original,candidate,owners,baselineOwners,depth,depth,main,baseline,true,trace) &&
        trace.changedColor==5 && trace.flips==5,"active both branches change only mask pixels and preserve owners/input fields/normals/depth");
    const auto reject=[&](const auto& factors,const auto& metadata,const auto& actualDepth,const auto& actualMain,bool retired) {
        require(!inspectWaterUvGuardFrame(frame,factors,candidate,metadata,baselineOwners,actualDepth,depth,actualMain,baseline,retired,trace) &&
            !trace.complete && !trace.flips,"failed frame control clears observations");
    };
    reject(original,owners,depth,main,false);
    auto altered=main; altered[0][4]=.2f; reject(original,owners,depth,altered,true);
    altered=main; altered[2][0]=.2f; reject(original,owners,depth,altered,true);
    altered=main; altered[0][3]=0; reject(original,owners,depth,altered,true);
    auto actualDepth=depth; actualDepth[0]=.7f; reject(original,owners,actualDepth,main,true);
    auto metadata=owners; metadata[0]=2; reject(original,metadata,depth,main,true);
    metadata=owners; metadata[3]=3; reject(original,metadata,depth,main,true);
    auto factors=original; factors[1]=.7f; reject(factors,owners,depth,main,true);
    factors=original; factors[3]=candidate[3]; reject(factors,owners,depth,main,true);
    const auto saved=frame;
    WaterUvGuardFrameLocations locations;
    require(locateWaterUvGuardFrame(frame,true,locations) && locations.complete &&
        locations.total==5 && locations.count==5 && locations.pixels[0]==0 && locations.pixels[4]==12,
        "guard locations enumerate both directions in bottom-row-first order without RGB selection");
    frame.active=false;
    require(locateWaterUvGuardFrame(frame,true,locations) && locations.total==5 && locations.pixels[4]==12,
        "inactive phase enumerates the same independent branch mask");
    auto many=frame; many.width=35; many.height=3; many.words.assign(14,0);
    for(unsigned p=0;p<105;++p) many.words[p/8]|=(p%2?6u:9u)<<((p%8)*4);
    require(locateWaterUvGuardFrame(many,true,locations) && locations.total==105 && locations.count==32 &&
        locations.pixels[31]==31,"bounded guard locations retain exact full total and deterministic truncation");
    require(!locateWaterUvGuardFrame(many,false,locations) && !locations.complete && !locations.count && !locations.total,
        "unretired guard locations clear publication");
    many.words.back()|=1u<<28;
    require(!locateWaterUvGuardFrame(many,true,locations) && !locations.complete && !locations.count,
        "invalid padded guard mask cannot emit locations");
    many=frame; for(auto& word:many.words) word=0;
    require(locateWaterUvGuardFrame(many,true,locations) && locations.complete && !locations.count && !locations.total,
        "valid empty branch mask is distinct from unavailable location evidence");
    frame=saved;
    require(!makeWaterUvGuardFrame(id,5,3,original,candidate,false,frame) && !frame.valid(),"missing retired source clears packed frame");
    factors=original; factors[3]=1.5f;
    require(!makeWaterUvGuardFrame(id,5,3,factors,candidate,true,frame),"fractional branch marker rejected");
    factors=original; factors[3]=0;
    require(!makeWaterUvGuardFrame(id,5,3,factors,candidate,true,frame),"missing guard does not become permission to override");
    factors=original; factors[0]=std::numeric_limits<float>::quiet_NaN();
    require(!makeWaterUvGuardFrame(id,5,3,factors,candidate,true,frame),"nonfinite captured factor rejected");
    frame=saved; frame.words.back()|=1u<<28;
    require(!frame.valid(),"unused packed tail bits rejected");
    frame=saved; auto stale=id; ++stale.frame;
    require(!frame.matches(stale,5,3) && !frame.matches(id,3,5) && frame.matches(id,5,3),"same frame/epoch/resource/revision and exact extent required");
    std::cout<<"[PASS] UV guard frame admission: packed non-square/padded markers, both directions, inactive/active whole-image invariants and stale/unretired/owner/marker/outside/depth/normal negatives"<<std::endl;
}
