// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water.h"
#include "firedodo_native_tree.h"
#include "firedodo_gl_water_scene_sampling.h"
#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace firedodo_native
{
// Validate the only two linked render-target samplers used by underWaterF.
// Depth is explicitly unused, rather than assigning an inactive uniform to an
// arbitrary texture unit or importing an OpenGL scene image.
template<class Api>
bool captureWaterUnderwaterSceneSampling(Api& api,std::uint32_t program,
    const std::array<std::uint32_t,3>& textures,WaterSceneSampling& output,std::string& diagnostic)
{
    output={}; diagnostic.clear();
    if(!program || !textures[0] || !textures[2] || !api.glGetProgramiv ||
       !api.glGetUniformIndices || !api.glGetActiveUniformsiv)
        { diagnostic="missing-underwater-sampler-entry-point"; return false; }
    if(api.glGetError()!=0) { diagnostic="underwater-sampler-preexisting-gl-error"; return false; }
    int linked=0; api.glGetProgramiv(program,0x8b82,&linked);
    if(api.glGetError()!=0 || !linked) { diagnostic="underwater-sampler-unlinked-program"; return false; }
    const char* names[2]={"screenTex","exclusionTex"};
    std::uint32_t indices[2]={}; int types[2]={},sizes[2]={};
    api.glGetUniformIndices(program,2,names,indices);
    if(api.glGetError()!=0 || indices[0]==0xffffffffu || indices[1]==0xffffffffu)
        { diagnostic="underwater-sampler-inactive-uniform"; return false; }
    api.glGetActiveUniformsiv(program,2,indices,0x8a37,types);
    api.glGetActiveUniformsiv(program,2,indices,0x8a38,sizes);
    if(api.glGetError()!=0 || types[0]!=0x8b5e || types[1]!=0x8b5e || sizes[0]!=1 || sizes[1]!=1)
        { diagnostic="underwater-sampler-uniform-type"; return false; }
    return captureWaterSceneSampling(api,program,textures,output,diagnostic,true);
}

// Observe the actual linked waterV/underWaterF inputs. The unused above-water
// normal matrix, second normal map, depth sampler and lighting are not queried.
// No GL bindings, uniforms, textures or buffer data are modified/read back.
template<class Api>
bool captureWaterUnderwaterDrawState(Api& api,std::uint32_t program,
    WaterParameters& parameters,WaterDrawMatrices& matrices,std::string& diagnostic)
{
    WaterParameters candidate=parameters;
    parameters={}; matrices={}; diagnostic.clear();
    if(!candidate.underwater || !candidate.productionOptics || candidate.productionLighting ||
       candidate.productionProbeSelection || !program || !api.glGetProgramiv ||
       !api.glGetIntegerv || !api.glGetUniformIndices || !api.glGetActiveUniformsiv ||
       !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetError)
        { diagnostic="missing-or-ineligible-underwater-draw-state"; return false; }
    if(api.glGetError()!=0) { diagnostic="underwater-preexisting-gl-error"; return false; }
    int current=0,linked=0;
    api.glGetIntegerv(0x8b8d,&current); // GL_CURRENT_PROGRAM
    api.glGetProgramiv(program,0x8b82,&linked); // GL_LINK_STATUS
    if(api.glGetError()!=0 || current<=0 || std::uint32_t(current)!=program || !linked)
        { diagnostic="underwater-current-linked-program"; return false; }
    constexpr std::size_t floatCount=11,count=12;
    const char* names[count]={"modelview_projection_matrix","modelview_matrix","waterPlane",
        "waterFogColor","waterFogDensity","waterFogKS","eyeVec","waveDir1","waveDir2","time","refScale","bumpMap"};
    const std::uint32_t types[count]={0x8b5c,0x8b5c,0x8b52,0x8b52,0x1406,0x1406,
        0x8b51,0x8b50,0x8b50,0x1406,0x1406,0x8b5e}; // mat4,vec4,float,vec3,vec2,sampler2D
    std::array<std::uint32_t,count> indices{};
    std::array<int,count> actualTypes{},sizes{},locations{};
    api.glGetUniformIndices(program,static_cast<int>(count),names,indices.data());
    if(api.glGetError()!=0) { diagnostic="underwater-uniform-indices"; return false; }
    for(std::size_t index=0;index<count;++index)
        if(indices[index]==0xffffffffu)
            { diagnostic=std::string("underwater-inactive-uniform:")+names[index]; return false; }
    api.glGetActiveUniformsiv(program,static_cast<int>(count),indices.data(),0x8a37,actualTypes.data()); // TYPE
    api.glGetActiveUniformsiv(program,static_cast<int>(count),indices.data(),0x8a38,sizes.data()); // SIZE
    if(api.glGetError()!=0) { diagnostic="underwater-uniform-metadata"; return false; }
    // Validate every shape before any read into a fixed-size native packet.
    for(std::size_t index=0;index<count;++index)
    {
        if(sizes[index]!=1 || actualTypes[index]!=static_cast<int>(types[index]))
            { diagnostic=std::string("underwater-uniform-type:")+names[index]; return false; }
        locations[index]=api.glGetUniformLocation(program,names[index]);
        if(api.glGetError()!=0 || locations[index]<0)
            { diagnostic=std::string("underwater-uniform-location:")+names[index]; return false; }
    }
    std::array<float,16> clip{},modelView{};
    auto& fog=candidate.underwaterFog;
    float* outputs[floatCount]={clip.data(),modelView.data(),fog.waterPlane.data(),fog.fogColor.data(),
        &fog.density,&fog.ks,candidate.eye.data(),candidate.waveDirection1.data(),
        candidate.waveDirection2.data(),&candidate.phaseTime,&candidate.refScale};
    for(std::size_t index=0;index<floatCount;++index)
    {
        api.glGetUniformfv(program,locations[index],outputs[index]);
        if(api.glGetError()!=0)
            { diagnostic=std::string("underwater-uniform-query:")+names[index]; return false; }
    }
    fog.captured=true; candidate.fogDensity=fog.density;
    WaterDrawMatrices transforms;
    transforms.modelViewProjection=treeClipFromOpenGL(clip);
    transforms.glModelViewProjection=treeMatrixFromOpenGL(clip);
    transforms.glClipCaptured=true;
    transforms.modelView=treeMatrixFromOpenGL(modelView);
    // The normal transform is unused by underWaterF; a neutral identity retains
    // the existing native vertex/root layout without guessing a GL uniform.
    transforms.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    if(!candidate.valid() || !transforms.valid())
        { diagnostic="underwater-invalid-effective-uniforms"; return false; }
    parameters=std::move(candidate); matrices=std::move(transforms); return true;
}
}
