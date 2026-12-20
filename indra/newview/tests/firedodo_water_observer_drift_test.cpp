// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_water_observer_drift.h"
#include <cstdlib>
#include <iostream>
#include <limits>
static void require(bool value,const char* message) {
    if(!value){std::cerr<<message<<'\n';std::exit(1);}
}
int main() {
    using namespace firedodo_native;
    std::vector<float> original(48,0),observer(48,0),before(48,0),after(48,0);
    for(unsigned p=0;p<12;++p) {
        original[p*4+3]=observer[p*4+3]=1;
        observer[p*4]=float(p+1)*.01f;if(!(p%2))after[p*4]=1;
    }
    observer[47]=.5f;WaterObserverDrift drift;
    require(measureWaterObserverDrift(original,observer,before,after,4,3,.02,drift) && drift.complete &&
        drift.pixels==12 && drift.rgbBitChanged==12 && drift.alphaBitChanged==1 && drift.rgbaBitChanged==12 &&
        drift.maskChanged==6 && drift.outsideMaskChanged==6 && drift.aboveThreshold==10 &&
        drift.maximumRGB==double(observer[44]) && drift.maximumAlpha==.5 && drift.count==8,
        "full image counts/maxima, fixed mask, unchanged threshold, bounded top eight");
    require(drift.largest[0].x==3 && drift.largest[0].y==2 && drift.largest[0].alphaDelta==.5 &&
        drift.largest[1].x==2 && drift.largest[1].y==2 && drift.largest[7].x==0 && drift.largest[7].y==1,
        "descending max RGBA ranking in bottom-row-first coordinates");
    require(measureWaterObserverDrift(original,original,before,after,4,3,.002,drift) &&
        drift.complete && !drift.count && !drift.rgbaBitChanged && drift.maximumRGB==0 && drift.maximumAlpha==0,
        "exact anchor cannot be reported as drift");
    std::vector<float> zero(12,0),signedZero=zero;
    signedZero[0]=-.0f;signedZero[7]=-.0f;signedZero[8]=1;
    require(measureWaterObserverDrift(zero,signedZero,zero,zero,3,1,.002,drift) && drift.rgbBitChanged==2 &&
        drift.alphaBitChanged==1 && drift.rgbaBitChanged==3 && drift.aboveThreshold==1 && drift.outsideMaskChanged==3 &&
        drift.largest[0].x==2 && drift.largest[1].x==0 && drift.largest[2].x==1 && drift.largest[1].rgbDelta==0,
        "signed-zero bit drift remains rejected despite zero numeric delta; stable ties");
    auto huge=zero,opposite=zero;huge[0]=std::numeric_limits<float>::max();opposite[0]=-huge[0];
    require(measureWaterObserverDrift(huge,opposite,zero,zero,3,1,.002,drift) && std::isfinite(drift.maximumRGB) &&
        drift.maximumRGB>double(std::numeric_limits<float>::max()),"double deltas do not overflow finite float32 operands");
    for(unsigned mutation=0;mutation<16;++mutation) {
        auto a=original,b=observer,c=before,d=after;unsigned width=4,height=3;double threshold=.002;
        if(mutation==0)width=0;if(mutation==1)width=4097;if(mutation==2)height=0;if(mutation==3)height=4097;
        if(mutation==4){width=4096;height=1025;}if(mutation==5)a.pop_back();if(mutation==6)b.pop_back();
        if(mutation==7)c.pop_back();if(mutation==8)d.pop_back();
        if(mutation==9)a[0]=std::numeric_limits<float>::quiet_NaN();if(mutation==10)b[0]=std::numeric_limits<float>::infinity();
        if(mutation==11)c[0]=std::numeric_limits<float>::quiet_NaN();if(mutation==12)d[0]=std::numeric_limits<float>::infinity();
        if(mutation==13)threshold=0;if(mutation==14)threshold=std::numeric_limits<double>::quiet_NaN();
        if(mutation==15)threshold=std::numeric_limits<double>::infinity();
        require(!measureWaterObserverDrift(a,b,c,d,width,height,threshold,drift) && !drift.complete && !drift.count,
            "invalid bounds/sizes/nonfinite/threshold fail closed, no partial data");
    }
    require(!waterObserverDriftPoint(original,observer,before,after,0,0).valid &&
        !waterObserverDriftPoint(original,observer,before,after,4,12).valid,"invalid point never dereferenced");
    std::cout<<"PASS observerDriftCpu=1 fullImageCounts=1 maxDelta=1 alphaSeparate=1 topEight=1 signedZero=1 negativeControls=18 admissionUnchanged=1\n";
}
