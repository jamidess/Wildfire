// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_haze.h"
#include "firedodo_native_tree.h"
#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

namespace firedodo_native
{
// Observe the actual waterHazeV/F program, not the optical water program.
// The only temporary GL change is the raw active texture unit, restored on
// every return; no texture pixels, framebuffers or GPU buffers are read.
template<class Api>
bool captureWaterHazeDrawState(Api& api,std::uint32_t program,Extent extent,
    std::uint32_t depthTexture,std::uint32_t exclusionTexture,
    WaterHazeParameters& parameters,WaterHazeDrawState& draw,std::string& diagnostic,
    bool hasClipControl=false,bool hasAnisotropy=false,Extent depthExtent={},Extent exclusionExtent={})
{
    parameters={}; draw={}; diagnostic.clear();
    if(!program || !extent.valid() || !depthTexture || !exclusionTexture ||
       !api.glGetProgramiv || !api.glGetActiveUniform || !api.glGetUniformLocation ||
       !api.glGetUniformfv || !api.glGetUniformiv || !api.glGetIntegerv || !api.glGetBooleanv ||
       !api.glGetDoublev || !api.glIsEnabled || !api.glGetError || !api.glActiveTexture ||
       !api.glGetTexParameteriv || !api.glGetTexParameterfv || !api.glGetTexLevelParameteriv)
        { diagnostic="missing-water-haze-state-entry-point"; return false; }
    const auto integer=[&](std::uint32_t field) { int value=0; api.glGetIntegerv(field,&value); return value; };
    if(integer(0x8b8d)!=static_cast<int>(program)) { diagnostic="water-haze-current-program"; return false; }
    int linked=0,count=0,capacity=0;
    api.glGetProgramiv(program,0x8b82,&linked); api.glGetProgramiv(program,0x8b86,&count);
    api.glGetProgramiv(program,0x8b87,&capacity);
    if(api.glGetError()!=0 || !linked || count<=0 || count>4096 || capacity<=0 || capacity>4096)
        { diagnostic="water-haze-program-metadata"; return false; }
    struct Uniform { std::string name; int size=0; std::uint32_t type=0; };
    std::vector<Uniform> uniforms;
    try
    {
        std::vector<char> name(static_cast<std::size_t>(capacity)); uniforms.reserve(static_cast<std::size_t>(count));
        for(int index=0;index<count;++index)
        {
            int length=0,size=0; std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(index),capacity,&length,&size,&type,name.data());
            if(api.glGetError()!=0 || length<0 || length>=capacity)
                { diagnostic="water-haze-uniform-metadata"; return false; }
            uniforms.push_back({std::string(name.data(),static_cast<std::size_t>(length)),size,type});
        }
    }
    catch(...) { diagnostic="water-haze-metadata-allocation"; return false; }
    const auto location=[&](const char* name,std::uint32_t type) {
        const auto found=std::find_if(uniforms.begin(),uniforms.end(),[&](const Uniform& value) { return value.name==name; });
        if(found==uniforms.end() || found->size!=1 || found->type!=type ||
            std::count_if(uniforms.begin(),uniforms.end(),[&](const Uniform& value) { return value.name==name; })!=1)
        { diagnostic=std::string("water-haze-uniform-type:")+name; return -1; }
        const int value=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0 || value<0) { diagnostic=std::string("water-haze-uniform-location:")+name; return -1; }
        return value;
    };
    const auto read=[&](const char* name,std::uint32_t type,float* output) {
        const int field=location(name,type); if(field<0) return false;
        api.glGetUniformfv(program,field,output);
        if(api.glGetError()!=0) { diagnostic=std::string("water-haze-uniform-query:")+name; return false; }
        return true;
    };
    WaterHazeParameters candidate; candidate.enabled=true; WaterHazeDrawState raster;
    std::array<float,16> inverse{},clip{};
    const int above=location("above_water",0x1404); if(above<0) return false;
    api.glGetUniformiv(program,above,&candidate.aboveWater);
    if(api.glGetError()!=0) { diagnostic="water-haze-uniform-query:above_water"; return false; }
    if(!read("inv_proj",0x8b5c,inverse.data()) || !read("waterPlane",0x8b52,candidate.waterPlane.data()) ||
       !read("waterFogColor",0x8b52,candidate.fogColor.data()) ||
       !read("waterFogDensity",0x1406,&candidate.density) || !read("waterFogKS",0x1406,&candidate.ks) ||
       !read("modelview_projection_matrix",0x8b5c,clip.data())) return false;
    candidate.inverseProjection=treeMatrixFromOpenGL(inverse); raster.mvp=treeClipFromOpenGL(clip);

    if(!api.glIsEnabled(0x0be2) || integer(0x80c9)!=1 || integer(0x80c8)!=0x0302 ||
       integer(0x80cb)!=0 || integer(0x80ca)!=0x0302 || integer(0x8009)!=0x8006 || integer(0x883d)!=0x8006)
        { diagnostic="unsupported-water-haze-blend"; return false; }
    unsigned char depthWrite=0,colorMask[4]={};
    api.glGetBooleanv(0x0b72,&depthWrite); api.glGetBooleanv(0x0c23,colorMask);
    if(depthWrite || std::any_of(std::begin(colorMask),std::end(colorMask),[](unsigned char value) { return !value; }) ||
       (candidate.aboveWater>0 && (!api.glIsEnabled(0x0b71) || integer(0x0b74)!=0x0203)) ||
       (candidate.aboveWater<0 && api.glIsEnabled(0x0b71)))
        { diagnostic="unsupported-water-haze-depth-or-write-mask"; return false; }
    if(api.glIsEnabled(0x0b90) || api.glIsEnabled(0x8037) || api.glIsEnabled(0x8c89) ||
       api.glIsEnabled(0x0bf2) || api.glIsEnabled(0x809e) || api.glIsEnabled(0x80a0) ||
       api.glIsEnabled(0x8e51) || api.glIsEnabled(0x8f9d) || api.glIsEnabled(0x8d69))
        { diagnostic="unsupported-water-haze-fragment-state"; return false; }
    for(unsigned plane=0;plane<8;++plane) if(api.glIsEnabled(0x3000+plane))
        { diagnostic="unsupported-water-haze-user-clip-distance"; return false; }
    int viewport[4]={},polygon[2]={}; api.glGetIntegerv(0x0ba2,viewport); api.glGetIntegerv(0x0b40,polygon);
    if(integer(0x9126)&1) polygon[1]=polygon[0];
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02) { diagnostic="unsupported-water-haze-polygon-mode"; return false; }
    if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]!=static_cast<int>(extent.width) || viewport[3]!=static_cast<int>(extent.height))
        { diagnostic="unsupported-water-haze-viewport"; return false; }
    if(api.glIsEnabled(0x0c11))
    {
        int box[4]={}; api.glGetIntegerv(0x0c10,box);
        if(box[0]>0 || box[1]>0 || std::int64_t(box[0])+box[2]<extent.width || std::int64_t(box[1])+box[3]<extent.height)
            { diagnostic="unsupported-water-haze-scissor"; return false; }
    }
    double range[2]={}; api.glGetDoublev(0x0b70,range);
    if(range[0]!=0 || range[1]!=1 || (hasClipControl &&
       (integer(0x935c)!=0x8ca1 || integer(0x935d)!=0x935e)))
        { diagnostic="unsupported-water-haze-depth-range-or-clip-control"; return false; }
    raster.cullEnabled=api.glIsEnabled(0x0b44)!=0; raster.depthClamp=api.glIsEnabled(0x864f)!=0;
    raster.cullFace=static_cast<std::uint32_t>(integer(0x0b45)); raster.frontFace=static_cast<std::uint32_t>(integer(0x0b46));
    if(candidate.aboveWater>0 && raster.cullEnabled) { diagnostic="unsupported-water-haze-above-water-cull"; return false; }

    const int active=integer(0x84e0),units=integer(0x8b4d);
    if(active<0x84c0 || units<=0 || active-0x84c0>=units) { diagnostic="water-haze-active-texture-unit"; return false; }
    struct Restore { Api& api; int active; ~Restore() { api.glActiveTexture(static_cast<std::uint32_t>(active)); } } restore{api,active};
    if(!depthExtent.valid())depthExtent=extent;
    if(!exclusionExtent.valid())exclusionExtent=extent;
    const Extent samplerExtents[]{depthExtent,exclusionExtent};
    const char* names[]={"depthMap","exclusionTex"}; const std::uint32_t textures[]={depthTexture,exclusionTexture};
    WaterSceneSampler* samplers[]={&candidate.depthSampler,&candidate.exclusionSampler};
    for(unsigned index=0;index<2;++index)
    {
        const int field=location(names[index],0x8b5e); if(field<0) return false;
        int unit=-1; api.glGetUniformiv(program,field,&unit);
        if(api.glGetError()!=0 || unit<0 || unit>=units) { diagnostic=std::string("water-haze-sampler-unit:")+names[index]; return false; }
        api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
        if(integer(0x8069)!=static_cast<int>(textures[index]) || integer(0x8919)!=0)
            { diagnostic=std::string("water-haze-sampler-binding:")+names[index]; return false; }
        int min=0,mag=0,s=0,t=0,base=0,compare=0,width=0,height=0,swizzle=0;
        const auto query=[&](std::uint32_t name,int& value) { api.glGetTexParameteriv(0x0de1,name,&value); };
        query(0x2801,min); query(0x2800,mag); query(0x2802,s); query(0x2803,t);
        query(0x813c,base); query(0x884c,compare); query(0x8e42,swizzle);
        api.glGetTexLevelParameteriv(0x0de1,0,0x1000,&width); api.glGetTexLevelParameteriv(0x0de1,0,0x1001,&height);
        float anisotropy=1; if(hasAnisotropy) api.glGetTexParameterfv(0x0de1,0x84fe,&anisotropy);
        if(api.glGetError()!=0 || width!=static_cast<int>(samplerExtents[index].width) || height!=static_cast<int>(samplerExtents[index].height) ||
           swizzle!=0x1903 || !waterSceneSamplerFromGL(min,mag,s,t,base,compare,anisotropy,*samplers[index]))
            { diagnostic=std::string("unsupported-water-haze-sampler:")+names[index]; return false; }
    }
    if(api.glGetError()!=0) { diagnostic="water-haze-state-query"; return false; }
    if(!candidate.valid() || !raster.valid(candidate.aboveWater>0)) { diagnostic="unsupported-water-haze-draw-state"; return false; }
    parameters=std::move(candidate); draw=std::move(raster); return true;
}
}
