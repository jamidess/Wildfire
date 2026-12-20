// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_ssr.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace firedodo_native
{
// Read the explicit linked program without binding it. At the late scene
// boundary another alpha/glow program can be current; its binding is untouched.
// This adapter captures controls only, never scene textures or GL images.
template<class Api>
bool captureSsrControls(Api& api,std::uint32_t program,Id frame,Extent extent,
    SsrParameters& output,std::string* diagnostics=nullptr)
{
    if(diagnostics) diagnostics->clear();
    const auto fail=[diagnostics](const std::string& reason) {
        if(diagnostics) *diagnostics=reason;
        return false;
    };
    if(!program || !frame || frame==invalidCompletion || !extent.valid() ||
       !api.glGetProgramiv || !api.glGetUniformIndices || !api.glGetActiveUniformsiv ||
       !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetError)
        return fail("missing-or-invalid-ssr-control-input");
    if(api.glGetError()!=0) return fail("ssr-control-preexisting-gl-error");
    int linked=0;
    api.glGetProgramiv(program,0x8b82,&linked); // GL_LINK_STATUS
    if(api.glGetError()!=0 || linked!=1) return fail("ssr-control-linked-program");

    constexpr std::size_t count=8;
    const char* names[count]={"iterationCount","rayStep","distanceBias","depthRejectBias",
        "glossySampleCount","adaptiveStepMultiplier","screen_res","POISSON3D_SAMPLES[0]"};
    std::array<std::uint32_t,count> indices{};
    std::array<int,count> types{},sizes{},locations{};
    api.glGetUniformIndices(program,static_cast<int>(count),names,indices.data());
    if(api.glGetError()!=0) return fail("ssr-control-uniform-indices");
    for(std::size_t index=0;index<count;++index)
        if(indices[index]==0xffffffffu)
            return fail(std::string("ssr-control-inactive-uniform:")+names[index]);
    api.glGetActiveUniformsiv(program,static_cast<int>(count),indices.data(),0x8a37,types.data());
    if(api.glGetError()!=0) return fail("ssr-control-uniform-types");
    api.glGetActiveUniformsiv(program,static_cast<int>(count),indices.data(),0x8a38,sizes.data());
    if(api.glGetError()!=0) return fail("ssr-control-uniform-sizes");
    // Admit every shape before a fixed-size destination is passed to GL.
    for(std::size_t index=0;index<count;++index)
    {
        const int expectedType=index<6?0x1406:(index==6?0x8b50:0x8b51); // FLOAT,vec2,vec3
        const int expectedSize=index==7?128:1;
        if(types[index]!=expectedType || sizes[index]!=expectedSize)
            return fail(std::string("ssr-control-uniform-shape:")+names[index]);
    }
    for(std::size_t index=0;index<count;++index)
    {
        locations[index]=api.glGetUniformLocation(program,names[index]);
        if(api.glGetError()!=0 || locations[index]<0)
            return fail(std::string("ssr-control-uniform-location:")+names[index]);
    }
    std::array<int,128> poissonLocations{};
    poissonLocations[0]=locations[7];
    for(unsigned index=1;index<poissonLocations.size();++index)
    {
        char name[48]={};
        const int written=std::snprintf(name,sizeof(name),"POISSON3D_SAMPLES[%u]",index);
        if(written<=0 || static_cast<std::size_t>(written)>=sizeof(name))
            return fail("ssr-control-poisson-element-name");
        poissonLocations[index]=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0 || poissonLocations[index]<0)
            return fail(std::string("ssr-control-uniform-location:")+name);
    }

    // Preserve the caller's native history-camera matrices and sampler policy.
    // A failure leaves that entire prior generation unchanged.
    SsrParameters candidate=output;
    candidate.frame=frame; candidate.extent=extent;
    const std::array<float*,6> controls{{&candidate.iterationCount,&candidate.rayStep,
        &candidate.distanceBias,&candidate.depthRejectBias,&candidate.glossySampleCount,
        &candidate.adaptiveStepMultiplier}};
    for(std::size_t index=0;index<controls.size();++index)
    {
        api.glGetUniformfv(program,locations[index],controls[index]);
        if(api.glGetError()!=0)
            return fail(std::string("ssr-control-uniform-read:")+names[index]);
    }
    std::array<float,2> screen{};
    api.glGetUniformfv(program,locations[6],screen.data());
    if(api.glGetError()!=0) return fail("ssr-control-uniform-read:screen_res");
    if(screen[0]!=static_cast<float>(extent.width) || screen[1]!=static_cast<float>(extent.height))
        return fail("ssr-control-screen-extent");
    // glGetUniformfv returns ONE array element, even when the active uniform
    // reports size 128. Query all element locations and copy one vec3 per call.
    for(std::size_t index=0;index<poissonLocations.size();++index)
    {
        api.glGetUniformfv(program,poissonLocations[index],candidate.poisson[index].data());
        if(api.glGetError()!=0) return fail("ssr-control-poisson-element-read");
    }
    if(!candidate.valid()) return fail("ssr-control-invalid-effective-parameters");
    output=candidate;
    return true;
}

