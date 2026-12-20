// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
namespace firedodo_native_test {
inline void runWaveRefractionAdmission(){
    using namespace firedodo_native;WaterOriginalWaveRefractionFrame good;
    good.complete=good.pointsComplete=true;good.pointCount=1;
    for(auto& p:good.phases){p.hr=S_OK;p.attempted=p.retired=p.retained=p.readable=true;p.exactPlanes=511;}
    require(good.interpretable(),"refraction policy positive");unsigned rejected=0;
    const auto reject=[&](const WaterOriginalWaveRefractionFrame& bad){require(!bad.interpretable(),"refraction interpretation gate");++rejected;};
    for(unsigned phase=0;phase<7;++phase){auto bad=good;bad.phases[phase].attempted=false;reject(bad);
        bad=good;bad.phases[phase].hr=E_FAIL;reject(bad);bad=good;bad.phases[phase].retired=false;reject(bad);
        bad=good;bad.phases[phase].retained=false;reject(bad);bad=good;bad.phases[phase].readable=false;reject(bad);
        for(unsigned plane=0;plane<(phase==3 || phase==4?4u:9u);++plane){bad=good;
            bad.phases[phase].exactPlanes&=~(1u<<plane);reject(bad);}
    }
    auto bad=good;bad.complete=false;reject(bad);bad=good;bad.pointsComplete=false;reject(bad);
    bad=good;bad.pointCount=0;reject(bad);bad=good;bad.pointCount=13;reject(bad);
    std::cout<<"[PASS] OriginalWaveRefractionAdmission rejected="<<rejected
        <<" ninePlaneNegative=1 threeMRTAndD32=1 bothRestores=1 productionAccepted=0\n";
}
}
