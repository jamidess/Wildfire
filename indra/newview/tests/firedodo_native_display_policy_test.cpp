// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_display_policy.h"
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <limits>

namespace
{
using firedodo_native::NativeDisplayPolicy;
using firedodo_native::NativeDisplayPolicyInput;
using firedodo_native::selectNativeDisplayPolicy;
unsigned checks=0;
void require(bool value,const char* label)
{
    ++checks;
    if(!value) { std::cerr<<"[FAIL] "<<label<<std::endl; std::exit(1); }
}
bool resetOutput(const NativeDisplayPolicy& value)
{
    const NativeDisplayPolicy empty;
    return value.transfer==empty.transfer && value.gamma==empty.gamma &&
        value.manualExposure==empty.manualExposure && value.tonemapMix==empty.tonemapMix;
}
}

int main()
{
    NativeDisplayPolicyInput input;
    input.gamma=2.2f; input.manualExposure=1.75f; input.tonemapMix=.375f;
    NativeDisplayPolicy selected;
    require(selectNativeDisplayPolicy(input,selected) && selected.transfer==4,
        "modern HDR selects the stock ACES Hill display curve");
    require(selected.gamma==2.2f && selected.manualExposure==1.75f && selected.tonemapMix==.375f,
        "actual gamma/exposure/mix are owned controls, not fixed unity substitutes");
    input.tonemapType=0;
    require(selectNativeDisplayPolicy(input,selected) && selected.transfer==0,
        "modern HDR neutral selector remains distinct from ACES");

    // Independent decision cases discriminate the source program selection,
    // especially legacy priority and HDR/NO_POST bypass of the curve switch.
    struct Case { bool hdr,noPost,legacy; std::uint32_t type,transfer; };
    const Case sourcePrograms[]={
        {false,false,false,99,5}, {false,true,false,99,5},
        {true,true,false,99,5}, {true,false,true,99,1},
        {true,true,true,99,1}, {false,false,true,99,1}, {false,true,true,99,1}};
    for(const auto& program:sourcePrograms)
    {
        input.hdr=program.hdr; input.noPost=program.noPost; input.legacy=program.legacy;
        input.tonemapType=program.type;
        require(selectNativeDisplayPolicy(input,selected) && selected.transfer==program.transfer,
            "actual inactive curve selector is irrelevant to linear or legacy source program");
        require(selected.gamma==2.2f && selected.manualExposure==1.75f && selected.tonemapMix==.375f,
            "inactive controls remain exact metadata without changing source program selection");
    }

    input={}; input.manualExposure=-10;
    require(selectNativeDisplayPolicy(input,selected) && selected.manualExposure==.5f,
        "effective manual exposure clamps low values to the stock .5 boundary");
    input.manualExposure=12;
    require(selectNativeDisplayPolicy(input,selected) && selected.manualExposure==4,
        "effective manual exposure clamps high values to the stock 4 boundary");
    input.manualExposure=.5f; input.tonemapMix=0; input.gamma=.01f;
    require(selectNativeDisplayPolicy(input,selected) && selected.manualExposure==.5f &&
        selected.tonemapMix==0 && selected.gamma==.01f,
        "zero curve mix and lower scalar boundaries remain exact");
    input.manualExposure=4; input.tonemapMix=1; input.gamma=8;
    require(selectNativeDisplayPolicy(input,selected) && selected.manualExposure==4 &&
        selected.tonemapMix==1 && selected.gamma==8,
        "full curve mix and upper scalar boundaries remain exact");

    const auto reject=[&](const NativeDisplayPolicyInput& invalid,const char* label)
    {
        selected.transfer=999; selected.gamma=7; selected.manualExposure=3; selected.tonemapMix=.5f;
        require(!selectNativeDisplayPolicy(invalid,selected) && resetOutput(selected),label);
    };
    input={}; input.tonemapType=2;
    reject(input,"active modern HDR unknown curve rejects atomically instead of inventing an exposure-free fallback");
    input.tonemapType=(std::numeric_limits<std::uint32_t>::max)();
    reject(input,"active modern HDR out-of-range curve selector is unsupported");
    const float nan=(std::numeric_limits<float>::quiet_NaN)();
    const float infinity=(std::numeric_limits<float>::infinity)();
    for(float value:{nan,infinity,-infinity})
    {
        input={}; input.gamma=value; reject(input,"nonfinite gamma rejects before publication");
        input={}; input.manualExposure=value; reject(input,"nonfinite manual exposure never silently clamps to a valid control");
        input={}; input.tonemapMix=value; reject(input,"nonfinite mix rejects before publication");
    }
    input={}; input.gamma=.009f; reject(input,"unsupported lower gamma rejects");
    input={}; input.gamma=8.01f; reject(input,"unsupported upper gamma rejects");
    input={}; input.tonemapMix=-.001f; reject(input,"negative curve mix rejects rather than extrapolates");
    input={}; input.tonemapMix=1.001f; reject(input,"excess curve mix rejects rather than extrapolates");
    input={}; input.hdr=false; input.legacy=true; input.noPost=true; input.tonemapMix=nan;
    reject(input,"even inactive invalid metadata rejects atomically");
    input={};
    require(selectNativeDisplayPolicy(input,selected) && selected.transfer==4,
        "valid display policy retries after rejected generations");
    std::cout<<"[PASS] Native display policy CPU: effective HDR/no-post/legacy source selection, "
        "actual exposure/mix metadata, stock exposure clamp, unsupported curve and atomic finite admission ("
        <<checks<<" checks)"<<std::endl;
    return 0;
}
