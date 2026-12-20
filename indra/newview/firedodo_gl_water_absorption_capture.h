// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_absorption.h"
#include <array>
#include <cstdint>
#include <string>

namespace firedodo_native
{
// Capture after the actual soften draw, while its linked program is still
// current. No GL objects, bindings, uniforms, images or buffers are modified.
template<class Api>
bool captureWaterAbsorption(Api& api,std::uint32_t program,Id frame,Extent extent,
    WaterAbsorptionSnapshot& output,std::string& diagnostic)
{
    output={}; diagnostic.clear();
    if(!program || !frame || frame==invalidCompletion || !extent.valid() ||
       !api.glGetIntegerv || !api.glGetProgramiv || !api.glGetUniformIndices ||
       !api.glGetActiveUniformsiv || !api.glGetUniformLocation ||
       !api.glGetUniformfv || !api.glGetError)
        { diagnostic="missing-or-invalid-water-absorption-input"; return false; }
    // Reject a dirty entry boundary explicitly, without silently draining it.
    if(api.glGetError()!=0) { diagnostic="water-absorption-preexisting-gl-error"; return false; }
    int current=0,linked=0,viewport[4]={};
    api.glGetIntegerv(0x8b8d,&current); // GL_CURRENT_PROGRAM
    api.glGetIntegerv(0x0ba2,viewport); // GL_VIEWPORT
    api.glGetProgramiv(program,0x8b82,&linked); // GL_LINK_STATUS
    if(api.glGetError()!=0 || current<=0 || std::uint32_t(current)!=program || !linked)
        { diagnostic="water-absorption-current-linked-program"; return false; }
    if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]!=static_cast<int>(extent.width) ||
       viewport[3]!=static_cast<int>(extent.height))
        { diagnostic="water-absorption-viewport-extent"; return false; }
    const char* names[2]={"waterPlane","inv_proj"};
    std::uint32_t indices[2]={}; int types[2]={},sizes[2]={},locations[2]={};
    api.glGetUniformIndices(program,2,names,indices);
    if(api.glGetError()!=0) { diagnostic="water-absorption-uniform-indices"; return false; }
    for(unsigned index=0;index<2;++index) if(indices[index]==0xffffffffu)
        { diagnostic=std::string("water-absorption-inactive-uniform:")+names[index]; return false; }
    api.glGetActiveUniformsiv(program,2,indices,0x8a37,types); // GL_UNIFORM_TYPE
    api.glGetActiveUniformsiv(program,2,indices,0x8a38,sizes); // GL_UNIFORM_SIZE
    if(api.glGetError()!=0) { diagnostic="water-absorption-uniform-metadata"; return false; }
    const int expected[2]={0x8b52,0x8b5c}; // vec4,mat4
    // Both shapes must pass before either fixed-size payload buffer is read.
    for(unsigned index=0;index<2;++index)
    {
        if(types[index]!=expected[index] || sizes[index]!=1)
            { diagnostic=std::string("water-absorption-uniform-type:")+names[index]; return false; }
        locations[index]=api.glGetUniformLocation(program,names[index]);
        if(api.glGetError()!=0 || locations[index]<0)
            { diagnostic=std::string("water-absorption-uniform-location:")+names[index]; return false; }
    }
    WaterAbsorptionSnapshot candidate; candidate.frame=frame; candidate.extent=extent;
    std::array<float,16> glInverse{};
    api.glGetUniformfv(program,locations[0],candidate.waterPlane.data());
    if(api.glGetError()!=0) { diagnostic="water-absorption-uniform-query:waterPlane"; return false; }
    api.glGetUniformfv(program,locations[1],glInverse.data());
    if(api.glGetError()!=0) { diagnostic="water-absorption-uniform-query:inv_proj"; return false; }
    // GL uses a COLUMN vector and clip z in [-w,w]. Native lighting uses a
    // ROW vector and depth [0,1]: transpose(GLinverse * C), C.z=2*z-w.
    for(unsigned column=0;column<4;++column)
    {
        candidate.inverseProjection[column]=glInverse[column];
        candidate.inverseProjection[4+column]=glInverse[4+column];
        candidate.inverseProjection[8+column]=2.f*glInverse[8+column];
        candidate.inverseProjection[12+column]=glInverse[12+column]-glInverse[8+column];
    }
    if(!candidate.valid()) { diagnostic="water-absorption-invalid-effective-uniforms"; return false; }
    output=candidate; return true;
}
}
