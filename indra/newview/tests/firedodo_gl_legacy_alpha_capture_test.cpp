// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include <cstdlib>
#include <iostream>
#include <functional>
#include <map>
#include <limits>
#include <cmath>
#include <cstring>

static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "../firedodo_gl_legacy_alpha_capture.h"
using namespace firedodo_native;
#include "firedodo_native_legacy_material_capture_test.h"

namespace
{
using namespace firedodo_native;
using namespace firedodo_native_test;
struct ForwardState:LegacyCaptureState
{
    bool depthTest=true,blend=true,cull=true,stencil=false,writeDepth=true,poisonCoreTail=true;
    std::uint32_t depthFunction=0x203,srcRgb=0x302,dstRgb=0x303,srcAlpha=0,dstAlpha=0x303;
    std::uint32_t equationRgb=0x8006,equationAlpha=0x8006,cullMode=0x405,frontFace=0x901,profile=1;
    std::array<int,2> polygon{{0x1b02,0x1b02}};
    std::array<unsigned char,4> colorMask{{1,1,1,1}};
    std::uint32_t failedInteger=0;
    unsigned minimumQueries=0,normalMatrixQueries=0,mvpQueries=0;
    ForwardState()
    {
        locations[71]="waterPlane"; uniforms["waterPlane"]={71,{.2f,.3f,.4f,-5},0};
        locations[73]="waterSign"; uniforms["waterSign"]={73,{-1},0};
    }
};
struct ForwardApi:LegacyCaptureApi
{
    ForwardState& forward;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    explicit ForwardApi(ForwardState& state):LegacyCaptureApi(state),forward(state)
    {
        const auto inheritedLocation=glGetUniformLocation;
        glGetUniformLocation=[this,inheritedLocation](std::uint32_t program,const char* name)
        {
            const std::string uniform(name);
            forward.minimumQueries+=uniform=="minimum_alpha";
            forward.normalMatrixQueries+=uniform=="normal_matrix";
            forward.mvpQueries+=uniform=="modelview_projection_matrix";
            return inheritedLocation(program,name);
        };
        const auto inheritedInteger=glGetIntegerv;
        glGetIntegerv=[this,inheritedInteger](std::uint32_t name,int* output)
        {
            if(name==forward.failedInteger) forward.error=0x502;
            switch(name)
            {
            case 0xb74:*output=static_cast<int>(forward.depthFunction); break;
            case 0x80c9:*output=static_cast<int>(forward.srcRgb); break;
            case 0x80c8:*output=static_cast<int>(forward.dstRgb); break;
            case 0x80cb:*output=static_cast<int>(forward.srcAlpha); break;
            case 0x80ca:*output=static_cast<int>(forward.dstAlpha); break;
            case 0x8009:*output=static_cast<int>(forward.equationRgb); break;
            case 0x883d:*output=static_cast<int>(forward.equationAlpha); break;
            case 0xb45:*output=static_cast<int>(forward.cullMode); break;
            case 0xb46:*output=static_cast<int>(forward.frontFace); break;
            case 0x9126:*output=static_cast<int>(forward.profile); break;
            case 0xb40:
                output[0]=forward.polygon[0];
                if(forward.profile&1u) { if(forward.poisonCoreTail) output[1]=0xdead; }
                else output[1]=forward.polygon[1];
                break;
            default:inheritedInteger(name,output); break;
            }
        };
        glGetBooleanv=[this](std::uint32_t name,unsigned char* output)
        {
            if(name==0xb72) *output=forward.writeDepth?1:0;
            else
            {
                require(name==0xc23,"legacy forward actual boolean raster query");
                std::copy(forward.colorMask.begin(),forward.colorMask.end(),output);
            }
        };
        glIsEnabled=[this](std::uint32_t name)->unsigned char
        {
            switch(name)
            {
            case 0xb71:return forward.depthTest?1:0;
            case 0xbe2:return forward.blend?1:0;
            case 0xb44:return forward.cull?1:0;
            case 0xb90:return forward.stencil?1:0;
            default:require(false,"legacy forward actual enabled raster query"); return 0;
            }
        };
    }
};
void captureCases()
{
    ForwardState input; ForwardApi api(input); LegacyAlphaMaterial material;
    AlphaBlendDrawState draw; GrassDrawMatrices matrices;
    std::array<float,16> animation{}; std::array<std::uint32_t,3> textures{},samplers{};
    std::string diagnostic;
    const auto capture=[&](bool skinned=false,bool normal=true,bool specular=true,bool allowRGBOnly=false)
    {
        return captureLegacyAlphaBlendDrawState(api,97,skinned,normal,specular,material,draw,
            matrices,animation,textures,samplers,diagnostic,allowRGBOnly);
    };
    const int active=input.active;
    require(capture() && diagnostic.empty() && input.active==active,
        "legacy forward actual capture succeeds and restores active texture state");
    require(textures==std::array<std::uint32_t,3>{{501,518,535}} &&
        samplers==std::array<std::uint32_t,3>{{0,0,31}},
        "legacy forward reads shuffled actual diffuse/normal/specular texture and sampler units");
    require(material.specularColor==std::array<float,4>{{.3f,.6f,.2f,.7f}} &&
        material.envIntensity==.43f && material.emissiveBrightness==1 && material.hasNormalMap && material.hasSpecularMap,
        "legacy forward owns linked shader specular environment and emissive factors");
    require(draw.minimumAlpha==0 && input.minimumQueries==0 && draw.depthWrite && draw.depthTest && draw.blendEnabled &&
        draw.depthFunction==0x203 && draw.blendSource==0x302 && draw.blendDestination==0x303 &&
        draw.alphaBlendSource==0 && draw.alphaBlendDestination==0x303 && draw.cullMode==AlphaBlendCullMode::Back &&
        draw.waterPlane==std::array<float,4>{{.2f,.3f,.4f,-5}} && draw.waterSign==-1,
        "legacy forward no cutoff preserves actual pre-water clip depth and separate alpha blend");
    const std::array<float,16> converted{{1,5,9,13,2,6,10,14,3,7,11,15,4,8,12,16}};
    require(animation==converted && matrices.modelView==converted &&
        matrices.normalTransform==std::array<float,12>{{1,4,7,0,2,5,8,0,3,6,9,0}} &&
        matrices.modelViewProjection[8]==3.5f && matrices.modelViewProjection[11]==15.5f,
        "legacy forward independently converts matrix columns UV animation and clip-depth row");

    input=ForwardState(); input.writeDepth=false; input.cullMode=0x404; input.depthFunction=0x204;
    input.srcRgb=1; input.dstRgb=0x304; input.srcAlpha=0x306; input.dstAlpha=1;
    input.equationRgb=0x8007; input.equationAlpha=0x800b; input.uniforms["waterSign"].floats[0]=1;
    require(capture() && !draw.depthWrite && draw.cullMode==AlphaBlendCullMode::Front && draw.depthFunction==0x204 &&
        draw.blendSource==1 && draw.blendDestination==0x304 && draw.alphaBlendSource==0x306 &&
        draw.alphaBlendDestination==1 && draw.blendEquationRgb==0x8007 && draw.blendEquationAlpha==0x800b && draw.waterSign==1,
        "legacy forward preserves actual post-water custom color/alpha blend and raster state");
    input.depthTest=input.blend=input.cull=false;
    require(capture() && !draw.depthTest && !draw.blendEnabled && draw.cullMode==AlphaBlendCullMode::None,
        "legacy forward explicitly owns disabled depth blend and culling");

    for(bool normal:{false,true}) for(bool specular:{false,true})
    {
        input=ForwardState(); input.uniforms.erase("minimum_alpha");
        if(!normal) input.uniforms.erase("bumpMap");
        if(!specular) input.uniforms.erase("specularMap");
        require(capture(false,normal,specular) && input.minimumQueries==0 &&
            material.hasNormalMap==normal && material.hasSpecularMap==specular &&
            (normal?textures[1]==518:textures[1]==0) && (specular?textures[2]==535:textures[2]==0) &&
            (normal?input.normalQueries==1:input.normalQueries==0) &&
            (specular?input.specularQueries==1:input.specularQueries==0),
            "legacy forward all four linked map permutations never query inactive samplers or cutoff");
    }
    input=ForwardState(); input.uniforms["minimum_alpha"].floats[0]=std::numeric_limits<float>::quiet_NaN();
    input.failedUniform="minimum_alpha";
    require(capture() && draw.minimumAlpha==0 && input.minimumQueries==0,
        "legacy BLEND never reads even a poisoned inactive cutoff");

    input=ForwardState(); input.uniforms.erase("normal_matrix"); input.uniforms.erase("modelview_projection_matrix");
    require(capture(true) && input.normalMatrixQueries==0 && input.mvpQueries==0 &&
        matrices.modelViewProjection==std::array<float,16>{{2,0,0,0,0,3,0,0,0,0,2,3,0,0,0,1}} &&
        matrices.normalTransform==std::array<float,12>{} && matrices.skin.joints.empty(),
        "legacy forward rigged projection capture defers actual palette ownership and never guesses static matrices");

    const auto emptyOutputs=[&]()
    {
        return textures==std::array<std::uint32_t,3>{} && samplers==std::array<std::uint32_t,3>{} &&
            animation==std::array<float,16>{} && matrices.modelView==std::array<float,16>{} &&
            material.specularColor==std::array<float,4>{} && !material.hasNormalMap && !material.hasSpecularMap;
    };
    for(const char* required:{"modelview_projection_matrix","modelview_matrix","normal_matrix","texture_matrix0",
        "specular_color","env_intensity","emissive_brightness","waterPlane","waterSign"})
    {
        input=ForwardState(); input.uniforms.erase(required); textures={{999,999,999}}; samplers={{888,888,888}};
        require(!capture() && diagnostic==std::string("missing-uniform:")+required && emptyOutputs() && input.active==active,
            "legacy forward missing linked uniform rejects atomically without state changes");
    }
    input=ForwardState(); input.uniforms.erase("projection_matrix");
    require(!capture(true) && diagnostic=="missing-uniform:projection_matrix" && emptyOutputs(),
        "legacy forward rigged draw requires actual projection");
    input=ForwardState(); input.textures[1]=0;
    require(!capture() && diagnostic=="effective-binding:specularMap" && emptyOutputs() && input.active==active,
        "legacy forward late effective binding refusal clears all outputs and restores active unit");
    input=ForwardState(); input.samplers[1]=-1;
    require(!capture() && diagnostic=="effective-binding:specularMap" && emptyOutputs() && input.active==active,
        "legacy forward negative sampler refuses rather than wrapping to an unsigned handle");
    input=ForwardState(); input.uniforms["bumpMap"].unit=16;
    require(!capture() && diagnostic=="sampler-unit:bumpMap" && emptyOutputs() && input.active==active,
        "legacy forward actual sampler range failure restores texture state");
    input=ForwardState(); input.failedUniform="waterPlane";
    require(!capture() && diagnostic=="uniform-query:waterPlane" && emptyOutputs(),
        "legacy forward shader uniform errors reject atomically");
    input=ForwardState(); input.uniforms["texture_matrix0"].floats[3]=std::numeric_limits<float>::infinity();
    require(!capture() && diagnostic=="nonfinite-texture-matrix" && emptyOutputs(),
        "legacy forward nonfinite animated UV matrix refuses before sampling");
    input=ForwardState(); input.uniforms["env_intensity"].floats[0]=std::numeric_limits<float>::quiet_NaN();
    require(!capture() && diagnostic=="nonfinite-material-factor" && emptyOutputs(),
        "legacy forward nonfinite material factors reject atomically");
    input=ForwardState(); input.uniforms["waterSign"].floats[0]=0;
    require(!capture() && diagnostic=="unsupported-alpha-blend-state" && emptyOutputs(),
        "legacy forward unsupported water sign is not silently defaulted");
    input=ForwardState(); input.uniforms["mirror_flag"].floats[0]=1;
    require(!capture() && diagnostic=="unsupported-mirror-clip" && emptyOutputs(),"legacy forward mirror clip refused");
    input=ForwardState(); input.uniforms.erase("mirror_flag");
    require(capture(),"legacy forward absent optimized-out mirror flag allowed");

    input=ForwardState(); input.profile=2; input.poisonCoreTail=false;
    require(capture(),"legacy forward compatibility profile validates both filled face modes");
    input.polygon[1]=0x1b01;
    require(!capture() && diagnostic=="unsupported-polygon-mode:front=6914,back=6913,profile=2" && emptyOutputs(),
        "legacy forward compatibility back-face line mode refuses independently");
    input=ForwardState(); input.frontFace=0x900;
    require(!capture() && diagnostic=="unsupported-front-face:2304" && emptyOutputs(),"legacy forward unsupported front-face refused");
    input=ForwardState(); input.stencil=true;
    require(!capture() && diagnostic=="unsupported-stencil-test" && emptyOutputs(),"legacy forward unsupported stencil refused");
    input=ForwardState(); input.colorMask[3]=0;
    require(!capture() && diagnostic=="unsupported-color-mask:1110" && emptyOutputs(),"legacy forward partial color mask refused");
    for(bool skinned:{false,true}) for(bool allowRGBOnly:{false,true}) for(unsigned mask=0;mask<16;++mask)
    {
        input=ForwardState();
        for(unsigned channel=0;channel<4;++channel)
            input.colorMask[channel]=static_cast<unsigned char>((mask>>channel)&1u);
        const bool expected=mask==15 || (allowRGBOnly && mask==7);
        const bool captured=capture(skinned,true,true,allowRGBOnly);
        require(captured==expected && input.active==active,
            "legacy world RGB opt-in admits only exact RGB7 or RGBA15 for static and rigged draws");
        if(captured) require(static_cast<unsigned>(draw.colorWriteMask)==mask && draw.minimumAlpha==0 && diagnostic.empty(),
            "legacy capture preserves actual mask rather than defaulting world RGB7 to RGBA15");
        else require(diagnostic.find("unsupported-color-mask:")==0 && emptyOutputs(),
            "legacy default RGBA-only and malformed-mask failures stay atomic");
    }
    input=ForwardState(); input.failedInteger=0xb40;
    require(!capture() && diagnostic=="raster-state-query" && emptyOutputs(),"legacy forward GL raster query error refused");
    input=ForwardState(); const auto originalBoolean=api.glGetBooleanv; api.glGetBooleanv={};
    require(!capture() && diagnostic=="missing-state-entry-point" && emptyOutputs(),"legacy forward null raster callback safely refused");
    api.glGetBooleanv=originalBoolean;
    require(!captureLegacyAlphaBlendDrawState(api,0,false,true,true,material,draw,matrices,animation,textures,samplers,diagnostic) &&
        diagnostic=="missing-program" && emptyOutputs(),"legacy forward no program refused atomically");
    std::cout<<"[PASS] Legacy alpha capture: four linked map variants, shader factors and animation, static/rigged transforms, inactive cutoff, actual sampler bindings, water/depth/separate blend, core/compat raster and atomic state restoration"<<std::endl;
}
void localLightCases()
{
    ForwardState input; ForwardApi api(input); LegacyAlphaLights lights; std::string diagnostic;
    const auto add=[&](std::string name,int location,std::vector<float> values)
    {
        input.locations[location]=name; input.uniforms[name]={location,std::move(values),0};
    };
    for(unsigned index=1;index<8;++index)
    {
        const auto suffix="["+std::to_string(index)+"]";
        const auto base=100+static_cast<int>(index)*8;
        add("light_position"+suffix,base,{float(index),2,3,1});
        add("light_direction"+suffix,base+1,{.2f,float(index)*.1f,-.7f});
        add("light_attenuation"+suffix,base+2,{.5f,.83f,index&1u?1.f:0.f,.125f});
        add("light_diffuse"+suffix,base+3,{.2f,float(index)*.125f,.4f});
    }
    add("light_position[0]",99,{std::numeric_limits<float>::quiet_NaN(),0,0,0});
    const int active=input.active;
    require(captureLegacyAlphaBlendLights(api,97,lights,diagnostic) && diagnostic.empty() && lights.valid() &&
        input.active==active && lights.position[0]==std::array<float,4>{},
        "legacy local light capture skips directional index zero and never mutates texture units");
    for(unsigned index=1;index<8;++index)
        require(lights.position[index]==std::array<float,4>{{float(index),2,3,1}} &&
            lights.direction[index]==std::array<float,4>{{.2f,float(index)*.1f,-.7f,0}} &&
            lights.attenuation[index]==std::array<float,4>{{.5f,.83f,index&1u?1.f:0.f,.125f}} &&
            lights.diffuse[index]==std::array<float,4>{{.2f,float(index)*.125f,.4f,0}},
            "legacy local light capture owns all seven actual vec4/vec3 shader packets");
    input.uniforms.erase("light_direction[3]"); input.uniforms.erase("light_diffuse[5]");
    require(captureLegacyAlphaBlendLights(api,97,lights,diagnostic) &&
        lights.direction[3]==std::array<float,4>{} && lights.diffuse[5]==std::array<float,4>{} &&
        lights.position[3][0]==3 && lights.diffuse[7][1]==.875f,
        "legacy local light optimized-out individual fields remain zero without dropping other active lights");
    const LegacyAlphaLights empty;
    const auto isEmpty=[&]()
        { return lights.position==empty.position && lights.direction==empty.direction &&
            lights.attenuation==empty.attenuation && lights.diffuse==empty.diffuse; };
    input.failedUniform="light_diffuse[7]";
    require(!captureLegacyAlphaBlendLights(api,97,lights,diagnostic) &&
        diagnostic=="light-query:light_diffuse[7]" && isEmpty() && input.active==active,
        "legacy late local-light query error clears the entire previous packet atomically");
    input.failedUniform.clear(); input.uniforms["light_attenuation[6]"].floats[3]=std::numeric_limits<float>::infinity();
    require(!captureLegacyAlphaBlendLights(api,97,lights,diagnostic) &&
        diagnostic=="nonfinite-light:light_attenuation[6]" && isEmpty(),
        "legacy nonfinite local-light lane refuses without leaking earlier fields");
    input=ForwardState();
    require(captureLegacyAlphaBlendLights(api,97,lights,diagnostic) && isEmpty() && lights.valid(),
        "legacy completely optimized-out local light arrays become an explicit zero packet");
    const auto callback=api.glGetUniformfv; api.glGetUniformfv={};
    require(!captureLegacyAlphaBlendLights(api,97,lights,diagnostic) &&
        diagnostic=="missing-light-state-entry-point" && isEmpty(),"legacy local-light null callback safely refused");
    api.glGetUniformfv=callback;
    require(!captureLegacyAlphaBlendLights(api,0,lights,diagnostic) && diagnostic=="missing-program" && isEmpty(),
        "legacy local-light absent linked program refused");
    std::cout<<"[PASS] Legacy alpha local lights: seven actual shader packets, vec3 zero padding, optimized-out fields, index-zero exclusion and atomic finite/query validation"<<std::endl;
}
}
int main()
{
    captureCases();
    localLightCases();
}
