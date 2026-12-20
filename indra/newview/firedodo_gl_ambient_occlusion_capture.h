// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_ambient_occlusion_parameters.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>

namespace firedodo_native
{
// This is a binding observation, not pixel ownership. Only the authored SSAO
// noise image may subsequently be captured through captureSkyTexture2D.
struct AmbientOcclusionNoiseBinding
{
    std::uint32_t texture=0,sampler=0;
    Extent extent;
    int internalFormat=0;
};

namespace ambient_occlusion_capture_detail
{
struct Uniform
{
    const char* name;
    int type,size=1,location=-1;
};

template<class Api>
bool locations(Api& api,std::uint32_t program,Uniform* fields,unsigned count,
    std::string& diagnostic)
{
    if(count>12) { diagnostic="ambient-occlusion-uniform-count"; return false; }
    std::array<const char*,12> names{};
    std::array<std::uint32_t,12> indices{};
    std::array<int,12> types{},sizes{};
    for(unsigned index=0;index<count;++index) names[index]=fields[index].name;
    api.glGetUniformIndices(program,static_cast<int>(count),names.data(),indices.data());
    if(api.glGetError()!=0) { diagnostic="ambient-occlusion-uniform-indices"; return false; }
    for(unsigned index=0;index<count;++index) if(indices[index]==0xffffffffu)
        { diagnostic=std::string("ambient-occlusion-inactive-uniform:")+fields[index].name; return false; }
    api.glGetActiveUniformsiv(program,static_cast<int>(count),indices.data(),0x8a37,types.data());
    api.glGetActiveUniformsiv(program,static_cast<int>(count),indices.data(),0x8a38,sizes.data());
    if(api.glGetError()!=0) { diagnostic="ambient-occlusion-uniform-metadata"; return false; }
    // Validate every shape before any corresponding fixed-size payload read.
    for(unsigned index=0;index<count;++index)
        if(types[index]!=fields[index].type || sizes[index]!=fields[index].size)
            { diagnostic=std::string("ambient-occlusion-uniform-type:")+fields[index].name; return false; }
    for(unsigned index=0;index<count;++index)
    {
        fields[index].location=api.glGetUniformLocation(program,fields[index].name);
        if(api.glGetError()!=0 || fields[index].location<0)
            { diagnostic=std::string("ambient-occlusion-uniform-location:")+fields[index].name; return false; }
    }
    return true;
}

template<class Api>
bool floats(Api& api,std::uint32_t program,const Uniform& field,float* output,
    std::string& diagnostic)
{
    api.glGetUniformfv(program,field.location,output);
    if(api.glGetError()!=0)
        { diagnostic=std::string("ambient-occlusion-uniform-query:")+field.name; return false; }
    return true;
}

inline std::array<float,16> nativeInverse(const std::array<float,16>& gl)
{
    // transpose(GLinverse*C), C.z=2*z-w: ROW-vector native depth [0,1].
    std::array<float,16> result{};
    for(unsigned column=0;column<4;++column) {
        result[column]=gl[column]; result[4+column]=gl[4+column];
        result[8+column]=2.f*gl[8+column];
        result[12+column]=gl[12+column]-gl[8+column];
    }
    return result;
}

template<class Api>
bool boundary(Api& api,std::uint32_t program,Id frame,Extent extent,
    std::string& diagnostic,bool hasClipControl)
{
    if(!program || !frame || frame==invalidCompletion || !extent.valid() ||
       !api.glGetIntegerv || !api.glGetProgramiv || !api.glGetUniformIndices ||
       !api.glGetActiveUniformsiv || !api.glGetUniformLocation || !api.glGetUniformfv ||
       !api.glGetUniformiv || !api.glGetError || !api.glGetBooleanv || !api.glGetDoublev ||
       !api.glIsEnabled || !api.glActiveTexture || !api.glGetTexParameteriv ||
       !api.glGetTexParameterfv || !api.glGetTexLevelParameteriv)
        { diagnostic="missing-or-invalid-ambient-occlusion-input"; return false; }
    if(api.glGetError()!=0) { diagnostic="ambient-occlusion-preexisting-gl-error"; return false; }
    const auto integer=[&](std::uint32_t field) { int value=0; api.glGetIntegerv(field,&value); return value; };
    int current=0,linked=0,viewport[4]={},polygon[2]={};
    api.glGetIntegerv(0x8b8d,&current); api.glGetIntegerv(0x0ba2,viewport);
    api.glGetProgramiv(program,0x8b82,&linked);
    if(api.glGetError()!=0 || current<=0 || std::uint32_t(current)!=program || !linked)
        { diagnostic="ambient-occlusion-current-linked-program"; return false; }
    if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]!=static_cast<int>(extent.width) ||
       viewport[3]!=static_cast<int>(extent.height))
        { diagnostic="ambient-occlusion-viewport-extent"; return false; }
    unsigned char writes[4]={},depthWrite=0;
    api.glGetBooleanv(0x0c23,writes); api.glGetBooleanv(0x0b72,&depthWrite);
    if(api.glIsEnabled(0x0be2) || !api.glIsEnabled(0x0b71) || integer(0x0b74)!=0x0207 ||
       depthWrite || std::any_of(std::begin(writes),std::end(writes),[](unsigned char value) { return !value; }))
        { diagnostic="unsupported-ambient-occlusion-depth-blend-or-write-mask"; return false; }
    // The stock fullscreen triangle is CCW. Effective culling must retain it.
    if(api.glIsEnabled(0x0b44) && (integer(0x0b45)!=0x0405 || integer(0x0b46)!=0x0901))
        { diagnostic="unsupported-ambient-occlusion-fullscreen-cull"; return false; }
    api.glGetIntegerv(0x0b40,polygon);
    if(integer(0x9126)&1) polygon[1]=polygon[0];
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02)
        { diagnostic="unsupported-ambient-occlusion-polygon-mode"; return false; }
    for(const std::uint32_t state:{0x0b90u,0x8037u,0x8c89u,0x0bf2u,0x809eu,0x80a0u,0x8e51u,0x8f9du,0x8d69u})
        if(api.glIsEnabled(state)) { diagnostic="unsupported-ambient-occlusion-fragment-state"; return false; }
    for(unsigned plane=0;plane<8;++plane) if(api.glIsEnabled(0x3000+plane))
        { diagnostic="unsupported-ambient-occlusion-clip-distance"; return false; }
    if(api.glIsEnabled(0x0c11)) {
        int box[4]={}; api.glGetIntegerv(0x0c10,box);
        if(box[0]>0 || box[1]>0 || std::int64_t(box[0])+box[2]<extent.width ||
           std::int64_t(box[1])+box[3]<extent.height)
            { diagnostic="unsupported-ambient-occlusion-scissor"; return false; }
    }
    double range[2]={}; api.glGetDoublev(0x0b70,range);
    if(range[0]!=0 || range[1]!=1 || (hasClipControl &&
       (integer(0x935c)!=0x8ca1 || integer(0x935d)!=0x935e)))
        { diagnostic="unsupported-ambient-occlusion-depth-range-or-clip-control"; return false; }
    if(api.glGetError()!=0) { diagnostic="ambient-occlusion-state-query"; return false; }
    return true;
}

