// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_projector_shadow_parameters.h"
#include "firedodo_gl_ambient_occlusion_capture.h"

namespace firedodo_native
{
namespace projector_shadow_capture_detail
{
// This observes only a selected slot's sampler metadata. Its depth image is
// subsequently rendered from owned casters by D3D12, never read from OpenGL.
template<class Api>
bool comparisonSampler(Api& api,std::uint32_t program,
    const ambient_occlusion_capture_detail::Uniform& field,Extent extent,
    std::string& diagnostic,bool hasAnisotropy)
{
    int active=0,units=0,unit=-1;
    api.glGetIntegerv(0x84e0,&active); api.glGetIntegerv(0x8b4d,&units);
    api.glGetUniformiv(program,field.location,&unit);
    if(api.glGetError()!=0 || units<=0 || active<0x84c0 || active-0x84c0>=units || unit<0 || unit>=units)
        { diagnostic=std::string("projector-shadow-sampler-unit:")+field.name; return false; }
    struct Restore {
        Api& api; int active;
        ~Restore() { api.glActiveTexture(static_cast<std::uint32_t>(active)); }
    } restore{api,active};
    api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
    int texture=0,sampler=0;
    api.glGetIntegerv(0x8069,&texture); api.glGetIntegerv(0x8919,&sampler);
    if(api.glGetError()!=0 || texture<=0 || sampler)
        { diagnostic=std::string("unsupported-projector-shadow-sampler-binding:")+field.name; return false; }
    int min=0,mag=0,u=0,v=0,base=0,mode=0,function=0,width=0,height=0,format=0;
    int swizzle[4]={};
    const auto integer=[&](std::uint32_t name,int& value) { api.glGetTexParameteriv(0x0de1,name,&value); };
    integer(0x2801,min); integer(0x2800,mag); integer(0x2802,u); integer(0x2803,v);
    integer(0x813c,base); integer(0x884c,mode); integer(0x884d,function);
    api.glGetTexParameteriv(0x0de1,0x8e46,swizzle);
    api.glGetTexLevelParameteriv(0x0de1,0,0x1000,&width);
    api.glGetTexLevelParameteriv(0x0de1,0,0x1001,&height);
    api.glGetTexLevelParameteriv(0x0de1,0,0x1003,&format);
    float bias=0,minLod=0,maxLod=0,anisotropy=1;
    api.glGetTexParameterfv(0x0de1,0x8501,&bias);
    api.glGetTexParameterfv(0x0de1,0x813a,&minLod); api.glGetTexParameterfv(0x0de1,0x813b,&maxLod);
    if(hasAnisotropy) api.glGetTexParameterfv(0x0de1,0x84fe,&anisotropy);
    const int expectedSwizzle[4]={0x1903,0x1904,0x1905,0x1906};
    const auto error=api.glGetError();
    // Fixed D24 comparison clamps the reference to [0,1]. Do not silently
    // admit floating-depth comparisons with different reference semantics.
    const char* failed=error?"query":min!=0x2601 || mag!=0x2601?"filter":
        u!=0x812f || v!=0x812f?"wrap":base!=0?"base-level":
        mode!=0x884e?"compare-mode":function!=0x0203?"compare-function":
        width!=static_cast<int>(extent.width) || height!=static_cast<int>(extent.height)?"extent":
        format!=0x81a6?"format":
        !std::equal(std::begin(swizzle),std::end(swizzle),std::begin(expectedSwizzle))?"swizzle":
        !std::isfinite(bias) || bias!=0?"lod-bias":
        !std::isfinite(minLod) || minLod>0 || !std::isfinite(maxLod) || maxLod<0?"lod-range":
        !std::isfinite(anisotropy) || anisotropy!=1?"anisotropy":nullptr;
    if(failed) {
        diagnostic=std::string("unsupported-projector-shadow-sampler:")+field.name+
            ":predicate="+failed+":texture="+std::to_string(texture)+":unit="+std::to_string(unit)+
            ":format="+std::to_string(format)+":min="+std::to_string(min)+":mag="+std::to_string(mag)+
            ":wrap="+std::to_string(u)+","+std::to_string(v)+":base="+std::to_string(base)+
            ":compare="+std::to_string(mode)+","+std::to_string(function)+
            ":extent="+std::to_string(width)+"x"+std::to_string(height)+
            ":expected="+std::to_string(extent.width)+"x"+std::to_string(extent.height)+
            ":bias="+std::to_string(bias)+":lod="+std::to_string(minLod)+","+std::to_string(maxLod)+
            ":aniso="+std::to_string(anisotropy)+":glError="+std::to_string(error);
        return false;
    }
    return true;
}
}

// Call after the actual main-view sun/AO draw while its linked program and raw
// effective state are still bound. Root supplies the selected native caster
// slots and allocated raw-target precision; neither is inferred from pixels.
// Blur phases are captured separately through captureAmbientOcclusionBlur.
template<class Api>
bool captureProjectorShadowParameters(Api& api,std::uint32_t program,
    const GrassIdentity& identity,Extent extent,const std::array<bool,2>& activeSlots,
    bool lightMapHdr,ProjectorShadowParameters& output,std::string& diagnostic,
    bool hasClipControl=false,bool hasAnisotropy=false)
{
    output={}; diagnostic.clear();
    if(!identity.valid() || identity.frame==invalidCompletion || !extent.valid())
        { diagnostic="invalid-projector-shadow-frame"; return false; }
    ProjectorShadowParameters candidate;
    candidate.identity=identity; candidate.extent=extent; candidate.activeSlots=activeSlots;
    candidate.enabled=activeSlots[0] || activeSlots[1]; candidate.lightMapHdr=lightMapHdr;
    if(!candidate.enabled) {
        if(!candidate.validReceiver()) { diagnostic="invalid-disabled-projector-shadow-input"; return false; }
        output=candidate; return true;
    }
    using namespace ambient_occlusion_capture_detail;
    if(!boundary(api,program,identity.frame,extent,diagnostic,hasClipControl)) return false;
    Uniform fields[]={{"shadow_matrix[0]",0x8b5c,6},{"shadow_clip",0x8b52},
        {"spot_shadow_bias",0x1406},{"spot_shadow_offset",0x1406},{"proj_shadow_res",0x8b50},
        {"screen_res",0x8b50},{"inv_proj",0x8b5c},{"cube_snapshot",0x1404},
        {"rtx_replace_shadows",0x1404},{"rtx_shadow_penumbra",0x1406},
        {"depthMap",0x8b5e},{"normalMap",0x8b5e}};
    if(!locations(api,program,fields,12,diagnostic)) return false;
    Uniform maps[]={{"shadowMap4",0x8b62},{"shadowMap5",0x8b62}};
    for(unsigned slot=0;slot<2;++slot)
        if(activeSlots[slot] && !locations(api,program,&maps[slot],1,diagnostic)) return false;
    int cube=-1,replace=-1;
    api.glGetUniformiv(program,fields[7].location,&cube);
    api.glGetUniformiv(program,fields[8].location,&replace);
    if(api.glGetError()!=0 || cube!=0 || (replace!=0 && replace!=1))
        { diagnostic="unsupported-projector-shadow-cube-or-replace-mode"; return false; }
    candidate.replaceShadows=replace==1;
    std::array<float,2> resolution{},screen{};
    std::array<float,16> inverse{};
    if(!floats(api,program,fields[1],candidate.clip.data(),diagnostic) ||
       !floats(api,program,fields[2],&candidate.bias,diagnostic) ||
       !floats(api,program,fields[3],&candidate.offset,diagnostic) ||
       !floats(api,program,fields[4],resolution.data(),diagnostic) ||
       !floats(api,program,fields[5],screen.data(),diagnostic) ||
       !floats(api,program,fields[6],inverse.data(),diagnostic) ||
       !floats(api,program,fields[9],&candidate.penumbra,diagnostic)) return false;
    if(screen!=std::array<float,2>{{float(extent.width),float(extent.height)}})
        { diagnostic="projector-shadow-screen-resolution"; return false; }
    for(float value:resolution) if(!std::isfinite(value) || value<1 || value>16384 || value!=std::floor(value))
        { diagnostic="projector-shadow-map-resolution"; return false; }
    const Extent mapExtent{static_cast<std::uint32_t>(resolution[0]),static_cast<std::uint32_t>(resolution[1])};
    candidate.cascadeExtent={{mapExtent,mapExtent}};
    candidate.inverseProjection=nativeInverse(inverse);
    const char* matrixNames[] = {"shadow_matrix[4]","shadow_matrix[5]"};
    for(unsigned slot=0;slot<2;++slot) if(activeSlots[slot]) {
        Uniform matrix=fields[0]; matrix.name=matrixNames[slot];
        matrix.location=api.glGetUniformLocation(program,matrix.name);
        if(api.glGetError()!=0 || matrix.location<0)
            { diagnostic=std::string("projector-shadow-matrix-location:")+matrix.name; return false; }
        std::array<float,16> gl{};
        // GetUniformfv reads one array element. Full MAT4[6] metadata was
        // validated above before any fixed-size matrix payload read.
        if(!floats(api,program,matrix,gl.data(),diagnostic)) return false;
        for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
            candidate.eyeToShadow[slot][row*4+column]=gl[column*4+row];
    }
    if(!candidate.validReceiver())
        { diagnostic="projector-shadow-invalid-effective-uniforms"; return false; }
    if(!sampler(api,program,fields[10],extent,false,nullptr,diagnostic,hasAnisotropy,
        &candidate.depthWrapU,&candidate.depthWrapV,&candidate.depthLinear) ||
       !sampler(api,program,fields[11],extent,false,nullptr,diagnostic,hasAnisotropy)) return false;
    for(unsigned slot=0;slot<2;++slot)
        if(activeSlots[slot] && !projector_shadow_capture_detail::comparisonSampler(
            api,program,maps[slot],mapExtent,diagnostic,hasAnisotropy)) return false;
    if(api.glGetError()!=0) { diagnostic="projector-shadow-restored-texture-unit"; return false; }
    output=candidate; return true;
}
}
