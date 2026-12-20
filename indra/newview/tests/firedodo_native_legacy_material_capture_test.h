// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_legacy_material_capture.h"
#include <functional>
#include <map>

namespace firedodo_native_test
{
struct LegacyCaptureState
{
    struct Uniform { int location=0; std::vector<float> floats; int unit=0; };
    std::map<std::string,Uniform> uniforms;
    std::map<int,std::string> locations;
    std::array<int,16> textures{},samplers{};
    int active=0x84c0+7,maxUnits=16,error=0;
    unsigned normalQueries=0,specularQueries=0;
    std::string failedUniform;
    LegacyCaptureState()
    {
        const auto add=[&](std::string name,int location,std::vector<float> values,int unit=0)
            { locations[location]=name; uniforms[name]={location,std::move(values),unit}; };
        const std::vector<float> matrix{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
        add("modelview_projection_matrix",1,matrix); add("modelview_matrix",3,matrix);
        add("projection_matrix",9,{2,0,0,0,0,3,0,0,0,0,4,0,0,0,5,1});
        add("normal_matrix",5,{1,2,3,4,5,6,7,8,9}); add("texture_matrix0",7,matrix);
        add("specular_color",11,{.3f,.6f,.2f,.7f}); add("env_intensity",13,{.43f});
        add("emissive_brightness",15,{1}); add("minimum_alpha",17,{.49f}); add("mirror_flag",19,{0});
        const std::array<const char*,3> names{{"diffuseMap","bumpMap","specularMap"}};
        const std::array<int,3> units{{3,11,1}};
        for(unsigned role=0;role<3;++role)
        {
            add(names[role],29+static_cast<int>(role)*13,{},units[role]);
            textures[units[role]]=501+static_cast<int>(role)*17; samplers[units[role]]=role==2?31:0;
        }
    }
};
struct LegacyCaptureApi
{
    LegacyCaptureState& s;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<unsigned()> glGetError;
    explicit LegacyCaptureApi(LegacyCaptureState& state):s(state)
    {
        glGetUniformLocation=[&](std::uint32_t program,const char* name)
        {
            require(program==97,"legacy capture uses actual bound program");
            if(std::string(name)=="bumpMap") ++s.normalQueries;
            if(std::string(name)=="specularMap") ++s.specularQueries;
            const auto found=s.uniforms.find(name); return found==s.uniforms.end()?-1:found->second.location;
        };
        glGetUniformfv=[&](std::uint32_t program,int location,float* output)
        {
            require(program==97 && s.locations.count(location)==1,"legacy capture float query location");
            const auto& name=s.locations[location]; const auto& uniform=s.uniforms.at(name);
            require(!uniform.floats.empty(),"legacy capture float query type");
            std::copy(uniform.floats.begin(),uniform.floats.end(),output);
            if(name==s.failedUniform) s.error=0x502;
        };
        glGetUniformiv=[&](std::uint32_t program,int location,int* output)
        {
            require(program==97 && s.locations.count(location)==1,"legacy capture integer sampler query");
            const auto& uniform=s.uniforms.at(s.locations[location]); require(uniform.floats.empty(),"legacy sampler query type");
            *output=uniform.unit;
        };
        glGetIntegerv=[&](std::uint32_t name,int* output)
        {
            if(name==0x84e0) *output=s.active;
            else if(name==0x8b4d) *output=s.maxUnits;
            else
            {
                const auto unit=static_cast<unsigned>(s.active-0x84c0); require(unit<s.textures.size(),"legacy texture unit range");
                if(name==0x8069) *output=s.textures[unit];
                else { require(name==0x8919,"legacy effective sampler binding query"); *output=s.samplers[unit]; }
            }
        };
        glActiveTexture=[&](std::uint32_t active) { s.active=static_cast<int>(active); };
        glGetError=[&]() { const auto error=s.error; s.error=0; return static_cast<unsigned>(error); };
    }
};
inline void runLegacyMaterialDrawCapture()
{
    LegacyCaptureState state; LegacyCaptureApi api(state); LegacyMaterialMaterial material; GrassDrawMatrices matrices;
    std::array<float,16> animation{}; std::array<std::uint32_t,3> textures{},samplers{}; std::string diagnostic;
    const auto capture=[&](bool skinned=false,bool normal=true,bool specular=true,LegacyMaterialAlphaMode mode=LegacyMaterialAlphaMode::AlphaMask)
        { return captureLegacyMaterialDrawState(api,97,skinned,normal,specular,mode,material,matrices,animation,textures,samplers,diagnostic); };
    const auto active=state.active;
    require(capture() && state.active==active && diagnostic.empty(),"legacy capture restores actual original texture unit");
    require(textures==std::array<std::uint32_t,3>{{501,518,535}} && samplers==std::array<std::uint32_t,3>{{0,0,31}},
        "legacy capture resolves shuffled actual sampler units and effective object bindings");
    require(material.specularColor==std::array<float,4>{{.3f,.6f,.2f,.7f}} && material.envIntensity==.43f &&
        material.emissiveBrightness==1 && material.minimumAlpha==.49f && material.hasNormalMap && material.hasSpecularMap,
        "legacy capture owns actual shader factors and active role permutation");
    require(animation==std::array<float,16>{{1,5,9,13,2,6,10,14,3,7,11,15,4,8,12,16}} &&
        matrices.modelView==animation && matrices.normalTransform==std::array<float,12>{{1,4,7,0,2,5,8,0,3,6,9,0}} &&
        matrices.modelViewProjection[8]==3.5f && matrices.modelViewProjection[11]==15.5f,
        "legacy capture independently transposes actual GL columns and converts clip-depth row");
    state=LegacyCaptureState(); state.uniforms.erase("normal_matrix"); state.uniforms.erase("modelview_projection_matrix");
    require(capture(true) && matrices.modelViewProjection==std::array<float,16>{{2,0,0,0,0,3,0,0,0,0,2,3,0,0,0,1}} &&
        matrices.normalTransform==std::array<float,12>{} && matrices.skin.joints.empty(),
        "legacy rigged capture uses actual projection and defers palette ownership to caller");
    state.uniforms.erase("projection_matrix"); require(!capture(true) && diagnostic=="missing-uniform:projection_matrix",
        "legacy rigged capture refuses guessed static transform");
    state=LegacyCaptureState(); state.uniforms.erase("bumpMap"); state.uniforms.erase("specularMap"); state.uniforms.erase("minimum_alpha");
    require(capture(false,false,false,LegacyMaterialAlphaMode::Opaque) && state.normalQueries==0 && state.specularQueries==0 &&
        textures[1]==0 && textures[2]==0 && state.active==active,
        "legacy absent optimized-out role samplers and opaque cutoff are never queried");
    state=LegacyCaptureState(); state.textures[1]=0;
    require(!capture() && diagnostic=="effective-binding:specularMap" && state.active==active,"legacy failed late binding restores texture unit");
    state=LegacyCaptureState(); state.uniforms["bumpMap"].unit=16;
    require(!capture() && diagnostic=="sampler-unit:bumpMap" && state.active==active,"legacy out-of-range actual unit restores texture state");
    state=LegacyCaptureState(); state.uniforms["mirror_flag"].floats[0]=1;
    require(!capture() && diagnostic=="unsupported-mirror-clip" && state.active==active,"legacy mirror clipping is explicitly refused");
    state=LegacyCaptureState(); state.uniforms.erase("mirror_flag"); require(capture(),"legacy absent optimized-out mirror flag allowed");
    state=LegacyCaptureState(); state.failedUniform="env_intensity";
    require(!capture() && diagnostic=="uniform-query:env_intensity" && state.active==active,"legacy uniform error preserves GL state");
    state=LegacyCaptureState(); state.uniforms["normal_matrix"].floats[0]=std::numeric_limits<float>::quiet_NaN();
    require(!capture() && diagnostic=="nonfinite-draw-matrix" && state.active==active,"legacy nonfinite actual transform rejected");
    auto getError=api.glGetError; api.glGetError={};
    require(!capture() && diagnostic=="missing-state-entry-point","legacy null required API callback rejected safely"); api.glGetError=getError;
    require(!captureLegacyMaterialDrawState(api,0,false,true,true,LegacyMaterialAlphaMode::Opaque,material,matrices,
        animation,textures,samplers,diagnostic) && diagnostic=="missing-program","legacy no bound program rejected");
    std::cout<<"[PASS] Legacy material capture: actual uniforms, projection/static matrix split, independent column/clip conversion, shuffled sampler units, unused roles, mirror refusal, null callbacks and active-unit restoration"<<std::endl;
}
}