template<class Api>
bool sampler(Api& api,std::uint32_t program,const Uniform& field,Extent extent,
    bool noise,AmbientOcclusionNoiseBinding* output,std::string& diagnostic,bool hasAnisotropy,
    SkyTextureWrap* wrapU=nullptr,SkyTextureWrap* wrapV=nullptr,bool* depthLinear=nullptr)
{
    int active=0,units=0,unit=-1;
    api.glGetIntegerv(0x84e0,&active); api.glGetIntegerv(0x8b4d,&units);
    api.glGetUniformiv(program,field.location,&unit);
    if(api.glGetError()!=0 || units<=0 || active<0x84c0 || active-0x84c0>=units || unit<0 || unit>=units)
        { diagnostic=std::string("ambient-occlusion-sampler-unit:")+field.name; return false; }
    // Core GL has no indexed texture-binding query. Restore this raw selector;
    // no texture/sampler/program/buffer binding or rendering cache is changed.
    struct Restore { Api& api; int active; ~Restore() { api.glActiveTexture(static_cast<std::uint32_t>(active)); } } restore{api,active};
    api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
    int texture=0,samplerObject=0;
    api.glGetIntegerv(0x8069,&texture); api.glGetIntegerv(0x8919,&samplerObject);
    if(api.glGetError()!=0 || texture<=0 || samplerObject)
        { diagnostic=std::string("unsupported-ambient-occlusion-sampler-binding:")+field.name; return false; }
    int min=0,mag=0,s=0,t=0,base=0,compare=0,width=0,height=0,format=0,swizzle[4]={};
    const auto query=[&](std::uint32_t name,int& value) { api.glGetTexParameteriv(0x0de1,name,&value); };
    query(0x2801,min); query(0x2800,mag); query(0x2802,s); query(0x2803,t);
    query(0x813c,base); query(0x884c,compare);
    api.glGetTexParameteriv(0x0de1,0x8e46,swizzle);
    api.glGetTexLevelParameteriv(0x0de1,0,0x1000,&width);
    api.glGetTexLevelParameteriv(0x0de1,0,0x1001,&height);
    api.glGetTexLevelParameteriv(0x0de1,0,0x1003,&format);
    float bias=0,minLod=0,maxLod=0,anisotropy=1;
    api.glGetTexParameterfv(0x0de1,0x8501,&bias);
    api.glGetTexParameterfv(0x0de1,0x813a,&minLod); api.glGetTexParameterfv(0x0de1,0x813b,&maxLod);
    if(hasAnisotropy) api.glGetTexParameterfv(0x0de1,0x84fe,&anisotropy);
    const auto address=[](int value,SkyTextureWrap& result) {
        switch(value) {
        case 0x812f:result=SkyTextureWrap::Clamp;return true;
        case 0x2901:result=SkyTextureWrap::Repeat;return true;
        case 0x8370:result=SkyTextureWrap::Mirror;return true;
        default:return false;
        }
    };
    SkyTextureWrap capturedU=SkyTextureWrap::Clamp,capturedV=SkyTextureWrap::Clamp;
    const bool capturedAddress=address(s,capturedU) && address(t,capturedV);
    const bool addressSupported=capturedAddress && (noise ?
        capturedU==SkyTextureWrap::Repeat && capturedV==SkyTextureWrap::Repeat :
        wrapU && wrapV ? true : capturedU==SkyTextureWrap::Clamp && capturedV==SkyTextureWrap::Clamp);
    const int expectedSwizzle[4]={0x1903,0x1904,0x1905,0x1906};
    const std::string role=field.name;
    // bindDeferredShader can inherit the previous postprocess's Bilinear
    // depth filter. Observe it rather than changing ordinary GL state.
    const bool captureDepthFilter=role=="depthMap" && depthLinear;
    const bool linear=min==0x2601 && mag==0x2601;
    const bool filterSupported=(min==0x2600 && mag==0x2600) || (captureDepthFilter && linear);
    // Stock LLRenderTarget allocates GL_DEPTH_COMPONENT24 (0x81A6). With
    // comparison disabled/default swizzle, sampler2D .r is its normalized
    // depth, just as D32F/R32F provide the scalar read by the AO equations.
    const bool formatSupported=noise ? format==0x881b :
        role=="depthMap" ? (format==0x81a6 || format==0x8cac || format==0x822e) :
        role=="normalMap" ? (format==0x805b || format==0x8059 || format==0x881a || format==0x8814) :
        role=="lightMap" && (format==0x881a || format==0x8058 || format==0x1908);
    const auto queryError=api.glGetError();
    const char* failed=queryError?"query":
        !filterSupported?"filter":
        !addressSupported?"wrap":base!=0?"base-level":compare!=0?"compare-mode":
        width!=static_cast<int>(extent.width) || height!=static_cast<int>(extent.height)?"extent":
        !std::equal(std::begin(swizzle),std::end(swizzle),std::begin(expectedSwizzle))?"swizzle":
        !std::isfinite(bias) || bias!=0?"lod-bias":
        !std::isfinite(minLod) || minLod>0 || !std::isfinite(maxLod) || maxLod<0?"lod-range":
        !std::isfinite(anisotropy) || anisotropy!=1?"anisotropy":
        !formatSupported?"format":nullptr;
    if(failed)
    {
        // A supported format can fail a different predicate. Retain the
        // effective values so a live capture failure identifies that cause.
        diagnostic=std::string("unsupported-ambient-occlusion-sampler:")+field.name+
            ":format="+std::to_string(format)+":predicate="+failed+
            ":texture="+std::to_string(texture)+":unit="+std::to_string(unit)+
            ":min="+std::to_string(min)+":mag="+std::to_string(mag)+
            ":wrap="+std::to_string(s)+","+std::to_string(t)+
            ":base="+std::to_string(base)+":compare="+std::to_string(compare)+
            ":extent="+std::to_string(width)+"x"+std::to_string(height)+
            ":expected="+std::to_string(extent.width)+"x"+std::to_string(extent.height)+
            ":swizzle="+std::to_string(swizzle[0])+","+std::to_string(swizzle[1])+","+
                std::to_string(swizzle[2])+","+std::to_string(swizzle[3])+
            ":bias="+std::to_string(bias)+":lod="+std::to_string(minLod)+","+std::to_string(maxLod)+
            ":aniso="+std::to_string(anisotropy)+":glError="+std::to_string(queryError);
        return false;
    }
    if(output) { output->texture=static_cast<std::uint32_t>(texture); output->sampler=0;
        output->extent=extent; output->internalFormat=format; }
    if(wrapU && wrapV) { *wrapU=capturedU; *wrapV=capturedV; }
    if(captureDepthFilter) *depthLinear=linear;
    return true;
}
}

