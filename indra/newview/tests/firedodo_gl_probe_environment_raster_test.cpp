// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#endif
#include <GL/gl.h>
#include <GL/glext.h>
#include "../firedodo_gl_probe_environment_raster.h"
#include <algorithm>
#include <array>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
#include <utility>

namespace environment_raster_test
{
using namespace firedodo_native;
unsigned checks=0;
void need(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
struct Observation {Id frame=91;Extent extent{256,128};};
struct State
{
    int program=71,depth=0x0203,cull=0x0405,front=0x0901;
    std::array<int,2> modes{{GL_FILL,GL_FILL}};
    int profile=GL_CONTEXT_COMPATIBILITY_PROFILE_BIT;
    unsigned polygonWrites=0;
    bool poisonCoreTail=false;
    std::array<int,4> viewport{{0,0,256,128}};
    unsigned char write=1;
    std::array<double,2> range{{0.,1.}};
    int provoking=0x8e4e,origin=0x8ca1,clip=0x935e;
    std::set<std::uint32_t> enabled{0x0b71,0x0b44};
    std::array<std::array<unsigned char,4>,4> masks{{{{1,1,1,1}},{{1,1,1,1}},{{1,1,1,1}},{{1,1,1,1}}}};
    unsigned error=0,queries=0;
    std::uint32_t errorToken=0;
    bool throws=false;
};
struct Api
{
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<void(std::uint32_t,double*)> glGetDoublev;
    std::function<void(std::uint32_t,unsigned,unsigned char*)> glGetBooleani_v;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    std::function<unsigned()> glGetError;
};
Api api(State& state)
{
    Api out;
    out.glGetIntegerv=[&](std::uint32_t token,int* value){
        ++state.queries;if(state.throws)throw std::runtime_error("query failure");
        switch(token){
        case 0x8b8d:*value=state.program;break;case 0x0b74:*value=state.depth;break;
        case 0x0b45:*value=state.cull;break;case 0x0b46:*value=state.front;break;
        case GL_POLYGON_MODE:
            value[0]=state.modes[0];++state.polygonWrites;
            // Core GL exposes a single shared polygon-mode enum. Compatibility
            // exposes distinct front/back modes. Do not invent a core slot1.
            if(!(state.profile&GL_CONTEXT_CORE_PROFILE_BIT)){value[1]=state.modes[1];++state.polygonWrites;}
            else if(state.poisonCoreTail)value[1]=0xDEAD;
            break;
        case GL_CONTEXT_PROFILE_MASK:*value=state.profile;break;
        case 0x0ba2:std::copy(state.viewport.begin(),state.viewport.end(),value);break;
        case 0x8e4f:*value=state.provoking;break;case 0x935c:*value=state.origin;break;
        case 0x935d:*value=state.clip;break;default:throw std::runtime_error("unexpected integer query");}
        if(token==state.errorToken)state.error=0x0502;};
    out.glGetBooleanv=[&](std::uint32_t token,unsigned char* value){
        ++state.queries;if(token!=0x0b72)throw std::runtime_error("unexpected boolean query");*value=state.write;};
    out.glGetDoublev=[&](std::uint32_t token,double* value){
        ++state.queries;if(token!=0x0b70)throw std::runtime_error("unexpected depth range query");
        std::copy(state.range.begin(),state.range.end(),value);};
    out.glGetBooleani_v=[&](std::uint32_t token,unsigned target,unsigned char* value){
        ++state.queries;if(token!=0x0c23 || target>=4)throw std::runtime_error("unexpected target mask query");
        std::copy(state.masks[target].begin(),state.masks[target].end(),value);
        if(token==state.errorToken)state.error=0x0502;};
    out.glIsEnabled=[&](std::uint32_t token){++state.queries;return static_cast<unsigned char>(state.enabled.count(token)!=0);};
    out.glGetError=[&](){++state.queries;return state.error;};return out;
}
bool capture(State& state,const Observation* source,unsigned program=71,Id frame=91,std::string* diagnostic=nullptr)
{auto read=api(state);return captureProbeEnvironmentRaster(read,program,source,frame,diagnostic);}
void actorRouting()
{
    State state;Observation sameLevel;
    const Observation* localPbr=nullptr;
    std::string diagnostic;
    need(!capture(state,localPbr,71,91,&diagnostic) && diagnostic=="source-camera-absent",
        "absent local PBR collector remains unavailable to grass/tree wrapper with an exact reason");
    need(state.queries==0,"absent source fails before any raster query");
    need(capture(state,&sameLevel,71,91,&diagnostic) && diagnostic.empty(),
        "same-level default terrain uses its own observed source camera without a local PBR collector");
    Observation otherLocal;otherLocal.extent={1024,1024};localPbr=&otherLocal;
    need(!capture(state,localPbr,71,91,&diagnostic) && diagnostic=="viewport",
        "another local collector extent cannot replace the actual terrain source viewport");
    need(capture(state,&sameLevel),"unrelated local collector does not affect explicit same-level source admission");
    Observation local;need(capture(state,&local),"existing local grass/tree source raster remains admitted");
    for(const auto frame:{Id(0),Id(90),invalidCompletion})
    {auto stale=sameLevel;stale.frame=frame;need(!capture(state,&stale,71,91,&diagnostic) && diagnostic=="source-frame",
        "stale or invalid source actor frame rejected with a scope diagnostic");}
    need(!capture(state,&sameLevel,71,0) && !capture(state,&sameLevel,71,invalidCompletion),"invalid current frame rejected");
    for(const auto extent:{Extent{0,128},Extent{256,0},Extent{16385,128},Extent{256,16385}})
    {auto bad=sameLevel;bad.extent=extent;need(!capture(state,&bad,71,91,&diagnostic) && diagnostic=="source-extent",
        "invalid observed source extent rejected with a shape diagnostic");}
}
void strictRaster()
{
    const Observation source;
    const auto reject=[&](const std::function<void(State&)>& change,const std::string& expected,const char* message){
        State bad;change(bad);std::string diagnostic;
        need(!capture(bad,&source,71,91,&diagnostic) && diagnostic==expected,message);};
    State state;std::string diagnostic;need(!capture(state,&source,0,91,&diagnostic) && diagnostic=="program-missing",
        "missing expected shader rejected");
    reject([](State& s){++s.program;},"program","different currently bound program rejected");
    reject([](State& s){s.depth=0x0201;},"depth-lequal","LESS cannot impersonate source LEQUAL");
    reject([](State& s){s.write=0;},"depth-write","disabled depth writes rejected");
    reject([](State& s){s.cull=0x0404;},"cull-back","front culling rejected");
    reject([](State& s){s.front=0x0900;},"front-ccw","clockwise front winding rejected");
    for(std::uint32_t capability:{0x0b71u,0x0b44u})
        reject([&](State& s){s.enabled.erase(capability);},capability==0x0b71?"depth-test":"cull-enabled",
            "required depth test and back-face culling stay enabled");
    const std::array<std::pair<std::uint32_t,const char*>,5> unsupported{{
        {0x0be2,"blend-enabled"},{0x0b90,"stencil-enabled"},{0x8037,"polygon-offset"},
        {0x864f,"depth-clamp"},{0x8c89,"rasterizer-discard"}}};
    for(const auto& capability:unsupported)
        reject([&](State& s){s.enabled.insert(capability.first);},capability.second,
            "unsupported blend/stencil/offset/clamp/discard rejected with distinct diagnostics");
    for(unsigned plane=0;plane<8;++plane)
        reject([&](State& s){s.enabled.insert(0x3000+plane);},"clip-distance-"+std::to_string(plane),"every enabled clip plane rejected");
    for(unsigned side=0;side<2;++side)
        reject([&](State& s){s.modes[side]=0x1b01;},"polygon-fill","both polygon faces retain solid fill");
    for(unsigned bound=0;bound<2;++bound)
        reject([&](State& s){s.range[bound]=.25;},"depth-range","source depth range remains exactly zero to one");
    for(unsigned lane=0;lane<4;++lane)
        reject([&](State& s){++s.viewport[lane];},"viewport","all four actual viewport values must match selected source");
    reject([](State& s){s.provoking=0x8e4d;},"provoking-last","first-vertex provoking convention rejected");
    reject([](State& s){s.origin=0x8ca2;},"clip-origin-lower-left","upper-left GL clip origin rejected");
    reject([](State& s){s.clip=0x935f;},"clip-depth-negative-one-to-one","zero-to-one GL clip domain rejected");
    for(unsigned target=0;target<4;++target)for(unsigned lane=0;lane<4;++lane)
        reject([&](State& s){s.masks[target][lane]=0;},"color-mask-"+std::to_string(target)+"-"+std::to_string(lane),
            "every RGBA channel on all four MRTs remains writable");
    reject([](State& s){s.error=0x0500;},"upstream-gl-error","upstream GL error cannot pass raster admission");
    reject([](State& s){s.errorToken=0x8b8d;},"raster-query-error","initial raster queries surface GL errors");
    reject([](State& s){s.errorToken=0x935c;},"clip-or-mask-query-error","clip-domain queries surface GL errors");
    reject([](State& s){s.errorToken=0x0c23;},"clip-or-mask-query-error","MRT-mask queries surface GL errors");
    reject([](State& s){s.throws=true;},"query-exception","observer exceptions fail closed");
    for(unsigned entry=0;entry<6;++entry)
    {
        State bad;auto read=api(bad);
        if(entry==0)read.glGetIntegerv={};if(entry==1)read.glGetBooleanv={};
        if(entry==2)read.glGetDoublev={};if(entry==3)read.glGetBooleani_v={};
        if(entry==4)read.glIsEnabled={};if(entry==5)read.glGetError={};
        std::string detail;
        need(!captureProbeEnvironmentRaster(read,71,&source,91,&detail) && bad.queries==0 && detail=="missing-api",
            "missing observer entrypoint rejected before calls with a diagnostic");
    }
}
void polygonProfiles()
{
    static_assert(GL_POLYGON_MODE==0x0B40 && GL_FILL==0x1B02 && GL_LINE==0x1B01 && GL_POINT==0x1B00,
        "fixture uses actual SDK GL polygon names and values rather than mirrored observer literals");
    static_assert(GL_CONTEXT_PROFILE_MASK==0x9126 && GL_CONTEXT_CORE_PROFILE_BIT==1 &&
        GL_CONTEXT_COMPATIBILITY_PROFILE_BIT==2,"actual bundled GL extension profile enum definitions");
    const Observation source;
    State core;core.profile=GL_CONTEXT_CORE_PROFILE_BIT;core.modes[1]=GL_LINE;
    std::string diagnostic;
    need(capture(core,&source,71,91,&diagnostic) && diagnostic.empty() && core.polygonWrites==1,
        "real core one-enum FILL write leaves slot1 untouched and still admits the actual filled source");
    core=State{};core.profile=GL_CONTEXT_CORE_PROFILE_BIT;core.poisonCoreTail=true;
    need(capture(core,&source) && core.polygonWrites==1,
        "unused core polygon storage cannot reject valid FILL even when independently poisoned");
    for(const int mode:{GL_LINE,GL_POINT})
    {
        State bad;bad.profile=GL_CONTEXT_CORE_PROFILE_BIT;bad.modes[0]=mode;
        need(!capture(bad,&source,71,91,&diagnostic) && diagnostic=="polygon-fill" && bad.polygonWrites==1,
            "actual core single-enum LINE and POINT remain rejected without inventing a back mode");
    }
    State compatible;compatible.profile=GL_CONTEXT_COMPATIBILITY_PROFILE_BIT;
    need(capture(compatible,&source) && compatible.polygonWrites==2,
        "actual compatibility FILL query writes both independent polygon-mode values");
    for(unsigned face=0;face<2;++face)for(const int mode:{GL_LINE,GL_POINT})
    {
        State bad;bad.profile=GL_CONTEXT_COMPATIBILITY_PROFILE_BIT;bad.modes[face]=mode;
        need(!capture(bad,&source,71,91,&diagnostic) && diagnostic=="polygon-fill" && bad.polygonWrites==2,
            "compatibility front or back LINE and POINT remain strict despite the other filled face");
    }
    State queryError;queryError.profile=GL_CONTEXT_CORE_PROFILE_BIT;queryError.errorToken=GL_CONTEXT_PROFILE_MASK;
    need(!capture(queryError,&source,71,91,&diagnostic) && diagnostic=="raster-query-error",
        "actual profile query GL error fails closed before deriving effective polygon modes");
}
}
int main()
{
    try{environment_raster_test::actorRouting();environment_raster_test::strictRaster();environment_raster_test::polygonProfiles();
        std::cout<<"PASS probe environment raster CPU="<<environment_raster_test::checks<<" GPUExecuted=0 GLContexts=0"<<std::endl;return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<std::endl;return 1;}
}
