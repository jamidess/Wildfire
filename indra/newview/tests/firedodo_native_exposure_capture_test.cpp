// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_exposure_capture.h"
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <limits>

namespace
{
using firedodo_native::NativeExposureCaptureInput;
using firedodo_native::ExposureParameters;
using firedodo_native::captureNativeExposureParameters;
unsigned checks=0;
void require(bool condition,const char* label)
{
    ++checks;
    if(!condition) { std::cerr<<"[FAIL] "<<label<<std::endl; std::exit(1); }
}
bool resetOutput(const ExposureParameters& value)
{
    const ExposureParameters empty;
    return value.coefficient==empty.coefficient && value.exposureMin==empty.exposureMin &&
        value.exposureMax==empty.exposureMax && value.diffuseLuminanceScale==empty.diffuseLuminanceScale;
}
}

int main()
{
    NativeExposureCaptureInput input;
    // Actual declared setting defaults differ from the cached-control fallback
    // literals. The owning bridge, not this helper, chooses the source values.
    input.coefficient=.5f; input.diffuseLuminanceScale=.5f;
    ExposureParameters captured;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==1 && captured.exposureMax==1,
        "no positive probe ambiance leaves the stock unity interval despite dynamic-enabled preference");
    require(captured.coefficient==.5f && captured.diffuseLuminanceScale==.5f,
        "effective coefficient/luminance scale are owned without substituting cached-control fallbacks");

    input.probeAmbiance=.2f; input.skyGamma=9.f;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==1.f/6.f && captured.exposureMax==6.f,
        "probe environment gamma9 gives independent expected HDR range [1/6,6], not [1/9,9]");
    input.skyGamma=.25f;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==1 && captured.exposureMax==1,
        "HDR scale exactly one does not expand exposure interval");
    input.skyGamma=0;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==1 && captured.exposureMax==1,
        "finite zero gamma follows the nonexpanded source branch without reciprocal zero");
    input.skyGamma=9; input.dynamicEnabled=false;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==1 && captured.exposureMax==1,
        "dynamic disabled outside sky-settings mode ignores bright probe gamma");

    input.useSkySettings=true; input.hdrOffset=2.5f; input.hdrMin=.25f; input.hdrMax=.75f;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==2.5f && captured.exposureMax==2.5f,
        "sky settings with dynamic disabled use actual HDR offset, not unity");
    input.dynamicEnabled=true;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==2.25f && captured.exposureMax==3.25f,
        "sky-settings interval uses distinct subtract-min/add-max spans, overriding probe gamma fallback");
    input.probeAmbiance=0; input.skyGamma=1;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==2.25f && captured.exposureMax==3.25f,
        "active sky-settings interval does not depend on probe ambiance");
    input.hdrOffset=1; input.hdrMin=1; input.hdrMax=2;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==0 && captured.exposureMax==3,
        "valid zero lower exposure endpoint remains exact");
    input.diffuseLuminanceScale=0;
    require(captureNativeExposureParameters(input,captured) && captured.diffuseLuminanceScale==0,
        "zero geometry luminance scale is admitted as an actual source control");
    input.dynamicEnabled=false; input.hdrOffset=0;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==0 && captured.exposureMax==0,
        "finite zero fixed sky offset is a valid black exposure control");

    const auto reject=[&](const NativeExposureCaptureInput& invalid,const char* label)
    {
        captured.coefficient=7; captured.exposureMin=2; captured.exposureMax=3;
        captured.diffuseLuminanceScale=9;
        require(!captureNativeExposureParameters(invalid,captured) && resetOutput(captured),label);
    };
    for(float value:{(std::numeric_limits<float>::quiet_NaN)(),(std::numeric_limits<float>::infinity)(),
        -(std::numeric_limits<float>::infinity)()})
    {
        input={}; input.coefficient=value; reject(input,"nonfinite coefficient rejects atomically");
        input={}; input.diffuseLuminanceScale=value; reject(input,"nonfinite diffuse luminance scale rejects atomically");
        input={}; input.probeAmbiance=value; reject(input,"nonfinite probe ambiance rejects atomically");
        input={}; input.skyGamma=value; reject(input,"nonfinite sky gamma rejects atomically");
        input={}; input.hdrOffset=value; reject(input,"nonfinite HDR offset rejects atomically");
        input={}; input.hdrMin=value; reject(input,"nonfinite HDR minimum span rejects atomically");
        input={}; input.hdrMax=value; reject(input,"nonfinite HDR maximum span rejects atomically");
    }
    input={}; input.coefficient=0; reject(input,"zero coefficient rejects the stock clamp/divide zero singularity");
    input={}; input.coefficient=-.1f; reject(input,"negative coefficient has no supported native exposure contract");
    input={}; input.diffuseLuminanceScale=-1; reject(input,"negative geometry luminance scale rejects");
    input={}; input.skyGamma=-1; reject(input,"negative gamma cannot silently become valid unity exposure");
    input={}; input.probeAmbiance=-1; input.skyGamma=9;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==1 && captured.exposureMax==1,
        "nonpositive finite probe ambiance follows the exact unexpanded source branch");
    input={}; input.useSkySettings=true; input.hdrOffset=.25f; input.hdrMin=.5f;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==-.25f && captured.exposureMax==.25f,
        "negative raw effective endpoint is retained for stock final max-scale clamp, not altered at capture");
    input={}; input.useSkySettings=true; input.hdrOffset=-1; input.hdrMin=-3; input.hdrMax=-2;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==2 && captured.exposureMax==-3,
        "finite reversed raw sky endpoints preserve stock mix order without sorting or clipping");
    input={}; input.useSkySettings=true; input.hdrOffset=(std::numeric_limits<float>::max)();
    input.hdrMax=(std::numeric_limits<float>::max)();
    reject(input,"finite settings that overflow effective upper endpoint reject atomically");
    input={}; input.dynamicEnabled=false; input.useSkySettings=false; input.hdrMax=-1;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==1 && captured.exposureMax==1,
        "finite inactive HDR metadata has no effect on the selected unity interval");
    input={}; input.coefficient=.5f; input.diffuseLuminanceScale=.5f; input.probeAmbiance=.2f; input.skyGamma=4;
    require(captureNativeExposureParameters(input,captured) && captured.exposureMin==.25f && captured.exposureMax==4 &&
        captured.coefficient==.5f && captured.diffuseLuminanceScale==.5f,
        "valid actual settings retry after failures");
    input.skyGamma=9; input.coefficient=99;
    require(captured.exposureMax==4 && captured.coefficient==.5f,
        "captured exposure arithmetic owns values after caller input mutation");
    std::cout<<"[PASS] Native exposure CPU capture: effective sky/probe/dynamic interval branches, "
        "actual coefficient/luminance scale, raw endpoint order, finite atomic admission and retry ("
        <<checks<<" checks)"<<std::endl;
    return 0;
}