template<class Api>
bool captureSsrControls(Api& api,std::uint32_t program,Id frame,Extent extent,
    SsrParameters& output,std::string& diagnostics)
{
    return captureSsrControls(api,program,frame,extent,output,&diagnostics);
}

// A bound sampler object overrides a texture's filtering/address parameters.
// Check the explicit program's actual scene sampler units before relying on
// texture-object metadata. Indexed queries do not change the active unit.
template<class Api>
bool captureSsrSamplerBindings(Api& api,std::uint32_t program,std::string* diagnostics=nullptr)
{
    if(diagnostics) diagnostics->clear();
    const auto fail=[diagnostics](const std::string& reason) {
        if(diagnostics) *diagnostics=reason;
        return false;
    };
    if(!program || !api.glGetProgramiv || !api.glGetUniformIndices ||
       !api.glGetActiveUniformsiv || !api.glGetUniformLocation ||
       !api.glGetUniformiv || !api.glGetIntegeri_v || !api.glGetError)
        return fail("missing-or-invalid-ssr-sampler-binding-input");
    if(api.glGetError()!=0) return fail("ssr-sampler-binding-preexisting-gl-error");
    int linked=0;
    api.glGetProgramiv(program,0x8b82,&linked);
    if(api.glGetError()!=0 || linked!=1) return fail("ssr-sampler-binding-linked-program");
    const char* names[2]={"sceneMap","sceneDepth"};
    std::array<std::uint32_t,2> indices{};
    std::array<int,2> types{},sizes{},locations{};
    api.glGetUniformIndices(program,2,names,indices.data());
    if(api.glGetError()!=0) return fail("ssr-sampler-binding-uniform-indices");
    for(std::size_t index=0;index<indices.size();++index)
        if(indices[index]==0xffffffffu)
            return fail(std::string("ssr-sampler-binding-inactive-uniform:")+names[index]);
    api.glGetActiveUniformsiv(program,2,indices.data(),0x8a37,types.data());
    if(api.glGetError()!=0) return fail("ssr-sampler-binding-uniform-types");
    api.glGetActiveUniformsiv(program,2,indices.data(),0x8a38,sizes.data());
    if(api.glGetError()!=0) return fail("ssr-sampler-binding-uniform-sizes");
    for(std::size_t index=0;index<indices.size();++index)
        if(types[index]!=0x8b5e || sizes[index]!=1) // GL_SAMPLER_2D
            return fail(std::string("ssr-sampler-binding-uniform-shape:")+names[index]);
    for(std::size_t index=0;index<indices.size();++index)
    {
        locations[index]=api.glGetUniformLocation(program,names[index]);
        if(api.glGetError()!=0 || locations[index]<0)
            return fail(std::string("ssr-sampler-binding-uniform-location:")+names[index]);
    }
    for(std::size_t index=0;index<indices.size();++index)
    {
        int unit=-1;
        api.glGetUniformiv(program,locations[index],&unit);
        if(api.glGetError()!=0 || unit<0)
            return fail(std::string("ssr-sampler-binding-invalid-unit:")+names[index]);
        int sampler=0;
        // Out-of-range units are rejected by the actual indexed GL query.
        api.glGetIntegeri_v(0x8919,static_cast<std::uint32_t>(unit),&sampler); // GL_SAMPLER_BINDING
        if(api.glGetError()!=0)
            return fail(std::string("ssr-sampler-binding-unit-query:")+names[index]);
        if(sampler!=0)
            return fail(std::string("ssr-sampler-binding-override:")+names[index]);
    }
    return true;
}

