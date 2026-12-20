// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_gl_alpha_blend_capture.h"
#include <functional>
#include <map>
#include <limits>

namespace firedodo_alpha_capture_test
{
using namespace firedodo_native;
struct State
{
    struct Uniform { int location=0; std::vector<float> values; int unit=0; };
    std::map<std::string,Uniform> uniforms;
    std::map<int,std::string> locations;
    std::map<std::uint32_t,int> integers{{0xb74,0x203},{0x80c9,0x302},{0x80c8,0x303},
        {0x80cb,0},{0x80ca,0x303},{0x8009,0x8006},{0x883d,0x8006},{0xb45,0x405},{0xb46,0x901},{0x9126,1}};
    std::map<std::uint32_t,bool> enabled{{0xb71,true},{0xbe2,true},{0xb44,true},{0xb90,false}};
    std::array<int,16> textures{},samplers{};
    int active=0x84c0+7,error=0,maxUnits=16;
    unsigned normalQueries=0;
    bool depthWrite=false,colorMask=true,colorMaskAlpha=true,poisonCorePolygonTail=false;
    int polygonFront=0x1b02,polygonBack=0x1b02;
    std::uint32_t failedInteger=0;
    std::string failedUniform;
    State()
    {
        add("modelview_projection_matrix",{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16});
        add("modelview_matrix",{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16});
        add("normal_matrix",{1,2,3,4,5,6,7,8,9});
        add("texture_matrix0",{1,0,0,0,0,1,0,0,0,0,1,0,.75f,-.25f,0,1});
        add("minimum_alpha",{.004f}); add("waterPlane",{.2f,.3f,.4f,.5f}); add("waterSign",{-1});
        add("mirror_flag",{0}); add("tex0",{},3); add("tex1",{},11);
        textures[3]=301; textures[11]=911; samplers[3]=17; samplers[11]=29;
    }
    void add(std::string name,std::vector<float> values,int unit=0)
    {
        const int location=static_cast<int>(locations.size())*13+1;
        locations[location]=name; uniforms[name]={location,std::move(values),unit};
    }
};
struct Api
{
    State& s;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<unsigned()> glGetError;
    explicit Api(State& state):s(state)
    {
        glGetUniformLocation=[&](std::uint32_t program,const char* name)
        {
            require(program==97,"alpha capture queries bound shader program");
            if(std::string(name)=="normal_matrix") ++s.normalQueries;
            const auto found=s.uniforms.find(name); return found==s.uniforms.end()?-1:found->second.location;
        };
        glGetUniformfv=[&](std::uint32_t program,int location,float* output)
        {
            require(program==97 && s.locations.count(location)==1,"alpha capture float location");
            const auto& name=s.locations[location]; const auto& value=s.uniforms.at(name);
            require(!value.values.empty(),"alpha capture float uniform type");
            std::copy(value.values.begin(),value.values.end(),output);
            if(name==s.failedUniform) s.error=0x502;
        };
        glGetUniformiv=[&](std::uint32_t program,int location,int* output)
        {
            require(program==97 && s.locations.count(location)==1,"alpha capture sampler uniform location");
            const auto& value=s.uniforms.at(s.locations[location]);
            require(value.values.empty(),"alpha capture sampler uniform type"); *output=value.unit;
        };
        glGetIntegerv=[&](std::uint32_t name,int* output)
        {
            if(name==s.failedInteger) s.error=0x502;
            if(name==0x84e0) *output=s.active;
            else if(name==0x8b4d) *output=s.maxUnits;
            else if(name==0xb40)
            {
                output[0]=s.polygonFront;
                // Core has one polygon-mode enum for both faces (GL 4.6 Core
                // Table 23.10). Compatibility queries write two enums. Never
                // populate the unused core output just to please the helper.
                if(!(s.integers.at(0x9126)&1)) output[1]=s.polygonBack;
                else if(s.poisonCorePolygonTail) output[1]=0xDEAD;
            }
            else if(name==0x8069 || name==0x8919)
            {
                const auto unit=static_cast<unsigned>(s.active-0x84c0);
                require(unit<s.textures.size(),"alpha capture effective texture unit");
                *output=name==0x8069?s.textures[unit]:s.samplers[unit];
            }
            else { require(s.integers.count(name)==1,"alpha capture explicit GL state name"); *output=s.integers.at(name); }
        };
        glGetBooleanv=[&](std::uint32_t name,unsigned char* output)
        {
            if(name==0xb72) *output=s.depthWrite?1:0;
            else
            {
                require(name==0xc23,"alpha capture color mask query");
                std::fill_n(output,4,static_cast<unsigned char>(s.colorMask?1:0));
                if(!s.colorMaskAlpha) output[3]=0;
            }
        };
        glIsEnabled=[&](std::uint32_t name)
            { require(s.enabled.count(name)==1,"alpha capture actual enabled state"); return static_cast<unsigned char>(s.enabled.at(name)?1:0); };
        glActiveTexture=[&](std::uint32_t active) { s.active=static_cast<int>(active); };
        glGetError=[&]() { const auto error=s.error; s.error=0; return static_cast<unsigned>(error); };
    }
};
struct BudgetApi
{
    int base=2,last=1000,filter=0x2703,format=0x881a;
    unsigned levelQueries=0;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetTextureParameteriv;
    std::function<void(std::uint32_t,int,std::uint32_t,int*)> glGetTextureLevelParameteriv;
    std::function<unsigned()> glGetError;
    BudgetApi()
    {
        glGetTextureParameteriv=[&](std::uint32_t texture,std::uint32_t name,int* value)
        {
            require(texture==997,"alpha preallocation sizes actual texture identity");
            if(name==0x813c) *value=base; else if(name==0x813d) *value=last;
            else { require(name==0x2801,"alpha preallocation queries actual effective mip filter"); *value=filter; }
        };
        glGetTextureLevelParameteriv=[&](std::uint32_t texture,int level,std::uint32_t name,int* value)
        {
            require(texture==997 && level>=base,"alpha preallocation actual nonzero GL base mip");
            const auto offset=static_cast<unsigned>(level-base);
            if(name==0x1000) { *value=std::max(1,8>>offset); ++levelQueries; }
            else if(name==0x1001) *value=std::max(1,4>>offset);
            else { require(name==0x1003,"alpha preallocation queries effective internal format"); *value=format; }
        };
        glGetError=[]() { return 0u; };
    }
};
inline void run()
{
    State s; Api api(s); AlphaBlendDrawState state; GrassDrawMatrices pose;
    std::array<float,16> animation{}; std::vector<std::uint32_t> textures,samplers; std::string diagnostic;
    const auto capture=[&](bool fullbright=false,std::size_t count=2)
        { return captureAlphaBlendDrawState(api,97,fullbright,state,pose,animation,count,textures,samplers,diagnostic); };
    const int active=s.active;
    require(capture() && s.active==active,"alpha capture actual indexed sampler active unit restored");
    require(state.nearClip==0.f,"alpha optimized-out shadow jitter offset retains zero default");
    s.add("near_clip",{.6f});
    require(capture() && state.nearClip==.6f && s.active==active,
        "alpha owns actual linked near_clip without substituting a camera value");
    s.uniforms.at("near_clip").values[0]=-.1f;
    require(!capture() && diagnostic=="unsupported-alpha-blend-state",
        "alpha rejects negative linked near_clip");
    s.uniforms.at("near_clip").values[0]=std::numeric_limits<float>::quiet_NaN();
    require(!capture() && diagnostic=="unsupported-alpha-blend-state",
        "alpha rejects nonfinite linked near_clip");
    s.uniforms.at("near_clip").values[0]=.4f; s.failedUniform="near_clip";
    require(!capture() && diagnostic=="uniform-query:near_clip" && s.active==active,
        "alpha failed linked near_clip query rejects without changing texture state");
    s=State();
    s.poisonCorePolygonTail=true;
    require(capture() && s.active==active,"alpha core ignores poisoned extra polygon-mode storage instead of validating a nonexistent second enum");
    s=State(); s.integers[0x9126]=2;
    require(capture() && s.active==active,"alpha compatibility profile accepts two actual filled polygon faces");
    s.polygonBack=0x1b01;
    require(!capture() && diagnostic=="unsupported-polygon-mode:front=6914,back=6913,profile=2" && s.active==active,
        "alpha compatibility back-face LINE mode still rejects despite filled front face");
    s.polygonFront=0x1b01; s.polygonBack=0x1b02;
    require(!capture() && diagnostic=="unsupported-polygon-mode:front=6913,back=6914,profile=2" && s.active==active,
        "alpha compatibility front-face LINE mode still rejects despite filled back face");
    s=State(); s.polygonFront=0x1b01;
    require(!capture() && diagnostic=="unsupported-polygon-mode:front=6913,back=6913,profile=1" && s.active==active,
        "alpha core single-enum LINE mode rejects without reading an unwritten second enum");
    s.polygonFront=0x1b00;
    require(!capture() && diagnostic=="unsupported-polygon-mode:front=6912,back=6912,profile=1","alpha core POINT mode remains unsupported");
    s=State(); s.integers[0xb46]=0x900;
    require(!capture() && diagnostic=="unsupported-front-face:2304","alpha core CW front face remains unsupported");
    s=State(); s.enabled[0xb90]=true;
    require(!capture() && diagnostic=="unsupported-stencil-test","alpha core enabled stencil remains unsupported");
    s=State(); s.colorMaskAlpha=false;
    require(!capture() && diagnostic=="unsupported-color-mask:1110","alpha RGB-only write mask remains unsupported");
    s=State(); s.failedInteger=0x9126;
    require(!capture() && diagnostic=="raster-state-query" && s.active==active && textures.empty() && samplers.empty(),
        "alpha failed GL context-profile query rejects without changing texture state or inventing a profile");
    s=State(); require(capture(),"alpha core only one actual GL_FILL return admits ordered textured draw");
    require(textures==std::vector<std::uint32_t>({301,911}) && samplers==std::vector<std::uint32_t>({17,29}),
        "alpha indexed palette resolves shuffled actual shader units and bound sampler objects");
    require(animation==std::array<float,16>{{1,0,0,.75f,0,1,0,-.25f,0,0,1,0,0,0,0,1}} &&
        pose.modelView==std::array<float,16>{{1,5,9,13,2,6,10,14,3,7,11,15,4,8,12,16}} &&
        pose.modelViewProjection[8]==3.5f && pose.modelViewProjection[11]==15.5f &&
        pose.normalTransform==std::array<float,12>{{1,4,7,0,2,5,8,0,3,6,9,0}},
        "alpha owns transposed actual animated texture/modelview/normal matrices and converted D3D clip depth");
    require(state.minimumAlpha==.004f && state.waterSign==-1 && !state.fullbright && state.blendSource==0x302 &&
        state.blendDestination==0x303 && state.alphaBlendSource==0 && state.alphaBlendDestination==0x303 &&
        state.depthTest && !state.depthWrite && state.cullMode==AlphaBlendCullMode::Back,
        "alpha linked cutoff, water clip, separate blend, depth and cull states retained");
    s=State(); s.uniforms.erase("normal_matrix");
    require(capture(true) && s.normalQueries==0 && state.fullbright,"fullbright never queries optimized-out normal matrix");
    require(!capture(false) && diagnostic=="missing-uniform:normal_matrix","lit alpha requires actual normal matrix");
    s=State(); s.add("diffuseMap",{},11);
    require(capture(true,1) && textures==std::vector<std::uint32_t>{911} && s.active==active,
        "nonindexed diffuseMap uses actual shuffled unit rather than texture zero assumption");
    require(!capture(true,2) && diagnostic=="nonindexed-shader-texture-palette" && s.active==active,
        "nonindexed shader rejects invented indexed palette and restores active unit");
    s=State(); s.uniforms["tex1"].unit=16;
    require(!capture() && diagnostic=="sampler-unit:tex1" && s.active==active && textures.empty() && samplers.empty(),
        "late sampler failure restores unit and leaves output palette empty");
    s=State(); s.textures[11]=0;
    require(capture() && textures[1]==0,"unused sparse palette retains genuine zero binding");
    s=State(); s.uniforms.erase("texture_matrix0");
    require(!capture() && diagnostic=="missing-uniform:texture_matrix0","alpha refuses missing actual UV animation matrix");
    s=State(); s.uniforms["mirror_flag"].values[0]=1;
    require(!capture() && diagnostic=="unsupported-mirror-clip","alpha refuses unported mirror clip");
    s=State(); s.colorMask=false;
    require(!capture() && diagnostic=="unsupported-color-mask:0000","alpha capture refuses unported channel mask");
    s=State(); s.failedUniform="waterPlane";
    require(!capture() && diagnostic=="uniform-query:waterPlane" && s.active==active,"alpha GL query error rejected with state preserved");
    s=State(); s.depthWrite=true; s.enabled[0xb44]=false; s.integers[0x80c9]=1;
    require(capture() && state.depthWrite && state.cullMode==AlphaBlendCullMode::None && state.blendSource==1,
        "alpha captures prepass depth write and actual custom blend/culling");
    s=State(); AlphaBlendAtmosphereParameters fog; std::uint32_t fields=0;
    s.add("blue_horizon",{.1f,.2f,.3f}); s.add("waterFogColor",{.4f,.5f,.6f,.7f});
    require(captureAlphaBlendAtmosphere(api,97,fog,fields,diagnostic) && fields==((1u<<0)|(1u<<6)) &&
        fog.blueHorizon==std::array<float,3>{{.1f,.2f,.3f}} && fog.waterFogColor==std::array<float,4>{{.4f,.5f,.6f,.7f}},
        "alpha fog captures only actual active variant fields");
    s.add("haze_horizon",{.25f});
    require(captureAlphaBlendAtmosphere(api,97,fog,fields,diagnostic) && (fields&(1u<<1)) && fog.hazeHorizon==.25f,
        "alpha fog merges active uniform fields from another shader variant");
    const auto stable=fog; const auto stableFields=fields;
    s.uniforms["blue_horizon"].values[1]=.8f;
    require(!captureAlphaBlendAtmosphere(api,97,fog,fields,diagnostic) && diagnostic=="changed-atmosphere:blue_horizon" &&
        fog.blueHorizon==stable.blueHorizon && fog.hazeHorizon==stable.hazeHorizon && fields==stableFields,
        "changed linked atmosphere fails atomically without partly mutating immutable fog packet");
    BudgetApi budget; std::uint64_t readbackBytes=0;
    constexpr std::uint64_t floatBytes=(8*4+4*2+2*1+1*1)*16;
    require(alphaBlendTextureFitsBudget(budget,997,floatBytes,readbackBytes,diagnostic) &&
        readbackBytes==floatBytes && budget.levelQueries==4,
        "alpha memory gate exactly admits expanded RGBA32F mip chain and stops at natural 1x1");
    require(!alphaBlendTextureFitsBudget(budget,997,floatBytes-1,readbackBytes,diagnostic) &&
        diagnostic=="aggregate-texture-byte-limit","alpha memory gate rejects one byte insufficient before allocation");
    budget.filter=0x2601; budget.levelQueries=0;
    require(alphaBlendTextureFitsBudget(budget,997,8*4*16,readbackBytes,diagnostic) &&
        readbackBytes==8*4*16 && budget.levelQueries==1,"alpha nonmip sampler sizes only effective base mip");
    budget.filter=0x2703; budget.format=0x8058;
    require(alphaBlendTextureFitsBudget(budget,997,floatBytes/4,readbackBytes,diagnostic) && readbackBytes==floatBytes/4,
        "alpha UNORM sampler readback uses expanded four-byte RGBA rather than float byte count");
    budget.base=-1;
    require(!alphaBlendTextureFitsBudget(budget,997,floatBytes,readbackBytes,diagnostic) &&
        diagnostic=="invalid-texture-size-state","alpha invalid effective mip state refuses allocation");
    std::cout<<"[PASS] Alpha capture: actual animation/state, shuffled indexed and nonindexed sampler units, fullbright normal optimization, active-unit restoration and atomic fog merge"<<std::endl;
    std::cout<<"[PASS] Alpha capture memory gate: nonzero base mip, exact RGBA32F/UNORM bytes, natural mip stop, nonmip sampler and one-byte-insufficient rejection"<<std::endl;
    std::cout<<"[PASS] Alpha raster capture: core single-enum polygon mode and ignored poisoned tail, compatibility face modes, LINE/POINT/front-face/stencil/color-mask refusal and profile query errors"<<std::endl;
}
}
