// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_water_guard_residual_probe.h"
#include <iostream>
#include <cstdlib>
#include <limits>
static void require(bool ok,const char* message) {
    if(!ok){std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1);}
}
#include "firedodo_water_frame_stage_test.h"
int main() {
    using namespace firedodo_native;
    std::vector<float> original(3*2*4,0); const std::size_t at=(1*3+2)*4;
    original[at]=.25f; original[at+1]=.5f; original[at+2]=.75f; original[at+3]=1;
    WaterFrameStageTrace trace; trace.complete=true; trace.exactDepth=true;
    auto& p=trace.candidateWorst; p.valid=true; p.x=2; p.y=1;
    p.baselineCovered=p.candidateCovered=true; p.interior=true;
    p.baseline={.25f,.5f,.75f,1}; p.before={0,0,0,1}; p.production={.125f,.5f,.75f,1};
    p.candidate={.15625f,.5f,.75f,1}; p.baselineError=.125f; p.candidateError=.03125f;
    WaterColorErrorPixel result;
    require(waterGuardResidualProbe(trace,true,original,3,2,.002f,result),"accepted remaining maximum selected");
    require(result.x==2 && result.y==1 && result.interior && !result.nativeMissing &&
        result.native[0]==.25f && result.maximumError==.125f,"original RGB and error, never candidate RGB");
    unsigned negatives=0;
    const auto reject=[&](const WaterFrameStageTrace& t,const std::vector<float>& color,
        unsigned w=3,unsigned h=2,float tolerance=.002f,bool accepted=true) {
        result.valid=true;
        require(!waterGuardResidualProbe(t,accepted,color,w,h,tolerance,result) && !result.valid,
            "invalid residual selection fails closed and clears result"); ++negatives;
    };
    reject(trace,original,3,2,.002f,false);
    for(unsigned gate=0;gate<8;++gate){
        auto bad=trace;
        switch(gate){
        case 0:bad.complete=false;break; case 1:bad.exactDepth=false;break;
        case 2:bad.coverageAdded=1;break; case 3:bad.coverageLost=1;break;
        case 4:bad.candidateWorst.valid=false;break; case 5:bad.candidateWorst.baselineCovered=false;break;
        case 6:bad.candidateWorst.candidateCovered=false;break; case 7:bad.candidateWorst.x=3;break;
        }
        reject(bad,original);
    }
    reject(trace,original,0); reject(trace,original,4097); reject(trace,original,3,0);
    reject(trace,original,3,2,-1); reject(trace,original,3,2,std::numeric_limits<float>::quiet_NaN());
    reject(trace,original,3,2,p.candidateError);
    auto truncated=original; truncated.pop_back(); reject(trace,truncated);
    for(unsigned c=0;c<4;++c){auto changed=original; changed[at+c]=std::nextafter(changed[at+c],2.f);reject(trace,changed);}
    for(unsigned kind=0;kind<5;++kind){auto bad=trace;
        if(kind==0)bad.candidateWorst.candidateError=std::numeric_limits<float>::infinity();
        if(kind==1)bad.candidateWorst.baselineError=std::numeric_limits<float>::quiet_NaN();
        if(kind==2)bad.candidateWorst.production[0]=std::numeric_limits<float>::quiet_NaN();
        if(kind==3)bad.candidateWorst.before[0]=std::numeric_limits<float>::infinity();
        if(kind==4)bad.candidateWorst.baselineError=0;
        reject(bad,original);
    }
    // Candidate colors can identify a location but are never rebound as original.
    auto distinct=trace; distinct.candidateWorst.candidate[0]=.99f;
    require(waterGuardResidualProbe(distinct,true,original,3,2,.002f,result) && result.native[0]==.25f,
        "candidate colors do not enter original-term admission");
    std::vector<float> before(original.size(),0),after(before),candidate(original),depth(6,1);
    for(unsigned c=0;c<4;++c) after[at+c]=p.production[c];
    candidate[at]=.15625f;
    WaterFrameStageTrace measured;
    require(makeWaterFramePairTrace(false,before,after,original,depth,candidate,depth,3,2,.002f,true,true,measured) &&
        waterGuardResidualProbe(measured,true,original,3,2,.002f,result) && result.native[0]==.25f &&
        result.maximumError==.125f,"actual full-frame trace selects residual but retains original baseline");
    runFrameStageAdmission();
    runFrameStageLocalization();
    std::cout<<"PASS guardResidualSelection=1 originalRGBARebound=1 candidateColorNotAdmission=1 negativeControls="
        <<negatives<<" pointBoundUnchanged=17 productionAccepted=0\n";
}
