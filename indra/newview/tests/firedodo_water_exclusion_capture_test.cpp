// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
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

namespace
{
unsigned checks=0;
void require(bool ok,const std::string& message)
{
    ++checks;
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
struct Uniform
{
    std::string name;
    std::uint32_t type=0;
    int size=1,location=0;
    std::vector<float> values;
};
struct ExclusionApiState
{
    // Only the two uniforms retained by linked simpleNoAtmosV/simpleColorF.
    std::vector<Uniform> uniforms{
        {"modelview_projection_matrix",0x8b5c,1,3,{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}},
        {"color",0x8b52,1,7,{1,1,1,1}}};
    std::map<std::uint32_t,int> integers{{0x8b8d,97},{0x9126,1},{0x0b74,0x0203},
        {0x0b45,0x0405},{0x0b46,0x0901},{0x935c,0x8ca1},{0x935d,0x935e}};
    std::map<std::uint32_t,bool> enabled{{0x0b71,true}};
    std::array<int,4> viewport{{0,0,32,24}},scissor{{0,0,32,24}};
    std::array<int,2> polygon{{0x1b02,0xdead}}; // Core only writes the first GL_POLYGON_MODE result.
    std::array<double,2> range{{0,1}};
    std::array<unsigned char,4> colorMask{{1,1,1,1}};
    unsigned char depthWrite=1;
    bool linked=true;
    std::uint32_t error=0,failedInteger=0;
    int failedActive=-1,failedUniform=-1;
    std::vector<std::string> locationQueries;
    unsigned floatReads=0,clipControlReads=0;
};
struct Api
{
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetProgramiv;
    std::function<void(std::uint32_t,std::uint32_t,int,int*,int*,std::uint32_t*,char*)> glGetActiveUniform;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,double*)> glGetDoublev;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    std::function<std::uint32_t()> glGetError;

    explicit Api(ExclusionApiState& s)
    {
        glGetProgramiv=[&](std::uint32_t program,std::uint32_t field,int* output) {
            require(program==97,"query the actual linked program");
            if(field==0x8b82) *output=s.linked?1:0;
            else if(field==0x8b86) *output=static_cast<int>(s.uniforms.size());
            else if(field==0x8b87) *output=128;
            else require(false,"unexpected program metadata query");
        };
        glGetActiveUniform=[&](std::uint32_t program,std::uint32_t index,int capacity,
            int* length,int* size,std::uint32_t* type,char* name) {
            require(program==97 && index<s.uniforms.size(),"bounded actual linked uniform metadata");
            const auto& u=s.uniforms[index];
            require(capacity>static_cast<int>(u.name.size()),"name buffer has room for terminator");
            *length=static_cast<int>(u.name.size()); *size=u.size; *type=u.type;
            std::memcpy(name,u.name.c_str(),u.name.size()+1);
            if(static_cast<int>(index)==s.failedActive) s.error=0x0502;
        };
        glGetUniformLocation=[&](std::uint32_t program,const char* name) {
            require(program==97,"uniform location uses actual linked program");
            s.locationQueries.emplace_back(name);
            const auto u=std::find_if(s.uniforms.begin(),s.uniforms.end(),
                [&](const Uniform& value){ return value.name==name; });
            return u==s.uniforms.end()?-1:u->location;
        };
        glGetUniformfv=[&](std::uint32_t program,int location,float* output) {
            require(program==97,"uniform values use actual linked program");
            const auto u=std::find_if(s.uniforms.begin(),s.uniforms.end(),
                [&](const Uniform& value){ return value.location==location; });
            require(u!=s.uniforms.end(),"valid queried location");
            // Guard destination size independently: metadata must be checked before reading.
            require((u->name=="modelview_projection_matrix" && u->type==0x8b5c && u->size==1 && u->values.size()==16) ||
                (u->name=="color" && u->type==0x8b52 && u->size==1 && u->values.size()==4),
                "no float read before validating the linked uniform type/extent");
            std::copy(u->values.begin(),u->values.end(),output); ++s.floatReads;
            if(location==s.failedUniform) s.error=0x0502;
        };
        glGetIntegerv=[&](std::uint32_t field,int* output) {
            if(field==0x0ba2) std::copy(s.viewport.begin(),s.viewport.end(),output);
            else if(field==0x0b40) std::copy(s.polygon.begin(),s.polygon.end(),output);
            else if(field==0x0c10) std::copy(s.scissor.begin(),s.scissor.end(),output);
            else {
                const auto i=s.integers.find(field); require(i!=s.integers.end(),"known effective integer state query");
                *output=i->second;
            }
            if(field==0x935c || field==0x935d) ++s.clipControlReads;
            if(field==s.failedInteger) s.error=0x0500;
        };
        glGetDoublev=[&](std::uint32_t field,double* output) {
            require(field==0x0b70,"only actual depth range is read as double");
            std::copy(s.range.begin(),s.range.end(),output);
        };
        glGetBooleanv=[&](std::uint32_t field,unsigned char* output) {
            if(field==0x0b72) *output=s.depthWrite;
            else if(field==0x0c23) std::copy(s.colorMask.begin(),s.colorMask.end(),output);
            else require(false,"known effective write-mask query");
        };
        glIsEnabled=[&](std::uint32_t field) -> unsigned char {
            const auto found=s.enabled.find(field);
            return found!=s.enabled.end() && found->second?1:0;
        };
        glGetError=[&]() { const auto error=s.error; s.error=0; return error; };
    }
};
}

