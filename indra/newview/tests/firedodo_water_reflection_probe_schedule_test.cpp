// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_water_reflection_probe_schedule.h"
#include <iostream>
#include <stdexcept>
int main() {
    using namespace firedodo_native;
    try {
        unsigned checks=0;
        const auto need=[&](bool ok) { if(!ok) throw std::runtime_error("reflection fixed schedule"); ++checks; };
        need(waterReflectionProbeSlot(-1)==0);
        need(waterReflectionProbeSlot(-2)==1);
        for(int region=0;region<16;++region) need(waterReflectionProbeSlot(region)==-1);
        need(waterReflectionProbeSlot(-3)==-1);
        WaterReflectionProbeSchedule s;
        need(s.begin(-1,5,7)); // failed observation still consumes this slot
        need(!s.begin(-1,6,8));
        need(!s.begin(0,6,8));
        need(s.begin(-2,1473,878));
        need(!s.begin(-2,1474,879));
        need(s.attempts()==2);
        WaterReflectionProbeSchedule missingWorst;
        need(missingWorst.begin(-2,1,2));
        need(!missingWorst.begin(3,5,7));
        need(missingWorst.attempts()==1); // no unmeasured worst agreement
        WaterReflectionProbeSchedule duplicate;
        need(duplicate.begin(-1,1,2));
        need(!duplicate.begin(-2,1,2));
        need(!duplicate.begin(-2,3,4)); // no alternate after duplicate rejection
        need(duplicate.attempts()==1);
        need(WaterReflectionProbeSchedule::pointBound==2 && WaterReflectionProbeSchedule::passesPerPoint==3);
        std::cout<<"[PASS] Reflection fixed worst/residual schedule: "<<checks
                 <<" controls; failed/duplicate slots not replaced; bound2 x3 passes; no live parity claim\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
