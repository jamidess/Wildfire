// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include <cstdlib>
#include <iostream>
#include <functional>
#include <map>
#include <limits>
#include <cmath>
static void require(bool ok,const char* message)
{ if(!ok){std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1);} }
#include "../firedodo_gl_pbr_alpha_capture.h"
#include "../firedodo_gl_legacy_alpha_capture.h"
using namespace firedodo_native;
#include "firedodo_native_legacy_material_capture_test.h"
namespace {
using namespace firedodo_native_test;
struct PbrState:LegacyCaptureState
{
    bool depthTest=true,blend=true,cull=true,stencil=false,writeDepth=true,poisonCoreTail=true;
    std::uint32_t depthFunction=0x203,srcRgb=0x302,dstRgb=0x303,srcAlpha=0,dstAlpha=0x303;
    std::uint32_t equationRgb=0x8006,equationAlpha=0x8006,cullMode=0x405,frontFace=0x901,profile=1;
    std::array<int,2> polygon{{0x1b02,0x1b02}};
    std::array<unsigned char,4> colorMask{{1,1,1,1}};
    std::uint32_t failedInteger=0;
    unsigned minimumQueries=0,normalMatrixQueries=0,mvpQueries=0,inventedFactorQueries=0,swizzleQueries=0;
    std::uint32_t failedTextureQuery=0;
    std::string failedLocation;
    std::map<std::uint32_t,std::array<int,4>> swizzles;
    PbrState()
    {
        locations[71]="waterPlane"; uniforms["waterPlane"]={71,{.2f,.3f,.4f,-5},0};
        locations[73]="waterSign"; uniforms["waterSign"]={73,{-1},0};
        const auto add=[&](std::string name,int location,std::vector<float> values,int unit=0)
            { locations[location]=name; uniforms[name]={location,std::move(values),unit}; };
        add("metallicFactor",81,{.37f}); add("roughnessFactor",83,{.61f});
        add("emissiveColor",85,{2,.5f,.75f}); add("emissiveMap",87,{},8); textures[8]=552;
        const std::array<const char*,4> roles{{"texture_base_color_transform","texture_normal_transform",
            "texture_metallic_roughness_transform","texture_emissive_transform"}};
        for(unsigned role=0;role<4;++role)
        {
            add(std::string(roles[role])+"[0]",501+static_cast<int>(role)*40,{1.f+role*.1f,-.5f,.13f+role*.09f,.21f});
            add(std::string(roles[role])+"[1]",518+static_cast<int>(role)*40,{.2f+role*.07f,-.3f,.32f,.43f});
            swizzles[501+role*17]={{6405,6404,6403,6406}};
        }
        swizzles[552]={{1,6404,0,6406}};
    }
};
struct PbrApi:LegacyCaptureApi
{
    PbrState& forward;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetTextureParameteriv;
    explicit PbrApi(PbrState& state):LegacyCaptureApi(state),forward(state)
    {
        const auto inheritedLocation=glGetUniformLocation;
        glGetUniformLocation=[this,inheritedLocation](std::uint32_t program,const char* name)
        {
            const std::string uniform(name);
            forward.minimumQueries+=uniform=="minimum_alpha";
            forward.normalMatrixQueries+=uniform=="normal_matrix";
            forward.mvpQueries+=uniform=="modelview_projection_matrix";
            forward.inventedFactorQueries+=uniform=="baseColorFactor" || uniform=="normalScale";
            if(uniform==forward.failedLocation) forward.error=0x502;
            return inheritedLocation(program,name);
        };
        glGetTextureParameteriv=[this](std::uint32_t texture,std::uint32_t name,int* output)
        {
            require(name==0x8e46 && forward.swizzles.count(texture)==1,"actual PBR texture swizzle query");
            ++forward.swizzleQueries;
            std::copy(forward.swizzles[texture].begin(),forward.swizzles[texture].end(),output);
            if(texture==forward.failedTextureQuery) forward.error=0x502;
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
    PbrState input; PbrApi api(input); PbrAlphaMaterial material; AlphaBlendDrawState state;
    GrassDrawMatrices matrices; std::array<float,16> animation{};
    std::array<std::uint32_t,4> textures{},samplers{}; std::string diagnostic;
    const auto capture=[&](bool skinned=false,bool alphaMask=false,bool allowRGBOnly=false)
    {
        return capturePbrAlphaBlendDrawState(api,97,skinned,alphaMask,material,state,matrices,
            animation,textures,samplers,diagnostic,allowRGBOnly);
    };
    const int active=input.active;
    require(capture() && diagnostic.empty() && input.active==active,"PBR alpha actual capture restores active unit");
    require(textures==std::array<std::uint32_t,4>{{501,518,535,552}} &&
        samplers==std::array<std::uint32_t,4>{{0,0,31,0}} && input.swizzleQueries==4,
        "PBR alpha all four shuffled effective texture/sampler bindings and swizzles owned");
    require(material.textureSwizzles[0]==std::array<std::uint32_t,4>{{6405,6404,6403,6406}} &&
        material.textureSwizzles[3]==std::array<std::uint32_t,4>{{1,6404,0,6406}},
        "PBR alpha per-role BGR/ONE/ZERO swizzles retained without changing image pixels");
    require(!material.alphaMask && material.minimumAlpha==-1 && material.normalScale==1 &&
        material.emissiveEnabled && !material.doubleSided && material.metallicFactor==.37f &&
        material.roughnessFactor==.61f && material.emissiveColor==std::array<float,3>{{2,.5f,.75f}} &&
        input.minimumQueries==0 && input.inventedFactorQueries==0,
        "PBR alpha owns actual factors and leaves absent base factor, normal scale and cutoff untouched");
    for(unsigned role=0;role<4;++role)
        require(material.textureTransforms[role]==std::array<float,8>{{1.f+role*.1f,-.5f,.13f+role*.09f,.21f,
            .2f+role*.07f,-.3f,.32f,.43f}},
            "PBR alpha reads both vec4 KHR array elements at independently noncontiguous locations");
    const std::array<float,16> converted{{1,5,9,13,2,6,10,14,3,7,11,15,4,8,12,16}};
    require(animation==converted && matrices.modelView==converted &&
        matrices.normalTransform==std::array<float,12>{{1,4,7,0,2,5,8,0,3,6,9,0}} &&
        matrices.modelViewProjection[8]==3.5f && matrices.modelViewProjection[11]==15.5f,
        "PBR alpha column conversion, animation, normal transform and clip-depth row independent oracle");
    require(state.waterSign==-1 && state.waterPlane==std::array<float,4>{{.2f,.3f,.4f,-5}} &&
        state.depthWrite && state.depthTest && state.blendEnabled && state.depthFunction==0x203 &&
        state.alphaBlendSource==0 && state.alphaBlendDestination==0x303,
        "PBR alpha actual pre-water clip, native depth writes and separate blend");
    input=PbrState(); input.uniforms.erase("minimum_alpha");
    require(capture() && !material.alphaMask && material.minimumAlpha==-1 && input.minimumQueries==0,
        "production BLEND never requires optimized-out cutoff");
    input=PbrState(); input.uniforms["minimum_alpha"].floats[0]=std::numeric_limits<float>::quiet_NaN();
    input.failedUniform="minimum_alpha";
    require(capture() && input.minimumQueries==0,"inactive cutoff remains unread even when poisoned");
    input=PbrState(); input.uniforms["minimum_alpha"].floats[0]=.27f;
    require(capture(false,true) && material.alphaMask && material.minimumAlpha==.27f && input.minimumQueries==1,
        "explicit linked cutoff owns texture-alpha threshold before vertex alpha");
    input=PbrState(); input.uniforms.erase("normal_matrix"); input.uniforms.erase("modelview_projection_matrix");
    require(capture(true) && input.normalMatrixQueries==0 && input.mvpQueries==0 &&
        matrices.modelViewProjection==std::array<float,16>{{2,0,0,0,0,3,0,0,0,0,2,3,0,0,0,1}} &&
        matrices.normalTransform==std::array<float,12>{} && matrices.skin.joints.empty(),
        "rigged PBR alpha captures projection/modelView and delegates palette ownership");
    input=PbrState(); input.cull=false; input.writeDepth=false; input.depthFunction=0x204;
    input.srcRgb=1; input.dstRgb=0x304; input.srcAlpha=0x306; input.dstAlpha=1;
    input.equationRgb=0x8007; input.equationAlpha=0x800b;
    require(capture() && material.doubleSided && state.cullMode==AlphaBlendCullMode::None &&
        !state.depthWrite && state.depthFunction==0x204 && state.blendSource==1 && state.blendDestination==0x304 &&
        state.alphaBlendSource==0x306 && state.alphaBlendDestination==1 &&
        state.blendEquationRgb==0x8007 && state.blendEquationAlpha==0x800b,
        "effective double-sided cull and custom post-water blend/equation retained");
    input=PbrState(); input.cullMode=0x404; input.blend=input.depthTest=false;
    require(capture() && !material.doubleSided && state.cullMode==AlphaBlendCullMode::Front &&
        !state.depthTest && !state.blendEnabled,"front cull and disabled depth/blend owned explicitly");
    const auto empty=[&]()
    {
        return textures==std::array<std::uint32_t,4>{} && samplers==std::array<std::uint32_t,4>{} &&
            animation==std::array<float,16>{} && matrices.modelView==std::array<float,16>{} &&
            material.emissiveColor==std::array<float,3>{} && material.metallicFactor==1 &&
            !material.alphaMask;
    };
    for(const char* required:{"modelview_projection_matrix","modelview_matrix","normal_matrix","texture_matrix0",
        "metallicFactor","roughnessFactor","emissiveColor","waterPlane","waterSign",
        "texture_base_color_transform[1]","texture_normal_transform[1]",
        "texture_metallic_roughness_transform[1]","texture_emissive_transform[1]"})
    {
        input=PbrState(); input.uniforms.erase(required);
        require(!capture() && diagnostic==std::string("missing-uniform:")+required && empty() && input.active==active,
            "missing mandatory PBR uniform rejects atomically without guessed material/transform");
    }
    input=PbrState(); input.uniforms.erase("minimum_alpha");
    require(!capture(false,true) && diagnostic=="missing-uniform:minimum_alpha" && empty(),
        "actual alpha-mask permutation requires its cutoff");
    input=PbrState(); input.uniforms.erase("projection_matrix");
    require(!capture(true) && diagnostic=="missing-uniform:projection_matrix" && empty(),
        "rigged PBR alpha never guesses missing projection");
    input=PbrState(); input.textures[8]=0;
    require(!capture() && diagnostic=="effective-binding:emissiveMap" && empty() && input.active==active,
        "late fourth texture failure clears all partial outputs and restores active unit");
    input=PbrState(); input.samplers[8]=-1;
    require(!capture() && diagnostic=="effective-binding:emissiveMap" && empty() && input.active==active,
        "negative effective sampler cannot wrap to unsigned handle");
    input=PbrState(); input.uniforms["emissiveMap"].unit=16;
    require(!capture() && diagnostic=="sampler-unit:emissiveMap" && empty() && input.active==active,
        "out-of-range fourth sampler rejected with restoration");
    input=PbrState(); input.failedTextureQuery=552;
    require(!capture() && diagnostic=="texture-swizzle-query:emissiveMap" && empty() && input.active==active,
        "late GL swizzle error rejects atomically with restoration");
    input=PbrState(); input.swizzles[552][0]=0x1909;
    require(!capture() && diagnostic=="unsupported-texture-swizzle:emissiveMap" && empty() && input.active==active,
        "unsupported effective texture swizzle never guessed");
    input=PbrState(); input.failedUniform="texture_emissive_transform[1]";
    require(!capture() && diagnostic=="uniform-query:texture_emissive_transform[1]" && empty(),
        "late packed transform GL error rejects atomically");
    input=PbrState(); input.uniforms.erase("mirror_flag"); input.failedLocation="mirror_flag";
    require(!capture() && diagnostic=="uniform-location-query:mirror_flag" && empty(),
        "failed optional uniform location query cannot masquerade as optimized-out mirror state");
    input=PbrState(); input.uniforms["texture_normal_transform[1]"].floats[0]=std::numeric_limits<float>::infinity();
    require(!capture() && diagnostic=="nonfinite-texture-transform" && empty(),"nonfinite KHR transform rejected");
    input=PbrState(); input.uniforms["texture_matrix0"].floats[4]=std::numeric_limits<float>::quiet_NaN();
    require(!capture() && diagnostic=="nonfinite-texture-matrix" && empty(),"nonfinite SL animation rejected");
    input=PbrState(); input.uniforms["emissiveColor"].floats[1]=std::numeric_limits<float>::quiet_NaN();
    require(!capture() && diagnostic=="nonfinite-emissive-color" && empty(),"nonfinite linear emissive factor rejected");
    input=PbrState(); input.uniforms["roughnessFactor"].floats[0]=std::numeric_limits<float>::infinity();
    require(!capture() && diagnostic=="nonfinite-material-factor" && empty(),"nonfinite material factor rejected");
    input=PbrState(); input.uniforms["waterSign"].floats[0]=0;
    require(!capture() && diagnostic=="unsupported-alpha-blend-state" && empty(),"zero water sign rejected");
    input=PbrState(); input.profile=2; input.poisonCoreTail=false;
    require(capture(),"compatibility two-face filled polygon accepted");
    input.polygon[1]=0x1b01;
    require(!capture() && diagnostic=="unsupported-polygon-mode:front=6914,back=6913,profile=2" && empty(),
        "compatibility distinct back wireframe rejected");
    input=PbrState(); input.colorMask[2]=0;
    require(!capture() && diagnostic=="unsupported-color-mask:1101" && empty(),"partial color mask rejected");
    for(bool skinned:{false,true}) for(bool allowRGBOnly:{false,true}) for(unsigned mask=0;mask<16;++mask)
    {
        input=PbrState();
        for(unsigned channel=0;channel<4;++channel)
            input.colorMask[channel]=static_cast<unsigned char>((mask>>channel)&1u);
        const bool expected=mask==15 || (allowRGBOnly && mask==7);
        const bool captured=capture(skinned,false,allowRGBOnly);
        require(captured==expected && input.active==active,
            "PBR world RGB opt-in admits only exact RGB7 or RGBA15 for static and rigged draws");
        if(captured) require(static_cast<unsigned>(state.colorWriteMask)==mask && state.minimumAlpha==0 && diagnostic.empty(),
            "PBR capture preserves actual mask rather than defaulting world RGB7 to RGBA15");
        else require(diagnostic.find("unsupported-color-mask:")==0 && empty(),
            "PBR default RGBA-only and malformed-mask failures stay atomic");
    }
    input=PbrState(); input.stencil=true;
    require(!capture() && diagnostic=="unsupported-stencil-test" && empty(),"active stencil rejected");
    input=PbrState(); input.frontFace=0x900;
    require(!capture() && diagnostic=="unsupported-front-face:2304" && empty(),"CW front-face rejected");
    input=PbrState(); input.failedInteger=0xb40;
    require(!capture() && diagnostic=="raster-state-query" && empty(),"raster GL error rejected");
    input=PbrState(); auto swizzleEntry=api.glGetTextureParameteriv; api.glGetTextureParameteriv={};
    require(!capture() && diagnostic=="missing-state-entry-point" && empty(),"missing DSA swizzle entry point rejected");
    api.glGetTextureParameteriv=swizzleEntry;
    require(!capturePbrAlphaBlendDrawState(api,0,false,false,material,state,matrices,animation,textures,samplers,diagnostic) &&
        diagnostic=="missing-program" && empty(),"missing bound PBR program rejected");
    std::cout<<"[PASS] PBR alpha capture: static/rigged matrices, four noncontiguous KHR arrays, SL animation, effective textures/swizzles/samplers, optional cutoff, factors, water/cull/depth/custom blend, atomic failures and core/compat restoration"<<std::endl;
}
void lightCases()
{
    PbrState input; PbrApi api(input); PbrAlphaLights lights; std::string diagnostic;
    const auto add=[&](std::string name,int location,std::vector<float> values)
        { input.locations[location]=name; input.uniforms[name]={location,std::move(values),0}; };
    for(unsigned i=1;i<8;++i)
    {
        const auto suffix="["+std::to_string(i)+"]"; const int base=900+static_cast<int>(i)*8;
        add("light_position"+suffix,base,{float(i),2,3,1});
        add("light_direction"+suffix,base+1,{.2f,float(i)*.1f,-.7f});
        add("light_attenuation"+suffix,base+2,{.5f,.83f,i&1u?1.f:0.f,.125f});
        add("light_diffuse"+suffix,base+3,{.2f,float(i)*.125f,.4f});
        add("light_deferred_attenuation"+suffix,base+4,{float(i)+.5f,.73f});
    }
    add("light_deferred_attenuation[0]",899,{std::numeric_limits<float>::quiet_NaN(),0});
    const auto active=input.active;
    require(capturePbrAlphaBlendLights(api,97,lights,diagnostic) && lights.valid() && input.active==active &&
        lights.position[0]==std::array<float,4>{} && lights.deferredAttenuation[0]==std::array<float,2>{},
        "PBR local lights capture excludes index zero and preserves caller state");
    for(unsigned i=1;i<8;++i)
        require(lights.position[i]==std::array<float,4>{{float(i),2,3,1}} &&
            lights.direction[i]==std::array<float,4>{{.2f,float(i)*.1f,-.7f,0}} &&
            lights.diffuse[i]==std::array<float,4>{{.2f,float(i)*.125f,.4f,0}} &&
            lights.deferredAttenuation[i]==std::array<float,2>{{float(i)+.5f,.73f}},
            "PBR local vec4/vec3/vec2 packets own actual sizes/falloff without legacy attenuation substitution");
    input.uniforms.erase("light_direction[3]"); input.uniforms.erase("light_deferred_attenuation[5]");
    require(capturePbrAlphaBlendLights(api,97,lights,diagnostic) && lights.direction[3]==std::array<float,4>{} &&
        lights.deferredAttenuation[5]==std::array<float,2>{} && lights.deferredAttenuation[7][0]==7.5f,
        "individual optimized-out fields zero without dropping active sibling data");
    const auto empty=[&]()
    {
        const PbrAlphaLights zero;
        return lights.position==zero.position && lights.direction==zero.direction && lights.attenuation==zero.attenuation &&
            lights.diffuse==zero.diffuse && lights.deferredAttenuation==zero.deferredAttenuation;
    };
    input.failedUniform="light_deferred_attenuation[7]";
    require(!capturePbrAlphaBlendLights(api,97,lights,diagnostic) &&
        diagnostic=="light-query:light_deferred_attenuation[7]" && empty(),
        "late PBR vec2 query failure clears all previous light fields");
    input.failedUniform.clear(); input.uniforms["light_deferred_attenuation[7]"].floats[1]=std::numeric_limits<float>::infinity();
    require(!capturePbrAlphaBlendLights(api,97,lights,diagnostic) &&
        diagnostic=="nonfinite-light:light_deferred_attenuation[7]" && empty(),"nonfinite actual falloff rejected atomically");
    input=PbrState();
    require(capturePbrAlphaBlendLights(api,97,lights,diagnostic) && empty(),"inactive linked punctual arrays capture zero packet");
    input.failedLocation="light_deferred_attenuation[7]";
    require(!capturePbrAlphaBlendLights(api,97,lights,diagnostic) &&
        diagnostic=="light-location-query:light_deferred_attenuation[7]" && empty(),
        "late failed inactive light location query cannot publish a clean zero packet");
    std::cout<<"[PASS] PBR alpha lights: seven actual vec4/vec3/vec2 packets, separate deferred attenuation, index-zero exclusion, inactive fields and atomic finite/query validation"<<std::endl;
}
}
int main() { captureCases(); lightCases(); }

