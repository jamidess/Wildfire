// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_impostor_material_capture.h"
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

namespace material_observation_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void need(bool value,const char* label){++checks;if(!value){std::cerr<<"FAIL "<<label<<std::endl;std::exit(1);}}
struct Mock
{
    struct Uniform {std::string name;int size;std::uint32_t type;};
    std::vector<Uniform> uniforms{{"impostor_pbr_materials",1,0x1406},{"emissiveMap",1,0x8b5e},{"unrelated",7,0x8b52}};
    int active=0x84cb,current=41,capacity=64,limit=16,unit=5,texture=701,samplerObject=0;
    int countOverride=-1,modeLocation=6,samplerLocation=8,lengthOverride=-1;
    float selected=1;
    std::uint32_t error=0;
    std::string errorAt;
    bool throwParameters=false,failRestore=false;
    unsigned floatReads=0,intReads=0,changes=0,parameterReads=0,reflectionReads=0;
    std::vector<std::uint32_t> activated;
    std::map<std::uint32_t,int> parameters{{0x2801,0x2601},{0x2800,0x2601},{0x2802,0x8370},{0x2803,0x8370},
        {0x8e42,0x1903},{0x8e43,0x1904},{0x8e44,0x1905},{0x8e45,0x1906},{0x813c,0},{0x884c,0}};
    void inject(const char* phase){if(errorAt==phase)error=0x502;}
    void glGetIntegerv(std::uint32_t name,int* value){
        if(name==0x8b8d){*value=current;inject("current");}
        else if(name==0x84e0){*value=active;inject("active");}
        else if(name==0x8b4d){*value=limit;inject("limit");}
        else if(name==0x8069){*value=texture;inject("texture");}
        else if(name==0x8919){*value=samplerObject;inject("sampler-binding");}
        else throw std::runtime_error("unexpected integer query");
    }
    void glGetProgramiv(std::uint32_t program,std::uint32_t name,int* value){need(program==41,"only expected linked program is reflected");*value=name==0x8b86?(countOverride<0?static_cast<int>(uniforms.size()):countOverride):capacity;inject("program");}
    void glGetActiveUniform(std::uint32_t program,std::uint32_t at,int room,int* length,int* size,std::uint32_t* type,char* name){
        need(program==41&&at<uniforms.size(),"bounded active-uniform query");++reflectionReads;const auto& value=uniforms[at];
        *length=lengthOverride<0?static_cast<int>(value.name.size()):lengthOverride;*size=value.size;*type=value.type;
        if(static_cast<int>(value.name.size())<room)std::copy(value.name.c_str(),value.name.c_str()+value.name.size()+1,name);inject("reflection");
    }
    int glGetUniformLocation(std::uint32_t program,const char* name){need(program==41,"locations belong to actual linked program");inject("location");return std::strcmp(name,"impostor_pbr_materials")==0?modeLocation:samplerLocation;}
    void glGetUniformfv(std::uint32_t program,int location,float* value){need(program==41&&location==6,"float read uses reflected scalar location");++floatReads;*value=selected;inject("float");}
    void glGetUniformiv(std::uint32_t program,int location,int* value){need(program==41&&location==8,"integer read uses reflected sampler location");++intReads;*value=unit;inject("integer");}
    void glActiveTexture(std::uint32_t value){++changes;active=static_cast<int>(value);activated.push_back(value);if(failRestore&&changes==2)error=0x502;else inject("select");}
    void glGetTextureParameteriv(std::uint32_t name,std::uint32_t field,int* value){need(name==701,"parameters belong to the proven emissive image");++parameterReads;if(throwParameters)throw std::runtime_error("query exception");*value=parameters.at(field);inject("parameter");}
    std::uint32_t glGetError(){const auto value=error;error=0;return value;}
};
static bool observe(Mock& api,std::string& reason,std::uint32_t program=41,std::uint32_t expected=701){return captureImpostorMainMaterialState(api,program,expected,reason);}
static void rejected(const std::function<void(Mock&)>& mutate,bool beforeReads,const char* label)
{
    Mock api;mutate(api);const auto original=api.active;std::string reason="previous";
    need(!observe(api,reason),label);need(!reason.empty()&&reason!="previous","failure replaces diagnostic");need(api.active==original,"every failure restores or preserves original active unit");
    if(beforeReads)need(api.floatReads==0&&api.intReads==0,"unsafe reflected type/count never reaches uniform read");
}
static void run()
{
    for(int original:{0x84c0,0x84c5,0x84cb,0x84cf})for(int samplerUnit:{0,5,15}){
        Mock api;api.active=original;api.unit=samplerUnit;std::string reason="previous";need(observe(api,reason),"exact full-plane material state admitted");need(reason.empty(),"success clears diagnostic");
        need(api.active==original&&api.changes==2&&api.activated.front()==0x84c0u+static_cast<unsigned>(samplerUnit),"success selects exact sampler and restores original unit");
        need(api.floatReads==1&&api.intReads==1&&api.parameterReads==10,"only reflected scalar/sampler and all ten image parameters read");
    }
    {Mock api;std::string reason;need(!observe(api,reason,0)&&api.floatReads==0&&api.changes==0,"missing program refused before GL state mutation");need(!observe(api,reason,41,0)&&api.floatReads==0&&api.changes==0,"missing expected image refused before GL reads");}
    rejected([](Mock& a){a.current=0;},true,"missing current program");rejected([](Mock& a){a.current=42;},true,"different current program");
    for(int count:{0,1,16385})rejected([=](Mock& a){a.countOverride=count;},true,"invalid reflection count");
    for(int capacity:{0,4097})rejected([=](Mock& a){a.capacity=capacity;},true,"invalid reflection name capacity");
    rejected([](Mock& a){a.uniforms.erase(a.uniforms.begin());},true,"missing material switch");
    rejected([](Mock& a){a.uniforms.erase(a.uniforms.begin()+1);},true,"missing emissive sampler");
    for(unsigned field=0;field<2;++field){
        rejected([=](Mock& a){a.uniforms[field].size=2;},true,"array size cannot overwrite scalar buffer");
        rejected([=](Mock& a){a.uniforms[field].size=0;},true,"empty uniform is not scalar");
        rejected([=](Mock& a){a.uniforms[field].name+="[0]";},true,"array spelling cannot alias scalar proof");
        rejected([=](Mock& a){a.uniforms[field].type=field?0x1406u:0x8b52u;},true,"wrong scalar or sampler type rejected before read");
        rejected([=](Mock& a){a.uniforms.push_back(a.uniforms[field]);},true,"duplicate reflected field rejected");
    }
    rejected([](Mock& a){a.modeLocation=-1;},true,"mode location absent");rejected([](Mock& a){a.samplerLocation=-1;},true,"sampler location absent");
    rejected([](Mock& a){a.lengthOverride=0;},true,"empty reflected name");rejected([](Mock& a){a.lengthOverride=a.capacity;},true,"truncated reflected name");
    for(float mode:{0.f,-1.f,2.f,(std::numeric_limits<float>::infinity)(),-(std::numeric_limits<float>::infinity)(),(std::numeric_limits<float>::quiet_NaN)()})rejected([=](Mock& a){a.selected=mode;},false,"only finite exact mode one admitted");
    for(int unit:{-1,16,99})rejected([=](Mock& a){a.unit=unit;},false,"sampler unit range");
    rejected([](Mock& a){a.limit=0;},false,"missing hardware unit limit");rejected([](Mock& a){a.active=0x84bf;},false,"original active unit underflow");rejected([](Mock& a){a.active=0x84d0;},false,"original active unit overflow");
    for(int texture:{0,-1,700})rejected([=](Mock& a){a.texture=texture;},false,"missing or different emissive image");
    rejected([](Mock& a){a.samplerObject=7;},false,"foreign sampler object refused");
    for(const auto& parameter:Mock{}.parameters)rejected([=](Mock& a){a.parameters[parameter.first]=parameter.second+1;},false,"noncanonical filter wrap swizzle base or comparison state refused");
    for(const char* phase:{"current","program","reflection","location"})rejected([=](Mock& a){a.errorAt=phase;},true,"early GL error rejected before uniform reads");
    for(const char* phase:{"float","integer","active","limit","select","texture","sampler-binding","parameter"})rejected([=](Mock& a){a.errorAt=phase;},false,"GL query error preserves active unit");
    rejected([](Mock& a){a.throwParameters=true;},false,"exception restores active texture unit");rejected([](Mock& a){a.failRestore=true;},false,"restore GL error refuses proof");
    std::cout<<"PASS impostor material GL observation CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
}
int main(){material_observation_test::run();}