template<class Api>
bool captureSsrSamplerBindings(Api& api,std::uint32_t program,std::string& diagnostics)
{
    return captureSsrSamplerBindings(api,program,&diagnostics);
}

// Direct-state queries retain all texture bindings. Only the effective filter
// and address modes of the actual scene-map textures are read; there are no
// pixel readbacks and no assumptions about inherited depth-wrap defaults.
template<class Api>
bool captureSsrSamplerMetadata(Api& api,std::uint32_t colorTexture,std::uint32_t depthTexture,
    SsrParameters& output,std::string* diagnostics=nullptr)
{
    if(diagnostics) diagnostics->clear();
    const auto fail=[diagnostics](const std::string& reason) {
        if(diagnostics) *diagnostics=reason;
        return false;
    };
    if(!colorTexture || !depthTexture || colorTexture==depthTexture ||
       !api.glGetTextureParameteriv || !api.glGetError)
        return fail("missing-or-invalid-ssr-sampler-input");
    if(api.glGetError()!=0) return fail("ssr-sampler-preexisting-gl-error");
    SsrParameters candidate=output;
    const std::array<std::uint32_t,2> textures{{colorTexture,depthTexture}};
    const std::array<std::uint32_t,4> names{{0x2801,0x2800,0x2802,0x2803}}; // MIN,MAG,S,T
    for(std::size_t index=0;index<textures.size();++index)
    {
        std::array<int,4> values{};
        for(std::size_t parameter=0;parameter<names.size();++parameter)
        {
            api.glGetTextureParameteriv(textures[index],names[parameter],&values[parameter]);
            if(api.glGetError()!=0) return fail("ssr-sampler-texture-parameter-read");
        }
        if(values[0]!=values[1] || (values[0]!=0x2600 && values[0]!=0x2601))
            return fail("ssr-sampler-unsupported-effective-filter");
        std::array<SsrTextureWrap,2> wraps{};
        for(std::size_t coordinate=0;coordinate<wraps.size();++coordinate)
        {
            switch(values[coordinate+2])
            {
                case 0x2901: wraps[coordinate]=SsrTextureWrap::Repeat; break;
                case 0x8370: wraps[coordinate]=SsrTextureWrap::Mirror; break;
                case 0x812f: wraps[coordinate]=SsrTextureWrap::Clamp; break;
                default: return fail("ssr-sampler-unsupported-effective-wrap");
            }
        }
        if(index==0)
        {
            candidate.colorLinear=values[0]==0x2601;
            candidate.colorWrapU=wraps[0]; candidate.colorWrapV=wraps[1];
        }
        else
        {
            candidate.depthLinear=values[0]==0x2601;
            candidate.depthWrapU=wraps[0]; candidate.depthWrapV=wraps[1];
        }
    }
    if(!candidate.controlsValid()) return fail("ssr-sampler-invalid-parameters");
    output=candidate;
    return true;
}

template<class Api>
bool captureSsrSamplerMetadata(Api& api,std::uint32_t colorTexture,std::uint32_t depthTexture,
    SsrParameters& output,std::string& diagnostics)
{
    return captureSsrSamplerMetadata(api,colorTexture,depthTexture,output,&diagnostics);
}
}
