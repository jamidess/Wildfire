// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_water_observer_normal_drift.h"
#include <cstdlib>
#include <iostream>
#include <limits>
static void require(bool value,const char* message) {
    if(!value){std::cerr<<"FAIL "<<message<<'\n';std::exit(1);}
}
int main() {
    using namespace firedodo_native;
    std::vector<float> original(48,0),observer,before(48,0),after=before;
    for(unsigned p=0;p<12;++p) { original[p*4]=original[p*4+1]=.5f;original[p*4+3]=.34f; }
    observer=original;
    for(unsigned p=0;p<12;++p)observer[p*4]=std::nextafter(.5f,1.f);
    observer[2]=-0.f;observer[47]=-.34f;after[8]=1;
    WaterObserverNormalDrift drift;
    require(measureWaterObserverNormalDrift(original,observer,before,after,4,3,drift) && drift.image.complete &&
        drift.image.pixels==12 && drift.image.rgbaBitChanged==12 && drift.image.rgbBitChanged==12 && drift.image.alphaBitChanged==1 &&
        drift.image.maskChanged==1 && drift.image.outsideMaskChanged==11 && drift.image.count==8 &&
        drift.changedComponents==std::array<std::uint64_t,4>{{12,0,1,1}} &&
        drift.maximumComponents[0]==double(observer[0])-.5 && drift.maximumComponents[1]==0 && drift.maximumComponents[2]==0 &&
        drift.maximumComponents[3]==2*double(.34f),"whole RT2 counts/components/magnitude; color mask not normal mask");
    require(drift.image.largest[0].x==3 && drift.image.largest[0].y==2 && drift.image.largest[1].x==0 &&
        drift.image.largest[1].y==0 && drift.image.largest[7].x==2 && drift.image.largest[7].y==1,"bounded ranking and stable ties");
    const auto a=waterObserverNormalBits(drift.image.largest[1].original),b=waterObserverNormalBits(drift.image.largest[1].observer);
    require(a[0]==0x3f000000u && b[0]==0x3f000001u && (a[0]^b[0])==1 && a[2]==0 && b[2]==0x80000000u,
        "decoded float32 bit identity/XOR, signed zero not numerical agreement");
    require(measureWaterObserverNormalDrift(original,original,before,after,4,3,drift) && drift.image.complete &&
        !drift.image.rgbaBitChanged && !drift.image.count && drift.changedComponents==std::array<std::uint64_t,4>{} &&
        drift.maximumComponents==std::array<double,4>{},"exact whole normal image");
    std::vector<float> zero(12,0),signedZero=zero;signedZero[0]=-0.f;signedZero[7]=-0.f;
    require(measureWaterObserverNormalDrift(zero,signedZero,zero,zero,3,1,drift) && drift.image.rgbaBitChanged==2 &&
        drift.image.count==2 && drift.image.largest[0].x==0 && drift.image.largest[1].x==1 &&
        drift.maximumComponents==std::array<double,4>{},"bit-only changes visible with zero numeric magnitude");
    auto huge=zero,opposite=zero;huge[0]=std::numeric_limits<float>::max();opposite[0]=-huge[0];
    require(measureWaterObserverNormalDrift(huge,opposite,zero,zero,3,1,drift) &&
        std::isfinite(drift.maximumComponents[0]) && drift.maximumComponents[0]>double(huge[0]),"finite double deltas");
    unsigned negatives=0;
    for(unsigned mutation=0;mutation<13;++mutation) {
        auto p=original,q=observer,c=before,d=after;unsigned width=4,height=3;
        if(mutation==0)width=0;if(mutation==1)width=4097;if(mutation==2)height=0;if(mutation==3)height=4097;
        if(mutation==4){width=4096;height=1025;}if(mutation==5)p.pop_back();if(mutation==6)q.pop_back();
        if(mutation==7)c.pop_back();if(mutation==8)d.pop_back();
        if(mutation==9)p[0]=std::numeric_limits<float>::quiet_NaN();if(mutation==10)q[0]=std::numeric_limits<float>::infinity();
        if(mutation==11)c[0]=std::numeric_limits<float>::quiet_NaN();if(mutation==12)d[0]=std::numeric_limits<float>::infinity();
        require(!measureWaterObserverNormalDrift(p,q,c,d,width,height,drift) && !drift.image.complete &&
            !drift.image.count && drift.changedComponents==std::array<std::uint64_t,4>{} &&
            drift.maximumComponents==std::array<double,4>{},"invalid/unavailable normal read clears all output");++negatives;
    }
    std::cout<<"PASS observerNormalDriftCpu=1 fullImage=1 componentCounts=1 decodedBits=1 signedZero=1 topEight=1 negativeControls="
        <<negatives<<" additionalGpuPasses=0 admissionTolerance=0 productionAccepted=0\n";
}