// Invoke only after the main-view AO draw while its actual state scope is live.
// Disabled AO needs frame metadata only and performs zero GL calls.
template<class Api>
bool captureAmbientOcclusionParameters(Api& api,std::uint32_t program,Id frame,Extent extent,
    bool enabled,bool lightMapHdr,AmbientOcclusionParameters& output,AmbientOcclusionNoiseBinding& noise,
    std::string& diagnostic,bool hasClipControl=false,bool hasAnisotropy=false)
{
    output={}; noise={}; diagnostic.clear();
    AmbientOcclusionParameters candidate; candidate.frame=frame; candidate.extent=extent;
    candidate.enabled=enabled; candidate.lightMapHdr=lightMapHdr;
    if(!enabled) {
        if(!candidate.validAo()) { diagnostic="invalid-disabled-ambient-occlusion-frame"; return false; }
        output=candidate; return true;
    }
    using namespace ambient_occlusion_capture_detail;
    if(!boundary(api,program,frame,extent,diagnostic,hasClipControl)) return false;
    Uniform selector{"use_gtao",0x1404};
    if(!locations(api,program,&selector,1,diagnostic)) return false;
    int mode=-1; api.glGetUniformiv(program,selector.location,&mode);
    if(api.glGetError()!=0 || (mode!=0 && mode!=1)) { diagnostic="ambient-occlusion-use-gtao"; return false; }
    candidate.useGtao=mode==1;
    Uniform fields[9]={{"inv_proj",0x8b5c},{"screen_res",0x8b50},{"ssao_factor",0x1406},
        {"depthMap",0x8b5e},{"normalMap",0x8b5e}};
    unsigned count=5;
    if(candidate.useGtao) { fields[count++]={"projection_matrix",0x8b5c}; fields[count++]={"gtao_radius",0x1406}; }
    else { fields[count++]={"ssao_radius",0x1406}; fields[count++]={"ssao_max_radius",0x1406};
        fields[count++]={"ssao_factor_inv",0x1406}; fields[count++]={"noiseMap",0x8b5e}; }
    if(!locations(api,program,fields,count,diagnostic)) return false;
    std::array<float,16> inverse{}; std::array<float,2> screen{};
    if(!floats(api,program,fields[0],inverse.data(),diagnostic) ||
       !floats(api,program,fields[1],screen.data(),diagnostic) ||
       !floats(api,program,fields[2],&candidate.ssaoFactor,diagnostic)) return false;
    if(screen!=std::array<float,2>{{float(extent.width),float(extent.height)}})
        { diagnostic="ambient-occlusion-screen-resolution"; return false; }
    candidate.inverseProjection=nativeInverse(inverse);
    if(candidate.useGtao) {
        std::array<float,16> projection{};
        if(!floats(api,program,fields[5],projection.data(),diagnostic) ||
           !floats(api,program,fields[6],&candidate.gtaoRadius,diagnostic)) return false;
        if(std::any_of(projection.begin(),projection.end(),[](float value) { return !std::isfinite(value); }))
            { diagnostic="ambient-occlusion-projection-matrix"; return false; }
        candidate.projectionScaleX=projection[0];
    } else if(!floats(api,program,fields[5],&candidate.ssaoRadius,diagnostic) ||
        !floats(api,program,fields[6],&candidate.ssaoMaxRadius,diagnostic) ||
        !floats(api,program,fields[7],&candidate.ssaoFactorInverse,diagnostic)) return false;
    if(!candidate.validAo()) { diagnostic="ambient-occlusion-invalid-effective-uniforms"; return false; }
    AmbientOcclusionNoiseBinding capturedNoise;
    if(!sampler(api,program,fields[3],extent,false,nullptr,diagnostic,hasAnisotropy,
            &candidate.depthWrapU,&candidate.depthWrapV,&candidate.depthLinear) ||
       !sampler(api,program,fields[4],extent,false,nullptr,diagnostic,hasAnisotropy) ||
       (!candidate.useGtao && !sampler(api,program,fields[8],{128,128},true,&capturedNoise,diagnostic,hasAnisotropy))) return false;
    if(api.glGetError()!=0) { diagnostic="ambient-occlusion-restored-texture-unit"; return false; }
    output=candidate; noise=capturedNoise; return true;
}

