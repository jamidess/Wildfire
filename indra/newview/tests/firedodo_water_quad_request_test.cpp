// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_water_quad_request.h"
#include <cstdlib>
#include <iostream>
#include <limits>
static void require(bool value,const char* message) {
    if(!value) { std::cerr<<"FAIL: "<<message<<'\n'; std::exit(1); }
}
int main() {
    using firedodo_native::WaterQuadRequestGate;
    WaterQuadRequestGate gate;
    require(!gate.poll(false,true,2037,1699,0).ready,"disarmed cannot capture");
    require(gate.poll(true,true,2037,1698,0).newlyArmed,"initial arm announced once");
    require(!gate.poll(true,true,2037,1698,30).ready,"stable even viewport never consumes");
    require(!gate.poll(true,true,2037,1699,30).ready,"odd resize starts stability interval");
    require(!gate.poll(true,true,2037,1699,30.999).ready,"one-second stability required");
    require(gate.poll(true,true,2037,1699,31).ready,"actual odd viewport consumed once");
    require(!gate.poll(true,true,2037,1701,35).ready,"armed request cannot capture twice");
    gate.poll(false,true,2037,1701,35);
    require(gate.poll(true,true,2037,1701,36).newlyArmed,"explicit rearm announced");
    require(!gate.poll(true,true,2038,1701,36.5).ready,"width changes also restart stability");
    require(!gate.poll(true,true,2038,1701,37).ready,"new width has not settled");
    require(gate.poll(true,true,2038,1701,37.5).ready,"stable odd viewport after width resize");
    for(const unsigned bad:{0u,4097u,16385u}) {
        gate={}; gate.poll(true,true,100,bad,0);
        require(!gate.poll(true,true,100,bad,60).ready,"invalid/out-of-bound height never consumes");
        gate={}; gate.poll(true,true,bad,101,0);
        require(!gate.poll(true,true,bad,101,60).ready,"invalid/out-of-bound width never consumes");
    }
    gate={}; gate.poll(true,true,100,101,4);
    require(!gate.poll(true,false,100,101,6).ready,"underwater/non-main/DLSS/opaque ineligible");
    require(!gate.poll(true,true,100,101,6).ready,"eligibility loss restarts stability");
    require(gate.poll(true,true,100,101,7).ready,"eligible stable re-entry");
    gate={}; gate.poll(true,true,100,101,10);
    require(!gate.poll(true,true,100,101,9).ready,"clock reversal restarts stability");
    require(!gate.poll(true,true,100,101,std::numeric_limits<double>::quiet_NaN()).ready,"NaN never consumes");
    require(!gate.poll(true,true,100,101,std::numeric_limits<double>::infinity()).ready,"infinity never consumes");
    require(!gate.poll(true,true,100,101,-1).ready,"negative clock never consumes");
    require(!gate.poll(true,true,100,101,11).ready && gate.poll(true,true,100,101,12).ready,
        "invalid clock recovery waits full stability interval");
    gate={}; gate.poll(true,true,100,101,0,false);
    require(!gate.poll(true,true,100,101,2,false).ready,"even survey target does not consume odd extent");
    require(!gate.poll(true,true,100,102,2,false).ready && gate.poll(true,true,100,102,3,false).ready,
        "stable actual even survey extent consumes once");
    require(!gate.poll(true,true,100,102,4,false).ready,"even request cannot consume twice");
    gate={}; gate.poll(true,true,100,102,0,false);
    require(!gate.poll(true,true,100,102,2,true).ready,"parity target change restarts stability and rejects even");
    require(!gate.poll(true,true,100,103,2,true).ready && gate.poll(true,true,100,103,3,true).ready,
        "new odd target after reconfiguration");
    std::cout<<"[PASS] Production viewport request: legacy odd and explicit even, stability/rearm/eligibility/time/bounds, single consumption; no renderer acceptance\n";
}
