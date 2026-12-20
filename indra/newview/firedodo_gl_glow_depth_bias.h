// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace firedodo_native
{
// GL's fixed-depth polygon-offset unit is implementation-dependent. Measure
// it from an owned D24 attachment rather than infer it from the bit count.
// All objects are temporary, and every changed raw GL state is restored.
template<class Api>
bool calibrateGlowDepthBiasUnit(Api& api,float& unit,std::string& diagnostic)
{
    unit=0; diagnostic.clear();
    if(!api.glCreateTextures || !api.glTextureStorage2D || !api.glDeleteTextures ||
        !api.glCreateFramebuffers || !api.glNamedFramebufferTexture || !api.glNamedFramebufferDrawBuffer ||
        !api.glNamedFramebufferReadBuffer || !api.glCheckNamedFramebufferStatus || !api.glDeleteFramebuffers ||
        !api.glClearNamedFramebufferfv || !api.glCreateVertexArrays || !api.glDeleteVertexArrays ||
        !api.glBindVertexArray || !api.glCreateShader || !api.glShaderSource || !api.glCompileShader ||
        !api.glGetShaderiv || !api.glDeleteShader || !api.glCreateProgram || !api.glAttachShader ||
        !api.glLinkProgram || !api.glGetProgramiv || !api.glDeleteProgram || !api.glUseProgram ||
        !api.glGetUniformLocation || !api.glUniform1f || !api.glBindFramebuffer || !api.glGetTextureImage ||
        !api.glBindBuffer || !api.glGetIntegerv || !api.glGetBooleanv || !api.glGetFloatv ||
        !api.glGetDoublei_v || !api.glGetFloati_v || !api.glIsEnabled || !api.glIsEnabledi ||
        !api.glEnable || !api.glDisable || !api.glEnablei || !api.glDisablei || !api.glViewportIndexedf ||
        !api.glDepthFunc || !api.glDepthMask || !api.glDepthRangeIndexed || !api.glPolygonMode ||
        !api.glPolygonOffset || !api.glPixelStorei || !api.glDrawArrays || !api.glGetError || !api.glGetQueryiv)
        { diagnostic="missing-depth-bias-probe-entry-point"; return false; }
    const auto integer=[&](std::uint32_t name) { int value=0; api.glGetIntegerv(name,&value); return value; };
    struct Saved
    {
        int draw=0,program=0,vao=0,depthFunction=0,polygon[2]={},packBuffer=0;
        std::array<float,4> viewport{};
        std::array<int,8> pack{};
        std::array<double,2> depthRange{};
        unsigned char depthWrite=0,scissor=0;
        float factor=0,units=0,clamp=0;
        std::array<unsigned char,18> enabled{};
    } saved;
    constexpr std::array<std::uint32_t,18> capabilities{{0xb71,0xb44,0xb90,0x8c89,
        0x8037,0x80a0,0x809e,0x809f,0x8e51,0x864f,
        0x3000,0x3001,0x3002,0x3003,0x3004,0x3005,0x3006,0x3007}};
    constexpr std::array<std::uint32_t,8> packNames{{0xd05,0xd02,0xd03,0xd04,0x806c,0x806b,0xd00,0xd01}};
    saved.draw=integer(0x8ca6); saved.program=integer(0x8b8d); saved.vao=integer(0x85b5);
    saved.depthFunction=integer(0xb74); saved.packBuffer=integer(0x88ed);
    api.glGetFloati_v(0xba2,0,saved.viewport.data()); api.glGetIntegerv(0xb40,saved.polygon);
    api.glGetBooleanv(0xb72,&saved.depthWrite); api.glGetDoublei_v(0xb70,0,saved.depthRange.data());
    saved.scissor=api.glIsEnabledi(0xc11,0);
    api.glGetFloatv(0x8038,&saved.factor); api.glGetFloatv(0x2a00,&saved.units);
    if(api.glPolygonOffsetClamp) api.glGetFloatv(0x8e1b,&saved.clamp);
    for(unsigned index=0;index<capabilities.size();++index) saved.enabled[index]=api.glIsEnabled(capabilities[index]);
    for(unsigned index=0;index<packNames.size();++index) saved.pack[index]=integer(packNames[index]);
    const auto profile=integer(0x9126); if(profile&1) saved.polygon[1]=saved.polygon[0];
    const auto depthMode=integer(0x935d);
    unsigned char feedback=0; api.glGetBooleanv(0x8e24,&feedback);
    bool activeQuery=false;
    for(auto target:{0x8914u,0x8c2fu,0x8d6au,0x8c87u,0x8c88u,0x88bfu})
    {
        int query=0; api.glGetQueryiv(target,0x8865,&query); activeQuery|=query!=0;
    }
    if(api.glGetError()!=0 || (depthMode!=0x935e && depthMode!=0x935f))
        { diagnostic="depth-bias-probe-state-query"; return false; }
    if(feedback || activeQuery) { diagnostic="active-depth-bias-probe-query-or-feedback"; return false; }

    struct Restore
    {
        Api& api; const Saved& saved;
        const std::array<std::uint32_t,18>& capabilities;
        const std::array<std::uint32_t,8>& packNames;
        ~Restore()
        {
            api.glBindFramebuffer(0x8ca9,static_cast<std::uint32_t>(saved.draw));
            api.glUseProgram(static_cast<std::uint32_t>(saved.program));
            api.glBindVertexArray(static_cast<std::uint32_t>(saved.vao));
            api.glViewportIndexedf(0,saved.viewport[0],saved.viewport[1],saved.viewport[2],saved.viewport[3]);
            api.glDepthFunc(static_cast<std::uint32_t>(saved.depthFunction)); api.glDepthMask(saved.depthWrite);
            api.glDepthRangeIndexed(0,saved.depthRange[0],saved.depthRange[1]);
            if(saved.scissor) api.glEnablei(0xc11,0); else api.glDisablei(0xc11,0);
            if(saved.polygon[0]==saved.polygon[1]) api.glPolygonMode(0x408,static_cast<std::uint32_t>(saved.polygon[0]));
            else { api.glPolygonMode(0x404,static_cast<std::uint32_t>(saved.polygon[0]));
                api.glPolygonMode(0x405,static_cast<std::uint32_t>(saved.polygon[1])); }
            if(api.glPolygonOffsetClamp) api.glPolygonOffsetClamp(saved.factor,saved.units,saved.clamp);
            else api.glPolygonOffset(saved.factor,saved.units);
            for(unsigned index=0;index<capabilities.size();++index)
                if(saved.enabled[index]) api.glEnable(capabilities[index]); else api.glDisable(capabilities[index]);
            api.glBindBuffer(0x88eb,static_cast<std::uint32_t>(saved.packBuffer));
            for(unsigned index=0;index<packNames.size();++index) api.glPixelStorei(packNames[index],saved.pack[index]);
        }
    } restore{api,saved,capabilities,packNames};
    struct Objects
    {
        Api& api; std::uint32_t texture=0,framebuffer=0,vao=0,program=0,vertex=0,pixel=0;
        ~Objects() {
            if(vertex) api.glDeleteShader(vertex); if(pixel) api.glDeleteShader(pixel);
            if(program) api.glDeleteProgram(program); if(vao) api.glDeleteVertexArrays(1,&vao);
            if(framebuffer) api.glDeleteFramebuffers(1,&framebuffer); if(texture) api.glDeleteTextures(1,&texture);
        }
    } objects{api};
    const char* vertex=R"(#version 420 core
uniform float probeZ;
void main(){vec2 p=vec2((gl_VertexID==1)?3.0:-1.0,(gl_VertexID==2)?3.0:-1.0);
gl_Position=vec4(p,probeZ,1.0);})";
    const char* pixel="#version 420 core\nvoid main(){}";
    const auto compile=[&](std::uint32_t type,const char* source,std::uint32_t& shader) {
        shader=api.glCreateShader(type); if(!shader) return false;
        api.glShaderSource(shader,1,&source,nullptr); api.glCompileShader(shader);
        int ok=0; api.glGetShaderiv(shader,0x8b81,&ok); return ok!=0;
    };
    if(!compile(0x8b31,vertex,objects.vertex) || !compile(0x8b30,pixel,objects.pixel))
        { diagnostic="depth-bias-probe-shader"; return false; }
    objects.program=api.glCreateProgram(); api.glAttachShader(objects.program,objects.vertex);
    api.glAttachShader(objects.program,objects.pixel); api.glLinkProgram(objects.program);
    int linked=0; api.glGetProgramiv(objects.program,0x8b82,&linked);
    if(!linked) { diagnostic="depth-bias-probe-program"; return false; }
    const int location=api.glGetUniformLocation(objects.program,"probeZ");
    if(location<0) { diagnostic="depth-bias-probe-program"; return false; }
    api.glCreateTextures(0xde1,1,&objects.texture); api.glTextureStorage2D(objects.texture,1,0x81a6,1,1);
    api.glCreateFramebuffers(1,&objects.framebuffer);
    api.glNamedFramebufferTexture(objects.framebuffer,0x8d00,objects.texture,0);
    api.glNamedFramebufferDrawBuffer(objects.framebuffer,0); api.glNamedFramebufferReadBuffer(objects.framebuffer,0);
    api.glCreateVertexArrays(1,&objects.vao);
    if(!objects.texture || !objects.framebuffer || !objects.vao || api.glGetError()!=0 ||
        api.glCheckNamedFramebufferStatus(objects.framebuffer,0x8d40)!=0x8cd5)
        { diagnostic="depth-bias-probe-target"; return false; }
    api.glBindFramebuffer(0x8ca9,objects.framebuffer); api.glBindVertexArray(objects.vao); api.glUseProgram(objects.program);
    api.glViewportIndexedf(0,0,0,1,1); api.glDepthRangeIndexed(0,0.,1.);
    api.glDepthFunc(0x207); api.glDepthMask(1); api.glDisablei(0xc11,0);
    api.glPolygonMode(0x408,0x1b02);
    for(auto capability:capabilities) api.glDisable(capability);
    api.glEnable(0xb71); api.glBindBuffer(0x88eb,0);
    for(unsigned index=0;index<packNames.size();++index) api.glPixelStorei(packNames[index],index==0?4:0);
    std::array<double,3> measurements{};
    const std::array<float,3> depths{{.125f,.5f,.875f}};
    for(unsigned index=0;index<depths.size();++index)
    {
        api.glUniform1f(location,depthMode==0x935f?depths[index]:2*depths[index]-1);
        const auto draw=[&](float units,std::uint32_t& result) {
            const float one=1; api.glClearNamedFramebufferfv(objects.framebuffer,0x1801,0,&one);
            if(units==0) api.glDisable(0x8037); else api.glEnable(0x8037);
            if(api.glPolygonOffsetClamp) api.glPolygonOffsetClamp(0,units,0);
            else api.glPolygonOffset(0,units);
            api.glDrawArrays(4,0,3);
            api.glGetTextureImage(objects.texture,0,0x1902,0x1405,sizeof(result),&result);
            return api.glGetError()==0;
        };
        std::uint32_t baseline=0,positive=0,negative=0,positiveSmall=0,negativeSmall=0;
        if(!draw(0,baseline) || !draw(256,positive) || !draw(-256,negative) ||
            !draw(64,positiveSmall) || !draw(-64,negativeSmall))
            { diagnostic="depth-bias-probe-draw"; return false; }
        const double z=baseline/4294967295.;
        if(std::abs(z-depths[index])>2./16777215. || positive<=baseline || negative>=baseline)
            { diagnostic="depth-bias-probe-baseline"; return false; }
        // Subtract the smaller symmetric span to cancel the store phase
        // (e.g. an exactly .5 baseline rounding down by one D24 step).
        measurements[index]=((double(positive)-negative)-(double(positiveSmall)-negativeSmall))/(384.*4294967295.);
        const auto positiveUnit=(double(positive)-baseline)/(256.*4294967295.);
        const auto negativeUnit=(double(baseline)-negative)/(256.*4294967295.);
        if(std::abs(positiveUnit-negativeUnit)>2./(256.*16777215.))
            { diagnostic="nonlinear-depth-bias-probe"; return false; }
    }
    const double mean=(measurements[0]+measurements[1]+measurements[2])/3;
    for(double measured:measurements)
        if(std::abs(measured-mean)>2./(512.*16777215.))
            { diagnostic="inconsistent-depth-bias-probe"; return false; }
    if(!std::isfinite(mean) || mean<.5/16777215. || mean>16./16777215.)
        { diagnostic="unsupported-depth-bias-probe-unit"; return false; }
    unit=static_cast<float>(mean); return true;
}
}
