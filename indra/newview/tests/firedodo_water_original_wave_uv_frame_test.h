// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
namespace firedodo_native_test {
inline void runWaveUvFrameAdmission(){
    using namespace firedodo_native;WaterOriginalWaveUvFrame good;
    good.complete=good.candidateMeasured=true;good.trace.complete=good.trace.exactDepth=true;
    for(auto& p:good.phases){p.hr=S_OK;p.attempted=p.retired=p.retained=p.readable=true;p.exactPlanes=511;}
    good.trace.baseline.raw.mismatchedPixels=2;good.trace.candidate.raw.mismatchedPixels=1;
    good.trace.baseline.raw.maximumError=.01f;good.trace.candidate.raw.maximumError=.005f;good.trace.recoveredMismatches=1;
    require(good.negativesAccepted() && good.invariantsAccepted() && good.rgbImprovementAccepted(),"synthetic live-frame admission positive");
    unsigned rejected=0;
    const auto reject=[&](const WaterOriginalWaveUvFrame& bad){require(!bad.rgbImprovementAccepted(),"fail-closed private RGB improvement gate");++rejected;};
    for(unsigned phase=0;phase<5;++phase){
        auto bad=good;bad.phases[phase].attempted=false;reject(bad);
        bad=good;bad.phases[phase].retired=false;reject(bad);
        bad=good;bad.phases[phase].retained=false;reject(bad);
        bad=good;bad.phases[phase].readable=false;reject(bad);
        // Active HRESULT must also remain successful, not merely readable.
        bad=good;bad.phases[phase].hr=E_FAIL;reject(bad);
        if(phase==3){bad=good;bad.phases[phase].exactPlanes&=~8u;reject(bad);}
        else for(unsigned plane=0;plane<9;++plane){bad=good;bad.phases[phase].exactPlanes&=~(1u<<plane);reject(bad);}
    }
    auto bad=good;bad.complete=false;reject(bad);bad=good;bad.candidateMeasured=false;reject(bad);
    bad=good;bad.trace.complete=false;reject(bad);bad=good;bad.trace.exactDepth=false;reject(bad);
    bad=good;bad.alphaChanges=1;reject(bad);bad=good;bad.fadeChanges=1;reject(bad);
    bad=good;bad.trace.coverageAdded=1;reject(bad);bad=good;bad.trace.coverageLost=1;reject(bad);
    bad=good;bad.trace.outsideMaskChangedRGB=1;reject(bad);bad=good;bad.trace.newMismatches=1;reject(bad);
    bad=good;bad.trace.recoveredMismatches=0;reject(bad);bad=good;bad.trace.candidate.raw.mismatchedPixels=2;reject(bad);
    bad=good;bad.trace.candidate.raw.maximumError=.02f;reject(bad);
    std::cout<<"[PASS] OriginalWaveUvLiveAdmission positive=1 rejected="<<rejected<<" strictNinePlaneNegative=1 exactD32AlphaFadeCoverage=1"
        <<" newErrorGate=1 toleranceUnchanged=.002 liveRGBUnproven=1 productionAccepted=0\n";
}
}
