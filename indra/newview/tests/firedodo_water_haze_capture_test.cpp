// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_water_haze_capture.h"
#include "../firedodo_gl_water_exclusion_capture.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <string>
#include <vector>

// Reuse only the small query mock, never its main or any GPU/image fixture.
#define main exclusion_fixture_main_not_run
namespace exclusion_mock {
#include "firedodo_water_exclusion_capture_test.cpp"
}
#undef main

namespace
{
using exclusion_mock::require;
using Uniform=exclusion_mock::Uniform;
struct Texture
{
    int min=0x2600,mag=0x2600,s=0x812f,t=0x812f,base=0,compare=0,swizzle=0x1903;
    int width=32,height=24,sampler=0;
    std::uint32_t name=0;
    float anisotropy=1;
};
struct HazeApiState:exclusion_mock::ExclusionApiState
{
    int active=0x84c0+7,maxUnits=16;
    unsigned activeChanges=0;
    std::map<int,Texture> textures;
    std::string failedTextureField;
    HazeApiState()
    {
        uniforms={
            {"above_water",0x1404,1,1,{1}},
            {"inv_proj",0x8b5c,1,2,{2,0,0,0,1,3,0,0,0,1,4,0,5,6,7,1}},
            {"waterPlane",0x8b52,1,3,{0,0,1,2}},
            {"waterFogColor",0x8b52,1,4,{.2f,.4f,.6f,.8f}},
            {"waterFogDensity",0x1406,1,5,{4}},
            {"waterFogKS",0x1406,1,6,{.7f}},
            {"modelview_projection_matrix",0x8b5c,1,7,{2,0,0,0,1,3,0,0,0,1,4,0,5,6,7,1}},
            {"depthMap",0x8b5e,1,8,{2}},
            {"exclusionTex",0x8b5e,1,9,{5}}};
        enabled[0x0be2]=true; depthWrite=0;
        integers[0x80c9]=1; integers[0x80c8]=0x0302; integers[0x80cb]=0; integers[0x80ca]=0x0302;
        integers[0x8009]=0x8006; integers[0x883d]=0x8006;
        textures[2].name=303; textures[5].name=404;
    }
    Uniform& uniform(const char* name)
    {
        const auto found=std::find_if(uniforms.begin(),uniforms.end(),[&](const Uniform& u) { return u.name==name; });
        require(found!=uniforms.end(),"fixture uniform exists"); return *found;
    }
};
struct HazeApi:exclusion_mock::Api
{
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetTexParameteriv;
    std::function<void(std::uint32_t,std::uint32_t,float*)> glGetTexParameterfv;
    std::function<void(std::uint32_t,int,std::uint32_t,int*)> glGetTexLevelParameteriv;
    explicit HazeApi(HazeApiState& s):exclusion_mock::Api(s)
    {
        glGetUniformfv=[&](std::uint32_t program,int field,float* output) {
            require(program==97,"haze float values use actual linked program");
            const auto u=std::find_if(s.uniforms.begin(),s.uniforms.end(),[&](const Uniform& value) { return value.location==field; });
            require(u!=s.uniforms.end(),"haze float location exists");
            const bool matrix=u->name=="inv_proj" || u->name=="modelview_projection_matrix";
            const bool vector=u->name=="waterPlane" || u->name=="waterFogColor";
            const bool scalar=u->name=="waterFogDensity" || u->name=="waterFogKS";
            require(u->size==1 && ((matrix&&u->type==0x8b5c&&u->values.size()==16) ||
                (vector&&u->type==0x8b52&&u->values.size()==4) ||
                (scalar&&u->type==0x1406&&u->values.size()==1)),
                "haze validates metadata before any destination-sized float read");
            std::copy(u->values.begin(),u->values.end(),output); ++s.floatReads;
            if(field==s.failedUniform) s.error=0x0502;
        };
        glGetUniformiv=[&](std::uint32_t program,int field,int* output) {
            require(program==97,"haze integer values use actual linked program");
            const auto u=std::find_if(s.uniforms.begin(),s.uniforms.end(),[&](const Uniform& value) { return value.location==field; });
            require(u!=s.uniforms.end()&&u->size==1&&u->values.size()==1&&
                (u->type==0x1404||u->type==0x8b5e),"haze validates metadata before integer read");
            *output=static_cast<int>(u->values[0]); if(field==s.failedUniform) s.error=0x0502;
        };
        const auto originalInteger=glGetIntegerv;
        glGetIntegerv=[&,originalInteger](std::uint32_t field,int* output) {
            if(field==0x84e0) *output=s.active;
            else if(field==0x8b4d) *output=s.maxUnits;
            else if(field==0x8069 || field==0x8919) {
                const auto found=s.textures.find(s.active-0x84c0);
                *output=found==s.textures.end()?0:(field==0x8069?static_cast<int>(found->second.name):found->second.sampler);
            } else originalInteger(field,output);
            if(field==s.failedInteger) s.error=0x0500;
        };
        glActiveTexture=[&](std::uint32_t unit) {
            require(unit>=0x84c0 && unit-0x84c0<static_cast<unsigned>(s.maxUnits),"bounded temporary raw active unit");
            s.active=static_cast<int>(unit); ++s.activeChanges;
        };
        glGetTexParameteriv=[&](std::uint32_t target,std::uint32_t field,int* output) {
            require(target==0x0de1 && s.textures.count(s.active-0x84c0)!=0,"haze metadata reads actual bound 2D texture");
            const auto& t=s.textures.at(s.active-0x84c0);
            switch(field) {
                case 0x2801:*output=t.min;break; case 0x2800:*output=t.mag;break;
                case 0x2802:*output=t.s;break; case 0x2803:*output=t.t;break;
                case 0x813c:*output=t.base;break; case 0x884c:*output=t.compare;break;
                case 0x8e42:*output=t.swizzle;break;
                default:require(false,"known haze texture metadata query");
            }
            if(s.failedTextureField=="parameters") s.error=0x0502;
        };
        glGetTexParameterfv=[&](std::uint32_t target,std::uint32_t field,float* output) {
            require(target==0x0de1&&field==0x84fe,"only supported effective anisotropy queried");
            *output=s.textures.at(s.active-0x84c0).anisotropy;
        };
        glGetTexLevelParameteriv=[&](std::uint32_t target,int level,std::uint32_t field,int* output) {
            require(target==0x0de1&&level==0&&(field==0x1000||field==0x1001),"only bound mip-zero dimensions queried, no pixel readback");
            const auto& t=s.textures.at(s.active-0x84c0); *output=field==0x1000?t.width:t.height;
            if(s.failedTextureField=="level") s.error=0x0502;
        };
    }
};
}

