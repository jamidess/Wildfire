// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water.h"
#include "firedodo_native_tree.h"
#include "firedodo_native_water_source_camera.h"
#include <array>
#include <string>

namespace firedodo_native
{
// Read the linked above-water program's consumed geometry/optics uniforms.
// The seed contains values just submitted by the draw pool, including fields
// optimized out of class3. No scene, mask, depth or probe pixels are queried.
template<class Api>
bool captureReflectionProbeWaterDrawState(Api& api,std::uint32_t program,
    WaterParameters& parameters,WaterDrawMatrices& matrices,std::string& diagnostic,bool spatialDefault=false)
{
    diagnostic.clear(); matrices={};
    if(!program || parameters.underwater || !parameters.productionOptics ||
        !parameters.productionLighting || !parameters.productionProbeSelection ||
        (spatialDefault?(parameters.productionProbeLevel<1 || parameters.productionProbeLevel>3):
            parameters.productionProbeLevel!=0) || api.glGetError()!=0)
        { diagnostic="default-source-water-draw-entry"; return false; }
    int current=0,linked=0;
    api.glGetIntegerv(0x8b8d,&current); api.glGetProgramiv(program,0x8b82,&linked);
    if(api.glGetError()!=0 || current<=0 || static_cast<std::uint32_t>(current)!=program || !linked)
        { diagnostic="default-source-water-current-linked-program"; return false; }
    constexpr unsigned count=17;
    const char* names[count]={"modelview_projection_matrix","modelview_matrix","normal_matrix","env_mat",
        "eyeVec","waveDir1","waveDir2","time","lightDir","specular","normScale",
        "fresnelScale","fresnelOffset","blurMultiplier","refScale","blend_factor","use_pbr_water_fresnel"};
    const std::uint32_t types[count]={0x8b5c,0x8b5c,0x8b5b,0x8b5b,0x8b51,0x8b50,0x8b50,
        0x1406,0x8b51,0x8b51,0x8b51,0x1406,0x1406,0x1406,0x1406,0x1406,0x1404};
    std::array<std::uint32_t,count> indices{};
    std::array<int,count> actualTypes{},sizes{},locations{};
    api.glGetUniformIndices(program,count,names,indices.data());
    if(api.glGetError()!=0) { diagnostic="default-source-water-uniform-indices"; return false; }
    for(unsigned i=0;i<count;++i) if(indices[i]==0xffffffffu)
        { diagnostic=std::string("default-source-water-inactive:")+names[i]; return false; }
    api.glGetActiveUniformsiv(program,count,indices.data(),0x8a37,actualTypes.data());
    api.glGetActiveUniformsiv(program,count,indices.data(),0x8a38,sizes.data());
    if(api.glGetError()!=0) { diagnostic="default-source-water-uniform-metadata"; return false; }
    for(unsigned i=0;i<count;++i)
    {
        if(sizes[i]!=1 || actualTypes[i]!=static_cast<int>(types[i]))
            { diagnostic=std::string("default-source-water-uniform-type:")+names[i]; return false; }
        locations[i]=api.glGetUniformLocation(program,names[i]);
        if(api.glGetError()!=0 || locations[i]<0)
            { diagnostic=std::string("default-source-water-uniform-location:")+names[i]; return false; }
    }
    auto candidate=parameters;
    std::array<float,16> clip{},modelView{};
    std::array<float,9> normal{},environment{};
    float* outputs[count-1]={clip.data(),modelView.data(),normal.data(),environment.data(),candidate.eye.data(),
        candidate.waveDirection1.data(),candidate.waveDirection2.data(),&candidate.phaseTime,candidate.lightDirection.data(),
        candidate.specular.data(),candidate.normalScale.data(),&candidate.fresnelScale,&candidate.fresnelOffset,
        &candidate.blurMultiplier,&candidate.refScale,&candidate.blendFactor};
    for(unsigned i=0;i<count-1;++i)
    {
        api.glGetUniformfv(program,locations[i],outputs[i]);
        if(api.glGetError()!=0) { diagnostic=std::string("default-source-water-uniform-query:")+names[i]; return false; }
    }
    int fresnel=0; api.glGetUniformiv(program,locations[count-1],&fresnel);
    if(api.glGetError()!=0 || (fresnel!=0 && fresnel!=1))
        { diagnostic="default-source-water-fresnel-permutation"; return false; }
    candidate.pbrFresnel=fresnel!=0;
    for(unsigned row=0;row<3;++row) for(unsigned col=0;col<3;++col)
        candidate.environmentTransform[row*3+col]=environment[col*3+row];
    WaterDrawMatrices transformed;
    transformed.modelViewProjection=treeClipFromOpenGL(clip);
    transformed.glModelViewProjection=treeMatrixFromOpenGL(clip); transformed.glClipCaptured=true;
    transformed.modelView=treeMatrixFromOpenGL(modelView); transformed.normalTransform=treeNormalFromOpenGL(normal);
    if(!candidate.valid() || !transformed.valid())
        { diagnostic="default-source-water-invalid-effective-inputs"; return false; }
    parameters=std::move(candidate); matrices=std::move(transformed); return true;
}

// Transparent class3 water consumes inv_proj in getPositionWithNDC. Its
// projection_matrix is used only by directional/contact-shadow helpers and
// can disappear when HAS_SUN_SHADOW is absent. That proven permutation alone
// permits retaining the actual CPU projection instead of querying an inactive
// uniform. The consumed inverse is always read from the linked program.
template<class Api>
bool captureReflectionProbeWaterCamera(Api& api,std::uint32_t program,Id frame,Id revision,
    const std::array<float,16>& actualProjectionGL,bool projectionMayBeInactive,
    WaterSourceCamera& output,std::string& diagnostic)
{
    output={};diagnostic.clear();
    if(!program || !frame || !revision || api.glGetError()!=0)
        {diagnostic="default-source-water-camera-entry";return false;}
    int current=0,linked=0;api.glGetIntegerv(0x8b8d,&current);api.glGetProgramiv(program,0x8b82,&linked);
    if(api.glGetError()!=0 || current<=0 || static_cast<std::uint32_t>(current)!=program || !linked)
        {diagnostic="default-source-water-camera-current-program";return false;}
    std::array<float,16> projection{},inverse{};
    const char* names[2]={"projection_matrix","inv_proj"};
    for(unsigned item=0;item<2;++item)
    {
        const int location=api.glGetUniformLocation(program,names[item]);
        if(api.glGetError()!=0){diagnostic="default-source-water-camera-location-query";return false;}
        if(location<0)
        {
            if(item!=0 || !projectionMayBeInactive)
                {diagnostic=std::string("default-source-water-camera-inactive:")+names[item];return false;}
            projection=treeMatrixFromOpenGL(actualProjectionGL);continue;
        }
        std::uint32_t index=0xffffffffu;int type=0,size=0;
        api.glGetUniformIndices(program,1,&names[item],&index);
        if(api.glGetError()!=0 || index==0xffffffffu)
            {diagnostic="default-source-water-camera-uniform-index";return false;}
        api.glGetActiveUniformsiv(program,1,&index,0x8a37,&type);
        api.glGetActiveUniformsiv(program,1,&index,0x8a38,&size);
        if(api.glGetError()!=0 || type!=0x8b5c || size!=1)
            {diagnostic="default-source-water-camera-uniform-type";return false;}
        std::array<float,16> original{};api.glGetUniformfv(program,location,original.data());
        if(api.glGetError()!=0){diagnostic="default-source-water-camera-uniform-query";return false;}
        (item?inverse:projection)=treeMatrixFromOpenGL(original);
    }
    WaterSourceCamera candidate;
    if(!candidate.capture(frame,revision,projection,inverse) || !candidate.matchesProjectionGL(actualProjectionGL))
        {diagnostic="default-source-water-camera-invalid-or-stale";return false;}
    output=std::move(candidate);return true;
}
}