int main()
{
    using namespace firedodo_native;
    ExclusionApiState source; Api api(source); WaterExclusionDrawState captured; std::string diagnostic;
    const auto reset=[&]() { source=ExclusionApiState{}; captured.value=.25f; diagnostic="stale"; };
    const auto capture=[&](bool clipControl=false) {
        return captureWaterExclusionDrawState(api,97,{32,24},captured,diagnostic,clipControl);
    };
    const auto reject=[&](const char* expected) {
        require(!capture(true),std::string("reject ")+expected);
        require(diagnostic==expected,"specific admission diagnostic: "+diagnostic);
        const WaterExclusionDrawState empty;
        require(captured.value==empty.value && captured.modelViewProjection==empty.modelViewProjection &&
            captured.depthTest==empty.depthTest && captured.cullEnabled==empty.cullEnabled,
            "failed capture clears stale output atomically");
    };

    reset(); require(capture(),"stock white water-plane state accepted without inactive uniforms");
    require(captured.modelViewProjection==std::array<float,16>{{1,0,0,0,0,1,0,0,0,0,.5f,.5f,0,0,0,1}},
        "identity GL projection independently maps GL NDC depth to half depth plus half w");
    require(captured.value==1 && captured.depthTest && captured.depthWrite && !captured.depthClamp &&
        !captured.cullEnabled && captured.depthFunction==0x0203 && diagnostic.empty(),
        "white planes preserve actual LEQUAL/write policy and double-sided raster");
    require(source.locationQueries==std::vector<std::string>{"modelview_projection_matrix","color"} &&
        source.floatReads==2 && source.clipControlReads==0,
        "optimized modelview/waterPlane/waterSign never queried; absent clip-control feature never queried");

    reset();
    source.uniforms[0].values={2,3,5,7,11,13,17,19,23,29,31,37,41,43,47,53};
    source.uniforms[1].values={0,.3f,.7f,.9f}; source.enabled[0x0b44]=true;
    source.integers[0x0b45]=0x0404; source.integers[0x0b46]=0x0900;
    source.integers[0x0b74]=0x0206; source.enabled[0x864f]=true; source.depthWrite=0;
    require(capture(true),"actual black invisible state with asymmetric matrix/cull/depth accepted");
    require(captured.modelViewProjection==std::array<float,16>{{2,11,23,41,3,13,29,43,6,18,34,50,7,19,37,53}},
        "asymmetric source transpose and independently calculated (clipZ+clipW)/2 row");
    require(captured.value==0 && captured.cullEnabled && captured.cullFace==0x0404 &&
        captured.frontFace==0x0900 && captured.depthFunction==0x0206 && captured.depthClamp && !captured.depthWrite,
        "actual black value and valid non-default cull/depth fields are owned without normalization");
    source.uniforms[0].values[0]=99; source.uniforms[1].values[0]=1;
    require(captured.modelViewProjection[0]==2 && captured.value==0,"uniform packet deep owns observed values");

    reset(); source.enabled[0x0b71]=false; source.enabled[0x0b44]=true; source.integers[0x0b45]=0x0408;
    source.integers[0x0b74]=0x0200;
    require(capture() && !captured.depthTest && captured.depthWrite && captured.cullFace==0x0408 &&
        captured.depthFunction==0x0200,"disabled depth and FRONT_AND_BACK/NEVER retained for exact raster replay");
    reset(); source.colorMask={1,0,0,0};
    require(capture(),"R8 target only requires actual red write; other color masks may be off");
    reset(); source.enabled[0x0c11]=true; source.scissor={-2,-3,36,30};
    require(capture(),"scissor containing the whole target has identical raster coverage");
    reset(); source.integers[0x9126]=2; source.polygon[1]=0x1b02;
    require(capture(),"compatibility profile validates both polygon modes");

    reset(); source.uniforms[0].type=0x8b52; reject("water-exclusion-mvp-type");
    require(source.floatReads==0,"wrong MVP type rejects before any potentially undersized float buffer read");
    reset(); source.uniforms[1].size=2; reject("water-exclusion-color-type");
    require(source.floatReads==0,"array color rejects before value reads");
    reset(); source.uniforms.erase(source.uniforms.begin()+1); reject("missing-water-exclusion-linked-uniform");
    reset(); source.uniforms[0].location=-1; reject("missing-water-exclusion-uniform-location");
    reset(); source.failedActive=0; reject("water-exclusion-uniform-metadata");
    reset(); source.failedUniform=3; reject("water-exclusion-state-query");
    reset(); source.failedInteger=0x0b46; reject("water-exclusion-state-query");
    reset(); source.linked=false; reject("water-exclusion-program-metadata");
    reset(); source.integers[0x8b8d]=98; reject("water-exclusion-current-program");
    reset(); source.uniforms[1].values[2]=std::numeric_limits<float>::infinity(); reject("nonfinite-water-exclusion-color");
    reset(); source.uniforms[0].values[2]=std::numeric_limits<float>::quiet_NaN(); reject("unsupported-water-exclusion-draw-state");
    reset(); source.uniforms[1].values[0]=.5f; reject("unsupported-water-exclusion-draw-state");
    reset(); source.viewport[0]=1; reject("unsupported-water-exclusion-viewport");
    reset(); source.enabled[0x0c11]=true; source.scissor[2]=31; reject("unsupported-water-exclusion-scissor");
    reset(); source.range[1]=.9; reject("unsupported-water-exclusion-depth-range-or-clip-control");
    reset(); source.integers[0x935c]=0x8ca2; reject("unsupported-water-exclusion-depth-range-or-clip-control");
    reset(); source.integers[0x935d]=0x935f; reject("unsupported-water-exclusion-depth-range-or-clip-control");
    reset(); source.colorMask[0]=0; reject("unsupported-water-exclusion-red-write-mask");
    reset(); source.enabled[0x0be2]=true; reject("unsupported-water-exclusion-fragment-state");
    reset(); source.enabled[0x8037]=true; reject("unsupported-water-exclusion-fragment-state");
    reset(); source.enabled[0x3002]=true; reject("unsupported-water-exclusion-user-clip-distance");
    reset(); source.polygon[0]=0x1b01; reject("unsupported-water-exclusion-polygon-mode");
    reset(); source.integers[0x9126]=2; source.polygon[1]=0x1b00; reject("unsupported-water-exclusion-polygon-mode");
    reset(); source.integers[0x0b74]=999; reject("unsupported-water-exclusion-draw-state");
    reset(); source.integers[0x0b45]=999; reject("unsupported-water-exclusion-draw-state");
    reset(); source.integers[0x0b46]=999; reject("unsupported-water-exclusion-draw-state");
    reset(); api.glGetUniformfv={}; reject("missing-water-exclusion-state-entry-point");
    std::cout<<"[PASS] Water exclusion CPU linked-state admission: two independent matrix conversions, optimized uniforms, "
        "actual white/black depth+cull, bounded queries and atomic invalid-state rejection ("<<checks<<" checks)"<<std::endl;
    return 0;
}
