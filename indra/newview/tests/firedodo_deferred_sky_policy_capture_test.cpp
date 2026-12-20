// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_deferred_sky_policy_capture.h"
#include <array>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <limits>

namespace
{
using firedodo_native::DeferredSkyColorPolicy;
using firedodo_native::captureDeferredSkyColorPolicy;
struct DeferredApiState
{
    int current=7,linked=1;
    float scale=2.f;
    int classic=0;
    std::array<unsigned,2> types{{0x1406,0x1404}};
    std::array<int,2> sizes{{1,1}},locations{{3,8}};
    std::array<bool,2> inactive{{false,false}};
    unsigned error=0,queries=0,floatReads=0,intReads=0;
    int failAt=0;
} state;
unsigned checks=0;
void require(bool good,const char* message)
{
    ++checks;
    if(!good) { std::cerr<<"[FAIL] "<<message<<std::endl; std::exit(1); }
}
void errorAt(int query) { if(state.failAt==query) state.error=0x0502; }
void integer(unsigned pname,int* value)
{
    ++state.queries;
    if(pname!=0x8b8d) state.error=0x0500;
    *value=state.current; errorAt(1);
}
void program(unsigned,unsigned pname,int* value)
{
    ++state.queries;
    if(pname!=0x8b82) state.error=0x0500;
    *value=state.linked; errorAt(2);
}
int field(const char* name)
{
    return !std::strcmp(name,"sky_hdr_scale")?0:!std::strcmp(name,"classic_mode")?1:-1;
}
void indices(unsigned,int count,const char* const* names,unsigned* result)
{
    ++state.queries;
    for(int n=0;n<count;++n)
    {
        const int index=field(names[n]);
        result[n]=index<0 || state.inactive[static_cast<unsigned>(index)]?0xffffffffu:
            static_cast<unsigned>(index);
    }
    errorAt(3);
}
void metadata(unsigned,int count,const unsigned* index,unsigned pname,int* value)
{
    ++state.queries;
    for(int n=0;n<count;++n)
    {
        if(index[n]>=2 || (pname!=0x8a37 && pname!=0x8a38))
            { state.error=0x0500; value[n]=0; }
        else value[n]=pname==0x8a37?static_cast<int>(state.types[index[n]]):state.sizes[index[n]];
    }
    errorAt(4);
}
int location(unsigned,const char* name)
{
    ++state.queries; errorAt(5);
    const int index=field(name);
    return index>=0?state.locations[static_cast<unsigned>(index)]:-1;
}
void floatUniform(unsigned,int where,float* value)
{
    ++state.queries; ++state.floatReads;
    if(where!=state.locations[0]) state.error=0x0502;
    *value=state.scale; errorAt(6);
}
void intUniform(unsigned,int where,int* value)
{
    ++state.queries; ++state.intReads;
    if(where!=state.locations[1]) state.error=0x0502;
    *value=state.classic; errorAt(7);
}
unsigned error()
{
    const unsigned value=state.error; state.error=0; return value;
}
struct Api
{
    decltype(&integer) glGetIntegerv=&integer;
    decltype(&program) glGetProgramiv=&program;
    decltype(&indices) glGetUniformIndices=&indices;
    decltype(&metadata) glGetActiveUniformsiv=&metadata;
    decltype(&location) glGetUniformLocation=&location;
    decltype(&floatUniform) glGetUniformfv=&floatUniform;
    decltype(&intUniform) glGetUniformiv=&intUniform;
    decltype(&error) glGetError=&error;
};
bool cleared(const DeferredSkyColorPolicy& value)
{
    return !value.frameId && !value.extent.width && !value.extent.height &&
        value.skyHdrScale==1.f && value.classicMode==0;
}
}