int main()
{
    using namespace firedodo_native;
    HazeApiState source; HazeApi api(source); WaterHazeParameters parameters; WaterHazeDrawState raster;
    std::string diagnostic;
    const auto reset=[&]() { source=HazeApiState{}; parameters.density=999; raster.mvp.fill(99); diagnostic="stale"; };
    const auto capture=[&]() { return captureWaterHazeDrawState(api,97,{32,24},303,404,parameters,raster,diagnostic,true,true); };
    const auto reject=[&](const char* expected) {
        require(!capture(),std::string("haze rejects ")+expected);
        require(diagnostic==expected,"specific haze failure diagnostic: "+diagnostic);
        require(parameters.density==0 && parameters.waterPlane==std::array<float,4>{} &&
            raster.mvp==WaterHazeDrawState{}.mvp && source.active==0x84c0+7,
            "all failure outputs clear atomically and restore original active texture unit");
    };
    reset(); require(capture(),"actual linked above-water haze state captured");
    require(parameters.enabled&&parameters.aboveWater==1&&parameters.density==4&&parameters.ks==.7f&&
        parameters.waterPlane==std::array<float,4>{{0,0,1,2}}&&parameters.fogColor==std::array<float,4>{{.2f,.4f,.6f,.8f}},
        "exact effective fog fields owned without deriving environment defaults");
    require(parameters.inverseProjection==std::array<float,16>{{2,1,0,5,0,3,1,6,0,0,4,7,0,0,0,1}}&&
        raster.mvp==std::array<float,16>{{2,1,0,5,0,3,1,6,0,0,2,4,0,0,0,1}},
        "independent asymmetric matrix oracle distinguishes GL inverse transpose from D3D caster half-Z remap");
    require(source.floatReads==6&&source.locationQueries==std::vector<std::string>{"above_water","inv_proj","waterPlane",
        "waterFogColor","waterFogDensity","waterFogKS","modelview_projection_matrix","depthMap","exclusionTex"}&&
        source.active==0x84c0+7&&source.activeChanges==3&&parameters.depthSampler.filter==WaterSceneFilter::Point,
        "only active stock haze inputs queried; both sampler units observed then original raw active unit restored");
    const auto owned=parameters; source.uniform("waterFogColor").values[0]=99;
    require(parameters.fogColor==owned.fogColor,"haze uniforms own values after caller mutation");

    reset(); source.uniform("above_water").values[0]=-1; source.enabled[0x0b71]=false;
    source.enabled[0x0b44]=true; source.integers[0x0b45]=0x0404; source.integers[0x0b46]=0x0900;
    source.enabled[0x864f]=true; source.uniform("modelview_projection_matrix").values.assign(16,0);
    source.textures[2].min=source.textures[2].mag=0x2601; source.textures[5].s=0x2901; source.textures[5].t=0x8370;
    require(capture()&&parameters.aboveWater==-1&&raster.cullEnabled&&raster.cullFace==0x0404&&raster.frontFace==0x0900&&
        raster.depthClamp&&parameters.depthSampler.filter==WaterSceneFilter::Linear&&
        parameters.exclusionSampler.u==WaterSceneAddress::Repeat&&parameters.exclusionSampler.v==WaterSceneAddress::Mirror,
        "below fullscreen captures actual raster/samplers and ignores unused singular MVP");
    reset(); source.enabled[0x0c11]=true; source.scissor={-2,-3,36,30}; source.colorMask={1,1,1,1};
    require(capture(),"full target scissor admits exact same haze coverage");
    reset(); source.uniform("inv_proj").type=0x8b52; reject("water-haze-uniform-type:inv_proj");
    require(source.floatReads==0,"wrong inverse type rejected before undersized uniform buffer read");
    reset(); source.uniform("waterFogColor").size=2; reject("water-haze-uniform-type:waterFogColor");
    reset(); source.uniform("above_water").type=0x1406; reject("water-haze-uniform-type:above_water");
    reset(); source.uniform("waterFogDensity").location=-1; reject("water-haze-uniform-location:waterFogDensity");
    reset(); source.failedUniform=2; reject("water-haze-uniform-query:inv_proj");
    reset(); source.failedActive=0; reject("water-haze-uniform-metadata");
    reset(); source.integers[0x8b8d]=98; reject("water-haze-current-program");
    reset(); source.linked=false; reject("water-haze-program-metadata");
    reset(); source.enabled[0x0be2]=false; reject("unsupported-water-haze-blend");
    reset(); source.integers[0x80c8]=0x0303; reject("unsupported-water-haze-blend");
    reset(); source.integers[0x80cb]=1; reject("unsupported-water-haze-blend");
    reset(); source.depthWrite=1; reject("unsupported-water-haze-depth-or-write-mask");
    reset(); source.enabled[0x0b71]=false; reject("unsupported-water-haze-depth-or-write-mask");
    reset(); source.integers[0x0b74]=0x0201; reject("unsupported-water-haze-depth-or-write-mask");
    reset(); source.colorMask[3]=0; reject("unsupported-water-haze-depth-or-write-mask");
    reset(); source.enabled[0x0b44]=true; reject("unsupported-water-haze-above-water-cull");
    reset(); source.enabled[0x8037]=true; reject("unsupported-water-haze-fragment-state");
    reset(); source.viewport[2]=31; reject("unsupported-water-haze-viewport");
    reset(); source.enabled[0x0c11]=true; source.scissor[0]=1; reject("unsupported-water-haze-scissor");
    reset(); source.integers[0x935c]=0x8ca2; reject("unsupported-water-haze-depth-range-or-clip-control");
    reset(); source.range[1]=.9; reject("unsupported-water-haze-depth-range-or-clip-control");
    reset(); source.uniform("exclusionTex").values[0]=16; reject("water-haze-sampler-unit:exclusionTex");
    reset(); source.textures[5].name=405; reject("water-haze-sampler-binding:exclusionTex");
    reset(); source.textures[5].sampler=17; reject("water-haze-sampler-binding:exclusionTex");
    reset(); source.textures[5].swizzle=0x1904; reject("unsupported-water-haze-sampler:exclusionTex");
    reset(); source.textures[5].height=25; reject("unsupported-water-haze-sampler:exclusionTex");
    reset(); source.textures[5].anisotropy=2; reject("unsupported-water-haze-sampler:exclusionTex");
    reset(); source.textures[2].compare=0x884e; reject("unsupported-water-haze-sampler:depthMap");
    reset(); source.textures[2].min=0x2703; reject("unsupported-water-haze-sampler:depthMap");
    reset(); source.failedTextureField="level"; reject("unsupported-water-haze-sampler:depthMap");
    reset(); source.uniform("waterFogDensity").values[0]=std::numeric_limits<float>::infinity(); reject("unsupported-water-haze-draw-state");
    reset(); source.uniform("waterPlane").values[2]=0; reject("unsupported-water-haze-draw-state");
    reset(); source.uniform("inv_proj").values.assign(16,0); reject("unsupported-water-haze-draw-state");
    reset(); source.uniform("above_water").values[0]=0; reject("unsupported-water-haze-draw-state");
    reset(); api.glGetUniformiv={}; reject("missing-water-haze-state-entry-point");

    WaterHazeSnapshot packet; WaterHazeParameters disabled; disabled.enabled=false;
    require(packet.capture({703,1,1900,1},{32,24},disabled,nullptr,0)==GrassCheck::Ready&&packet.ready()&&
        !packet.parameters().enabled&&packet.draws().empty()&&packet.identity().frame==703,
        "disabled or empty actual haze is an explicit owned frame no-op, without linked-state reads");
    require(packet.capture({0,1,1900,1},{32,24},disabled,nullptr,0)==GrassCheck::InvalidIdentity&&!packet.ready(),
        "missing frame rejects and atomically clears prior owned no-op");
    require(packet.capture({704,1,1900,1},{0,24},disabled,nullptr,0)==GrassCheck::InvalidData&&!packet.ready(),
        "invalid target extent rejects before ownership publication");
    std::cout<<"[PASS] Water haze CPU linked-state admission: active stock uniforms, independent GL inverse/D3D MVP matrices, "
        "exact blend/depth/raster and sampler metadata, active-unit restoration, atomic failure and disabled/frame admission"<<std::endl;
    return 0;
}
