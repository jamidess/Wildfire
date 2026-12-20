// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_deferred_sky_policy.h"
#include <cstdint>
#include <string>

namespace firedodo_native
{
// Only called after the matched main-view gDeferredSoftenProgram draw. The
// non-HDRI sky program does not consume sky_hdr_scale and is not a source for
// this policy. All entry points below are queries: no GL state is written.
template<class Api>
bool captureDeferredSkyColorPolicy(Api& api,std::uint32_t program,Id frame,Extent extent,
    DeferredSkyColorPolicy& output,std::string& diagnostic)
{
    output={}; diagnostic.clear();
    if(!program || !frame || frame==invalidCompletion || !extent.valid())
        { diagnostic="deferred-sky-invalid-frame-or-program"; return false; }
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetUniformIndices ||
       !api.glGetActiveUniformsiv || !api.glGetUniformLocation || !api.glGetUniformfv ||
       !api.glGetUniformiv || !api.glGetError)
        { diagnostic="missing-deferred-sky-policy-entry-point"; return false; }
    // Do not silently drain an error belonging to earlier rendering. A dirty
    // boundary rejects this diagnostic explicitly before observing uniforms.
    if(api.glGetError()!=0)
        { diagnostic="deferred-sky-preexisting-gl-error"; return false; }
    int current=0,linked=0;
    api.glGetIntegerv(0x8b8d,&current); // GL_CURRENT_PROGRAM
    if(api.glGetError()!=0)
        { diagnostic="deferred-sky-current-program-query"; return false; }
    if(static_cast<std::uint32_t>(current)!=program)
        { diagnostic="deferred-sky-current-program"; return false; }
    api.glGetProgramiv(program,0x8b82,&linked); // GL_LINK_STATUS
    if(api.glGetError()!=0 || !linked)
        { diagnostic="deferred-sky-program-link"; return false; }
    const auto location=[&](const char* name,std::uint32_t expected) {
        std::uint32_t index=0xffffffffu;
        api.glGetUniformIndices(program,1,&name,&index);
        if(api.glGetError()!=0 || index==0xffffffffu)
            { diagnostic=std::string("deferred-sky-uniform-inactive:")+name; return -1; }
        int type=0,size=0;
        api.glGetActiveUniformsiv(program,1,&index,0x8a37,&type); // GL_UNIFORM_TYPE
        api.glGetActiveUniformsiv(program,1,&index,0x8a38,&size); // GL_UNIFORM_SIZE
        if(api.glGetError()!=0 || type!=static_cast<int>(expected) || size!=1)
            { diagnostic=std::string("deferred-sky-uniform-type:")+name; return -1; }
        const int result=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0 || result<0)
            { diagnostic=std::string("deferred-sky-uniform-location:")+name; return -1; }
        return result;
    };
    // Validate both scalar shapes before either buffer read. A vec4/array
    // cannot overrun these scalar destinations even on an unsupported shader.
    const int scale=location("sky_hdr_scale",0x1406); // GL_FLOAT
    if(scale<0) return false;
    const int classic=location("classic_mode",0x1404); // GL_INT
    if(classic<0) return false;
    DeferredSkyColorPolicy candidate;
    candidate.frameId=frame; candidate.extent=extent;
    api.glGetUniformfv(program,scale,&candidate.skyHdrScale);
    if(api.glGetError()!=0)
        { diagnostic="deferred-sky-uniform-query:sky_hdr_scale"; return false; }
    api.glGetUniformiv(program,classic,&candidate.classicMode);
    if(api.glGetError()!=0)
        { diagnostic="deferred-sky-uniform-query:classic_mode"; return false; }
    if(!candidate.valid())
        { diagnostic="unsupported-deferred-sky-color-policy"; return false; }
    output=candidate; return true;
}
}