template<class Api>
bool captureAmbientOcclusionBlur(Api& api,std::uint32_t program,Id frame,Extent extent,unsigned passIndex,
    AmbientOcclusionBlurParameters& output,std::string& diagnostic,
    bool hasClipControl=false,bool hasAnisotropy=false)
{
    output={}; diagnostic.clear();
    if(passIndex>=2) { diagnostic="ambient-occlusion-blur-pass-index"; return false; }
    using namespace ambient_occlusion_capture_detail;
    if(!boundary(api,program,frame,extent,diagnostic,hasClipControl)) return false;
    Uniform fields[]={{"inv_proj",0x8b5c},{"screen_res",0x8b50},{"delta",0x8b50},
        {"dist_factor",0x1406},{"kern_scale",0x1406},{"kern[0]",0x8b51,4},
        {"depthMap",0x8b5e},{"normalMap",0x8b5e},{"lightMap",0x8b5e}};
    if(!locations(api,program,fields,9,diagnostic)) return false;
    AmbientOcclusionBlurParameters candidate; candidate.frame=frame; candidate.extent=extent;
    std::array<float,16> inverse{}; std::array<float,2> screen{};
    if(!floats(api,program,fields[0],inverse.data(),diagnostic) ||
       !floats(api,program,fields[1],screen.data(),diagnostic) ||
       !floats(api,program,fields[2],candidate.delta.data(),diagnostic) ||
       !floats(api,program,fields[3],&candidate.distFactor,diagnostic) ||
       !floats(api,program,fields[4],&candidate.kernScale,diagnostic)) return false;
    if(screen!=std::array<float,2>{{float(extent.width),float(extent.height)}})
        { diagnostic="ambient-occlusion-blur-screen-resolution"; return false; }
    candidate.inverseProjection=nativeInverse(inverse);
    const char* names[] = {"kern[0]","kern[1]","kern[2]","kern[3]"};
    for(unsigned index=0;index<4;++index) {
        Uniform element=fields[5]; element.name=names[index];
        if(index) { element.location=api.glGetUniformLocation(program,names[index]);
            if(api.glGetError()!=0 || element.location<0)
                { diagnostic=std::string("ambient-occlusion-uniform-location:")+names[index]; return false; } }
        // glGetUniformfv returns one element, never a complete uniform array.
        if(!floats(api,program,element,candidate.kernel[index].data(),diagnostic)) return false;
    }
    if(!candidate.valid(passIndex)) { diagnostic="ambient-occlusion-invalid-blur-uniforms"; return false; }
    if(!sampler(api,program,fields[6],extent,false,nullptr,diagnostic,hasAnisotropy,
            &candidate.depthWrapU,&candidate.depthWrapV,&candidate.depthLinear) ||
       !sampler(api,program,fields[7],extent,false,nullptr,diagnostic,hasAnisotropy) ||
       !sampler(api,program,fields[8],extent,false,nullptr,diagnostic,hasAnisotropy,
            &candidate.lightWrapU,&candidate.lightWrapV)) return false;
    if(api.glGetError()!=0) { diagnostic="ambient-occlusion-restored-texture-unit"; return false; }
    output=candidate; return true;
}
}