int main()
{
    Api api;
    DeferredSkyColorPolicy policy;
    std::string diagnostic;
    const auto capture=[&] { return captureDeferredSkyColorPolicy(api,7,42,{320,180},policy,diagnostic); };
    require(capture() && policy.frameId==42 && policy.extent.width==320 && policy.extent.height==180 &&
        policy.skyHdrScale==2.f && policy.classicMode==0 && policy.scale()==2.f && diagnostic.empty(),
        "actual modern soften policy owns scale2, rather than unity inferred from inactive sky shader uniform");
    require(state.current==7 && state.floatReads==1 && state.intReads==1,
        "valid observation reads each typed scalar once and preserves current program");
    state.classic=1;
    require(capture() && policy.deferredScale()==1.1f && policy.scale()==2.2f,
        "classic applies source outer1.1 after sky HDR scale, not before sRGB decode");
    state.classic=3;
    require(capture() && policy.deferredScale()==1.1f,
        "effective integer follows actual shader greater-than-zero branch, not guessed bool encoding");
    state.classic=-1;
    require(capture() && policy.deferredScale()==1.f && policy.scale()==2.f,
        "nonpositive effective classic integer uses source unity final scale");
    state.scale=0;
    require(capture() && policy.valid() && policy.scale()==0,
        "linked zero sky HDR control is valid source black, not replaced with unity");
    state.scale=16; state.classic=1;
    require(capture() && policy.scale()==17.6f,
        "bounded raw16 times source classic1.1 reaches inclusive17.6 without hidden clamp");
    state={};
    require(capture(),"valid capture resets source after boundary controls");
    const auto owned=policy;
    state.scale=9; state.classic=1;
    require(owned.skyHdrScale==2 && owned.classicMode==0 && owned.scale()==2,
        "captured policy owns values after linked uniform mutation");

    const auto reject=[&](const char* expected,const char* label) {
        policy=owned;
        require(!capture() && cleared(policy) && diagnostic==expected,label);
    };
    state={}; state.error=0x0502;
    reject("deferred-sky-preexisting-gl-error","dirty GL boundary rejects explicitly instead of silently cleaning");
    require(!state.queries && !state.floatReads && !state.intReads,
        "pre-existing error performs no program or uniform queries");
    state={}; state.current=11;
    reject("deferred-sky-current-program","a different currently bound program cannot provide soften policy");
    state={}; state.linked=0;
    reject("deferred-sky-program-link","failed link rejects before uniform metadata/read");
    require(!state.floatReads && !state.intReads,"unlinked shader has no scalar buffer reads");
    for(unsigned index=0;index<2;++index)
    {
        const char* name=index?"classic_mode":"sky_hdr_scale";
        const std::string inactive=std::string("deferred-sky-uniform-inactive:")+name;
        state={}; state.inactive[index]=true;
        reject(inactive.c_str(),"actual inactive required soften scalar is not defaulted from sky settings");
        state={}; state.types[index]=index?0x1406u:0x8b52u;
        const std::string wrongType=std::string("deferred-sky-uniform-type:")+name;
        reject(wrongType.c_str(),"wrong float-vector/int type rejects before scalar destination read");
        require(!state.floatReads && !state.intReads,"both uniform shapes validated before either scalar read");
        state={}; state.sizes[index]=2;
        reject(wrongType.c_str(),"active uniform array cannot overrun scalar buffer");
        require(!state.floatReads && !state.intReads,"array shape failure performs no value reads");
        state={}; state.locations[index]=-1;
        const std::string wrongLocation=std::string("deferred-sky-uniform-location:")+name;
        reject(wrongLocation.c_str(),"missing actual location rejects atomically");
    }
    for(int fail=1;fail<=7;++fail)
    {
        state={}; state.failAt=fail; policy=owned;
        require(!capture() && cleared(policy) && !diagnostic.empty(),
            "query failures at current/link/metadata/location/scalar stages reject atomically");
    }
    for(float scale:{-1.f,16.01f,(std::numeric_limits<float>::quiet_NaN)(),
        (std::numeric_limits<float>::infinity)(),-(std::numeric_limits<float>::infinity)()})
    {
        state={}; state.scale=scale;
        reject("unsupported-deferred-sky-color-policy","unsupported finite/nonfinite linked scale rejects without clamp");
    }
    state={};
    Api unavailable=api; unavailable.glGetActiveUniformsiv=nullptr; policy=owned;
    require(!captureDeferredSkyColorPolicy(unavailable,7,42,{320,180},policy,diagnostic) && cleared(policy) &&
        diagnostic=="missing-deferred-sky-policy-entry-point" && !state.queries,
        "missing reflection entry point rejects before any GL query");
    for(auto frame:{firedodo_native::Id(0),firedodo_native::invalidCompletion})
    {
        policy=owned;
        require(!captureDeferredSkyColorPolicy(api,7,frame,{320,180},policy,diagnostic) && cleared(policy) && !state.queries,
            "invalid frame identity rejects before observing unrelated GL shader");
    }
    policy=owned;
    require(!captureDeferredSkyColorPolicy(api,7,42,{0,180},policy,diagnostic) && cleared(policy) && !state.queries,
        "invalid extent rejects with no GL work");
    policy=owned;
    require(!captureDeferredSkyColorPolicy(api,0,42,{320,180},policy,diagnostic) && cleared(policy) && !state.queries,
        "missing source program rejects with no GL work");
    require(capture() && policy.valid() && diagnostic.empty(),"valid retry after all admission failures");
    std::cout<<"[PASS] Deferred sky policy CPU capture: actual linked scalar ownership, modern/classic/zero bounds, "
        "metadata-before-read, no GL writes, dirty/query failure rejection and retry ("<<checks<<" checks)"<<std::endl;
    return 0;
}
