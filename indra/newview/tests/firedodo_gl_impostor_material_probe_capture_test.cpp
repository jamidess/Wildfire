// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma push_macro("main")
#undef main
#define main materialProbeUnusedDefaultProbeMain
#include "firedodo_gl_impostor_probe_capture_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_gl_impostor_material_probe_capture.h"

namespace material_probe_capture_test
{
using namespace firedodo_native;
namespace old=impostor_probe_test;
static unsigned checks=0,accepted=0,rejected=0;
static void require(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
struct Api:old::Api
{
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetTextureParameteriv;
    std::function<void(std::uint32_t,std::uint32_t,float*)> glGetTextureParameterfv;
    std::function<void(std::uint32_t,int,std::uint32_t,int*)> glGetTextureLevelParameteriv;
};
struct Uniform
{
    std::string name;int type=0,size=1,block=-1,integer=0;bool present=true;
    std::array<float,16> value{};
};
struct Mock:old::Mock
{
    Api api;ImpostorMaterialDefaultProbeExpected wanted;
    std::vector<Uniform> extra;
    int radBinding=702,lookupBinding=703,radSampler=0,lookupSampler=0;
    int cubeBase=0,cubeMaxLevel=1000,cubeWrap=0x812f,cubeCompare=0,radMin=0x2703,irrMin=0x2601,mag=0x2601;
    float lodBias=0,minLod=0,maxLod=1000;
    bool wrongCubeDepth=false,missingMip=false,throwTexture=false;
    unsigned textureQueries=0;
    Uniform& field(const char* name)
    {
        for(auto& value:extra)if(value.name==name)return value;
        throw std::runtime_error("test uniform missing");
    }
    explicit Mock(bool pbr=true,bool rigged=false)
    {
        wanted.probe=expected;wanted.radianceTexture=702;wanted.radianceResolution=64;wanted.radianceCubeCount=5;
        wanted.irradianceCubeCount=3;wanted.lookupTexture=703;wanted.maxProbeLod=5;
        wanted.pbr=pbr;wanted.rigged=rigged;
        wanted.projectionGL={{2,0,0,0,0,4,0,0,0,0,-.5f,0,0,0,0,1}};
        wanted.inverseProjectionGL={{.5f,0,0,0,0,.25f,0,0,0,0,-2,0,0,0,0,1}};
        const auto add=[&](const char* name,int type,int integer=0,bool present=true)
        {Uniform value;value.name=name;value.type=type;value.integer=integer;value.present=present;extra.push_back(value);};
        add("reflectionProbes",0x900c,6);add(pbr?"brdfLut":"lightFunc",0x8b5e,7);
        add("classic_mode",0x1404);add("max_probe_lod",0x1406);field("max_probe_lod").value[0]=5;
        add("projection_matrix",0x8b5c,0,rigged);field("projection_matrix").value=wanted.projectionGL;
        add("inv_proj",0x8b5c,0,false);field("inv_proj").value=wanted.inverseProjectionGL;
        add("proj_mat",0x8b5c,0,false);field("proj_mat").value=wanted.projectionGL;
        add("cube_snapshot",0x1404,0,false);add("has_planar_mirror",0x1404,0,false);
        add("mirror_flag",0x1406);add("is_mirror",0x1406,0,false);
        for(const char* name:{"sceneMap","sceneDepth","depthMap","lightMap","shadowMap0","shadowMap1",
            "shadowMap2","shadowMap3","shadowMap4","shadowMap5","heroProbes","planarMirror"})add(name,0x8b5e,9,false);
        const auto inherited=static_cast<old::Mock&>(*this).api;
        static_cast<old::Api&>(api)=inherited;
        api.glGetUniformIndices=[this,inherited](std::uint32_t value,int count,const char* const* names,std::uint32_t* output)
        {
            inherited.glGetUniformIndices(value,count,names,output);
            for(int at=0;at<count;++at)for(unsigned index=0;index<extra.size();++index)
                if(extra[index].present && extra[index].name==names[at])output[at]=100+index;
        };
        api.glGetUniformLocation=[this,inherited](std::uint32_t value,const char* name)
        {
            const auto previous=inherited.glGetUniformLocation(value,name);
            for(unsigned at=0;at<extra.size();++at)if(extra[at].name==name)return extra[at].present?int(100+at):-1;
            return previous;
        };
        api.glGetActiveUniformsiv=[this,inherited](std::uint32_t value,int count,const std::uint32_t* indices,
            std::uint32_t property,int* output)
        {
            for(int at=0;at<count;++at)
            {
                const auto index=indices[at];
                if(index<100){inherited.glGetActiveUniformsiv(value,1,&index,property,output+at);continue;}
                step();id(value);const auto& f=extra.at(index-100);
                if(property==0x8a37)output[at]=f.type;else if(property==0x8a38)output[at]=f.size;
                else if(property==0x8a3a)output[at]=f.block;else{error=0x502;output[at]=0;}
            }
        };
        api.glGetUniformiv=[this,inherited](std::uint32_t value,int location,int* output)
        {
            if(location<100){inherited.glGetUniformiv(value,location,output);return;}
            step();id(value);*output=extra.at(std::size_t(location-100)).integer;
        };
        api.glGetUniformfv=[this,inherited](std::uint32_t value,int location,float* output)
        {
            if(location<100){inherited.glGetUniformfv(value,location,output);return;}
            step();id(value);const auto& f=extra.at(std::size_t(location-100));
            std::copy_n(f.value.data(),f.type==0x8b5c?16:1,output);
        };
        api.glGetIntegerv=[this,inherited](std::uint32_t name,int* output)
        {
            if(name==0x900a && active==0x84c0+field("reflectionProbes").integer){step();*output=radBinding;}
            else if(name==0x8069){step();*output=active==0x84c7?lookupBinding:0;}
            else if(name==0x8919 && active==0x84c0+field("reflectionProbes").integer){step();*output=radSampler;}
            else if(name==0x8919 && active==0x84c7){step();*output=lookupSampler;}
            else inherited.glGetIntegerv(name,output);
        };
        api.glGetTextureParameteriv=[this](std::uint32_t textureName,std::uint32_t name,int* output)
        {
            step();++textureQueries;if(throwTexture)throw std::runtime_error("test texture metadata exception");
            if(textureName!=wanted.radianceTexture && textureName!=wanted.probe.irradianceTexture){error=0x502;return;}
            if(name==0x2801)*output=textureName==wanted.radianceTexture?radMin:irrMin;
            else if(name==0x2800)*output=mag;else if(name==0x813c)*output=cubeBase;
            else if(name==0x813d)*output=cubeMaxLevel;else if(name==0x884c)*output=cubeCompare;
            else if(name==0x2802 || name==0x2803 || name==0x8072)*output=cubeWrap;else error=0x502;
        };
        api.glGetTextureParameterfv=[this](std::uint32_t,std::uint32_t name,float* output)
        {
            step();++textureQueries;
            if(name==0x8501)*output=lodBias;else if(name==0x813a)*output=minLod;
            else if(name==0x813b)*output=maxLod;else error=0x502;
        };
        api.glGetTextureLevelParameteriv=[this](std::uint32_t textureName,int level,std::uint32_t name,int* output)
        {
            step();++textureQueries;
            const bool rad=textureName==wanted.radianceTexture,irr=textureName==wanted.probe.irradianceTexture;
            if(!rad && !irr && textureName!=wanted.lookupTexture){error=0x502;return;}
            if(name==0x1000 || name==0x1001)*output=rad?int(wanted.radianceResolution>>level):irr?16:2;
            else if(name==0x8071)*output=int((rad?wanted.radianceCubeCount:wanted.irradianceCubeCount)*6)+(wrongCubeDepth?1:0);
            else error=0x502;
            if(missingMip && rad && level==int(wanted.maxProbeLod))*output=0;
        };
    }
};
static ImpostorMaterialDefaultProbeObservation seed;
static void pass(Mock& mock)
{
    ImpostorMaterialDefaultProbeObservation value;std::string diagnostic;const auto original=mock.active;
    const bool ok=captureImpostorMaterialDefaultProbeBindings(mock.api,Mock::program,mock.wanted,value,diagnostic);
    if(!ok)std::cerr<<diagnostic<<std::endl;
    require(ok && value.valid() && diagnostic.empty(),"complete dual-role modern material source observation passes");
    require(mock.active==original && mock.payloadReads==5 && mock.textureQueries>0,
        "metadata-only source observation restores texture unit and owns exactly five scalar UBO reads");
    require(value.pbr==mock.wanted.pbr && value.rigged==mock.wanted.rigged &&
        value.hasProjection==mock.wanted.rigged,"optional source projection follows actual linked consumption");
    seed=value;++accepted;
}
static void fail(Mock& mock)
{
    auto result=seed;std::string diagnostic;const auto original=mock.active;
    require(!captureImpostorMaterialDefaultProbeBindings(mock.api,Mock::program,mock.wanted,result,diagnostic) &&
        !result.valid() && !result.captured && !diagnostic.empty(),"malformed source metadata clears old successful observation");
    require(mock.active==original,"all invalid or throwing metadata paths restore the active texture unit");++rejected;
}
static void run()
{
    for(bool pbr:{false,true})for(bool rigged:{false,true}){Mock value(pbr,rigged);pass(value);}
    {Mock value;value.rangeSize=0;pass(value);}
    {Mock value(false,true);value.field("inv_proj").present=true;value.field("proj_mat").present=true;
        value.field("cube_snapshot").present=true;value.field("has_planar_mirror").present=true;pass(value);}
    for(unsigned mutation=0;mutation<33;++mutation)
    {
        Mock value;
        switch(mutation)
        {
        case 0:value.radBinding=999;break;case 1:value.lookupBinding=999;break;
        case 2:value.radSampler=1;break;case 3:value.lookupSampler=1;break;
        case 4:value.field("reflectionProbes").type=0x8b60;break;
        case 5:value.field("brdfLut").size=2;break;
        case 6:value.field("classic_mode").integer=1;break;
        case 7:value.field("max_probe_lod").value[0]=4;break;
        case 8:value.field("cube_snapshot").present=true;value.field("cube_snapshot").integer=1;break;
        case 9:value.field("mirror_flag").value[0]=1;break;
        case 10:value.field("inv_proj").present=true;value.field("inv_proj").value[0]=1;break;
        case 11:value.field("projection_matrix").present=true;value.field("projection_matrix").type=0x8b5b;break;
        case 12:value.wrongCubeDepth=true;break;case 13:value.missingMip=true;break;
        case 14:value.cubeBase=1;break;case 15:value.cubeMaxLevel=4;break;
        case 16:value.cubeWrap=0x2901;break;case 17:value.radMin=0x2600;break;
        case 18:value.irrMin=0x2600;break;case 19:value.mag=0x2600;break;
        case 20:value.lodBias=.25f;break;case 21:value.minLod=1;break;case 22:value.maxLod=4;break;
        case 23:{const std::int32_t hero=1;value.put(49244,hero);break;}
        case 24:value.wanted.probe.index[2]=1;break;
        case 25:value.wanted.projectionGL={};break;
        case 26:value.rangeSize=49244;break;case 27:value.throwTexture=true;break;
        case 28:value.api.glGetTextureParameteriv={};break;
        case 29:value.field("reflectionProbes").integer=32;break;
        case 30:value.field("brdfLut").present=false;break;
        case 31:value.field("classic_mode").type=0x8b56;break;
        default:value.cubeCompare=0x884e;break;
        }
        fail(value);
    }
    for(const char* name:{"sceneMap","sceneDepth","depthMap","lightMap","shadowMap0","shadowMap1",
        "shadowMap2","shadowMap3","shadowMap4","shadowMap5","heroProbes","planarMirror"})
    {Mock value;value.field(name).present=true;fail(value);require(value.payloadReads==0,"unowned linked sampler rejects before UBO reads");}
    Mock complete;pass(complete);const auto calls=complete.calls;
    for(unsigned at=1;at<=calls;++at){Mock value;value.errorAt=at;fail(value);}
    std::cout<<"[PASS] Modern material source probe observer CPU checks="<<checks<<" captures="<<accepted
        <<" rejections="<<rejected<<" nativeDevices=0 GLContexts=0 imageReads=0"<<std::endl;
}
}
int main()
{
    try{material_probe_capture_test::run();return 0;}
    catch(const std::exception& error){std::cerr<<"[FAIL] "<<error.what()<<std::endl;return 1;}
}
