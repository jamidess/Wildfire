// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_ssr_capture.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace
{
using namespace firedodo_native;
struct Uniform
{
    std::string name;
    unsigned type=0x1406;
    int size=1,location=-1;
    std::vector<float> payload;
};
struct MockState
{
    unsigned explicitProgram=7,currentProgram=91,error=0;
    int linked=1,queries=0,floatReads=0,poissonReads=0,textureReads=0,failQuery=-1;
    int integerReads=0,indexedReads=0;
    int missingPoissonLocation=-1;
    std::vector<Uniform> uniforms;
    std::array<int,128> poissonLocations{};
    std::array<std::array<float,3>,128> poisson{};
    std::array<unsigned,128> elementReads{};
    std::array<int,2> sceneUnits{{13,31}};
    std::array<int,64> samplerBindings{};
    std::array<std::array<int,4>,2> textureParameters{{
        {{0x2601,0x2601,0x8370,0x8370}},{{0x2600,0x2600,0x2901,0x2901}}}};
    void query() { if(++queries==failQuery) error=0x0502; }
    bool program(unsigned value)
    {
        if(value==explicitProgram) return true;
        error=0x0501; return false;
    }
};
MockState* mock=nullptr;
int checks=0;
void check(bool passed,const char* message)
{
    ++checks;
    if(!passed) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
int uniformIndex(const char* name)
{
    for(std::size_t index=0;index<mock->uniforms.size();++index)
        if(mock->uniforms[index].name==name) return static_cast<int>(index);
    return -1;
}
void getProgram(unsigned program,unsigned field,int* output)
{
    mock->query();
    if(field!=0x8b82 || !mock->program(program)) { mock->error=0x0501; *output=0; return; }
    *output=mock->linked;
}
void getIndices(unsigned program,int count,const char* const* names,unsigned* output)
{
    mock->query();
    for(int index=0;index<count;++index)
    {
        const int found=mock->program(program)?uniformIndex(names[index]):-1;
        output[index]=found<0?0xffffffffu:static_cast<unsigned>(found);
    }
}
void getMetadata(unsigned program,int count,const unsigned* indices,unsigned field,int* output)
{
    mock->query();
    for(int index=0;index<count;++index)
    {
        if(!mock->program(program) || indices[index]>=mock->uniforms.size())
            { mock->error=0x0501; output[index]=0; continue; }
        const auto& uniform=mock->uniforms[indices[index]];
        if(field==0x8a37) output[index]=static_cast<int>(uniform.type);
        else if(field==0x8a38) output[index]=uniform.size;
        else { mock->error=0x0500; output[index]=0; }
    }
}
int poissonIndex(const char* name)
{
    const std::string text=name,prefix="POISSON3D_SAMPLES[";
    if(text.compare(0,prefix.size(),prefix)!=0 || text.back()!=']') return -1;
    const std::string suffix=text.substr(prefix.size(),text.size()-prefix.size()-1);
    char* end=nullptr;
    const unsigned long value=std::strtoul(suffix.c_str(),&end,10);
    return !suffix.empty() && end && *end==0 && value<128?static_cast<int>(value):-1;
}
int getLocation(unsigned program,const char* name)
{
    mock->query();
    if(!mock->program(program)) return -1;
    const int sample=poissonIndex(name);
    if(sample>=0)
        return sample==mock->missingPoissonLocation?-1:mock->poissonLocations[static_cast<std::size_t>(sample)];
    const int index=uniformIndex(name);
    return index<0?-1:mock->uniforms[static_cast<std::size_t>(index)].location;
}
void getFloats(unsigned program,int location,float* output)
{
    mock->query(); ++mock->floatReads;
    if(!mock->program(program)) return;
    for(std::size_t index=0;index<mock->poissonLocations.size();++index)
        if(location==mock->poissonLocations[index])
        {
            // OpenGL returns precisely this vec3, never all 128 elements.
            std::copy(mock->poisson[index].begin(),mock->poisson[index].end(),output);
            ++mock->poissonReads; ++mock->elementReads[index]; return;
        }
    for(const auto& uniform:mock->uniforms)
        if(location==uniform.location)
        {
            std::copy(uniform.payload.begin(),uniform.payload.end(),output); return;
        }
    mock->error=0x0501;
}
void getTexture(unsigned texture,unsigned field,int* output)
{
    mock->query(); ++mock->textureReads;
    const int image=texture==101?0:(texture==202?1:-1);
    int parameter=-1;
    if(field==0x2801) parameter=0;
    else if(field==0x2800) parameter=1;
    else if(field==0x2802) parameter=2;
    else if(field==0x2803) parameter=3;
    if(image<0 || parameter<0) { mock->error=0x0501; *output=0; return; }
    *output=mock->textureParameters[static_cast<std::size_t>(image)][static_cast<std::size_t>(parameter)];
}
void getUniformIntegers(unsigned program,int location,int* output)
{
    mock->query(); ++mock->integerReads;
    if(!mock->program(program)) { *output=-1; return; }
    const int map=uniformIndex("sceneMap"),depth=uniformIndex("sceneDepth");
    if(map>=0 && location==mock->uniforms[static_cast<std::size_t>(map)].location)
        *output=mock->sceneUnits[0];
    else if(depth>=0 && location==mock->uniforms[static_cast<std::size_t>(depth)].location)
        *output=mock->sceneUnits[1];
    else { mock->error=0x0501; *output=-1; }
}
void getIndexedInteger(unsigned field,unsigned index,int* output)
{
    mock->query(); ++mock->indexedReads;
    if(field!=0x8919 || index>=mock->samplerBindings.size())
        { mock->error=0x0501; *output=0; return; }
    *output=mock->samplerBindings[index];
}
unsigned getError()
{
    const auto value=mock->error; mock->error=0; return value;
}
struct Api
{
    decltype(&getProgram) glGetProgramiv=&getProgram;
    decltype(&getIndices) glGetUniformIndices=&getIndices;
    decltype(&getMetadata) glGetActiveUniformsiv=&getMetadata;
    decltype(&getLocation) glGetUniformLocation=&getLocation;
    decltype(&getFloats) glGetUniformfv=&getFloats;
    decltype(&getUniformIntegers) glGetUniformiv=&getUniformIntegers;
    decltype(&getIndexedInteger) glGetIntegeri_v=&getIndexedInteger;
    decltype(&getTexture) glGetTextureParameteriv=&getTexture;
    decltype(&getError) glGetError=&getError;
    // No binding, current-program, setter, image or buffer entry points exist.
};
MockState makeState()
{
    MockState result;
    result.uniforms={{"iterationCount",0x1406,1,13,{31}},
        {"rayStep",0x1406,1,26,{.125f}},
        {"distanceBias",0x1406,1,39,{.03125f}},
        {"depthRejectBias",0x1406,1,52,{.002f}},
        {"glossySampleCount",0x1406,1,65,{7}},
        {"adaptiveStepMultiplier",0x1406,1,78,{1.75f}},
        {"screen_res",0x8b50,1,91,{64,32}},
        {"POISSON3D_SAMPLES[0]",0x8b51,128,701,{}},
        {"sceneMap",0x8b5e,1,100,{}},{"sceneDepth",0x8b5e,1,110,{}}};
    for(std::size_t index=0;index<128;++index)
    {
        result.poissonLocations[index]=701+static_cast<int>(index)*37;
        for(std::size_t component=0;component<3;++component)
            result.poisson[index][component]=static_cast<float>(index*3+component+1)/512.f;
    }
    return result;
}
SsrParameters priorPacket()
{
    SsrParameters result; result.frame=11; result.extent={16,8};
    result.projection[0]=2; result.inverseProjection[0]=.5f;
    result.inverseModelViewDelta[12]=7;
    result.colorLinear=false; result.depthLinear=false;
    result.colorWrapU=SsrTextureWrap::Clamp; result.colorWrapV=SsrTextureWrap::Repeat;
    result.depthWrapU=SsrTextureWrap::Mirror; result.depthWrapV=SsrTextureWrap::Clamp;
    return result;
}
bool samePacket(const SsrParameters& a,const SsrParameters& b)
{
    return a.frame==b.frame && a.extent.width==b.extent.width && a.extent.height==b.extent.height &&
        a.iterationCount==b.iterationCount && a.rayStep==b.rayStep && a.distanceBias==b.distanceBias &&
        a.depthRejectBias==b.depthRejectBias && a.glossySampleCount==b.glossySampleCount &&
        a.adaptiveStepMultiplier==b.adaptiveStepMultiplier && a.projection==b.projection &&
        a.inverseProjection==b.inverseProjection && a.inverseModelViewDelta==b.inverseModelViewDelta &&
        a.poisson==b.poisson && a.colorWrapU==b.colorWrapU && a.colorWrapV==b.colorWrapV &&
        a.depthWrapU==b.depthWrapU && a.depthWrapV==b.depthWrapV &&
        a.colorLinear==b.colorLinear && a.depthLinear==b.depthLinear;
}
bool capture(MockState& state,SsrParameters& packet,std::string& diagnostic,
    unsigned program=7,Id frame=22,Extent extent={64,32})
{
    mock=&state; Api api;
    return captureSsrControls(api,program,frame,extent,packet,diagnostic);
}
void positives()
{
    auto state=makeState(); auto packet=priorPacket(); const auto previous=packet;
    std::string diagnostic="old-diagnostic";
    check(capture(state,packet,diagnostic) && packet.valid() && diagnostic.empty(),"explicit non-current linked program succeeds");
    check(state.currentProgram==91 && state.explicitProgram==7,"explicit reads do not change the current program");
    check(packet.frame==22 && packet.extent.width==64 && packet.extent.height==32 &&
        packet.iterationCount==31 && packet.rayStep==.125f && packet.distanceBias==.03125f &&
        packet.depthRejectBias==.002f && packet.glossySampleCount==7 && packet.adaptiveStepMultiplier==1.75f,
        "effective linked scalar controls and screen extent are copied exactly");
    check(packet.poisson==state.poisson && packet.poisson!=ssrDefaultPoisson(),"all actual linked Poisson values replace stock defaults");
    check(state.poissonReads==128 && state.floatReads==135 &&
        std::all_of(state.elementReads.begin(),state.elementReads.end(),[](unsigned count) { return count==1; }),
        "each non-contiguous element location is read once rather than a forbidden bulk uniform read");
    check(packet.projection==previous.projection && packet.inverseProjection==previous.inverseProjection &&
        packet.inverseModelViewDelta==previous.inverseModelViewDelta && packet.colorWrapU==previous.colorWrapU &&
        packet.colorWrapV==previous.colorWrapV && packet.depthWrapU==previous.depthWrapU &&
        packet.depthWrapV==previous.depthWrapV && packet.colorLinear==previous.colorLinear && packet.depthLinear==previous.depthLinear,
        "control capture preserves native camera matrices and effective sampler policy");
    const auto owned=packet;
    state.poisson={}; state.uniforms.clear();
    check(samePacket(packet,owned),"mutating linked-source storage cannot mutate the owned packet");
    state=makeState(); state.uniforms[0].payload[0]=64;
    check(capture(state,packet,diagnostic,7,23) && packet.frame==23 && packet.iterationCount==64,
        "fresh frame replaces a prior controls generation");
}
void shapeNegatives()
{
    for(std::size_t field=0;field<8;++field) for(unsigned fault=0;fault<3;++fault)
    {
        auto state=makeState(); auto packet=priorPacket(); const auto before=packet; std::string diagnostic;
        if(fault==0) state.uniforms[field].name+="_missing";
        else if(fault==1) state.uniforms[field].type=0x8b52;
        else state.uniforms[field].size=field==7?127:2;
        check(!capture(state,packet,diagnostic) && samePacket(packet,before) && !diagnostic.empty(),
            "missing/wrong-type/wrong-size linked uniform fails atomically");
        check(state.floatReads==0,"all linked shapes are admitted before fixed-size reads");
    }
    for(std::size_t field=0;field<7;++field)
    {
        auto state=makeState(); state.uniforms[field].location=-1;
        auto packet=priorPacket(); const auto before=packet; std::string diagnostic;
        check(!capture(state,packet,diagnostic) && samePacket(packet,before) && state.floatReads==0,
            "missing scalar or screen location rejects before payload reads");
    }
    for(int sample:{0,1,63,127})
    {
        auto state=makeState(); state.missingPoissonLocation=sample;
        auto packet=priorPacket(); const auto before=packet; std::string diagnostic;
        check(!capture(state,packet,diagnostic) && samePacket(packet,before) && state.floatReads==0,
            "missing array element location rejects the complete Poisson bank");
    }
}
void valueNegatives()
{
    for(unsigned field=0;field<6;++field)
    {
        auto state=makeState(); state.uniforms[field].payload[0]=(std::numeric_limits<float>::infinity)();
        auto packet=priorPacket(); const auto before=packet; std::string diagnostic;
        check(!capture(state,packet,diagnostic) && samePacket(packet,before),"nonfinite effective scalar cannot publish a generation");
    }
    for(unsigned control=0;control<12;++control)
    {
        auto state=makeState(); auto packet=priorPacket(); std::string diagnostic;
        Id frame=22; Extent extent={64,32}; unsigned program=7;
        switch(control)
        {
            case 0: frame=0; break;
            case 1: frame=invalidCompletion; break;
            case 2: extent={0,32}; break;
            case 3: extent={63,32}; break;
            case 4: program=0; break;
            case 5: program=8; break;
            case 6: state.linked=0; break;
            case 7: state.uniforms[6].payload[1]=(std::numeric_limits<float>::quiet_NaN)(); break;
            case 8: state.poisson[127][2]=(std::numeric_limits<float>::quiet_NaN)(); break;
            case 9: state.poisson[1][0]=1.01f; break;
            case 10: state.uniforms[0].payload[0]=25.5f; break;
            case 11: state.uniforms[4].payload[0]=129; break;
        }
        const auto before=packet;
        check(!capture(state,packet,diagnostic,program,frame,extent) && samePacket(packet,before) && !diagnostic.empty(),
            "identity/extent/link/nonfinite/array/control-limit rejection is atomic");
    }
    auto state=makeState(); auto packet=priorPacket(); packet.inverseModelViewDelta={};
    const auto before=packet; std::string diagnostic;
    check(!capture(state,packet,diagnostic) && samePacket(packet,before),"control capture cannot publish invalid retained native camera matrices");
    state=makeState(); packet=priorPacket();
    check(capture(state,packet,diagnostic) && packet.valid(),"corrected metadata retries without stale failure state");
}
void queryErrors()
{
    auto success=makeState(); auto packet=priorPacket(); std::string diagnostic;
    check(capture(success,packet,diagnostic),"determine complete read-only GL-query trace");
    for(int query=1;query<=success.queries;++query)
    {
        auto state=makeState(); state.failQuery=query; packet=priorPacket(); const auto before=packet;
        check(!capture(state,packet,diagnostic) && samePacket(packet,before) && !diagnostic.empty(),
            "every linked-program/metadata/location/value GL error leaves the output unchanged");
    }
    auto state=makeState(); state.error=0x0500; packet=priorPacket(); const auto before=packet;
    check(!capture(state,packet,diagnostic) && samePacket(packet,before) && state.queries==0,
        "dirty entry boundary rejects before any query without silently draining errors");
    for(unsigned missing=0;missing<6;++missing)
    {
        state=makeState(); mock=&state; Api api; packet=priorPacket();
        switch(missing)
        {
            case 0: api.glGetProgramiv=nullptr; break;
            case 1: api.glGetUniformIndices=nullptr; break;
            case 2: api.glGetActiveUniformsiv=nullptr; break;
            case 3: api.glGetUniformLocation=nullptr; break;
            case 4: api.glGetUniformfv=nullptr; break;
            case 5: api.glGetError=nullptr; break;
        }
        check(!captureSsrControls(api,7,22,{64,32},packet,diagnostic) && samePacket(packet,before) && state.queries==0,
            "missing entry point cannot read or mutate GL state");
    }
}
void samplers()
{
    auto state=makeState(); mock=&state; Api api; auto packet=priorPacket(); const auto before=packet;
    std::string diagnostic;
    check(captureSsrSamplerMetadata(api,101,202,packet,diagnostic) && diagnostic.empty() && state.textureReads==8,
        "both actual scene textures supply all effective filter/wrap metadata without bindings");
    check(packet.colorLinear && !packet.depthLinear && packet.colorWrapU==SsrTextureWrap::Mirror &&
        packet.colorWrapV==SsrTextureWrap::Mirror && packet.depthWrapU==SsrTextureWrap::Repeat && packet.depthWrapV==SsrTextureWrap::Repeat,
        "actual bilinear mirrored scene color and point repeated scene depth are retained");
    check(packet.frame==before.frame && packet.extent.width==before.extent.width && packet.extent.height==before.extent.height &&
        packet.poisson==before.poisson && packet.inverseModelViewDelta==before.inverseModelViewDelta,
        "sampler capture preserves the controls/history camera generation");
    state.textureParameters={{{{0x2600,0x2600,0x812f,0x2901}},{{0x2600,0x2600,0x8370,0x812f}}}};
    check(captureSsrSamplerMetadata(api,101,202,packet,diagnostic) && !packet.colorLinear && !packet.depthLinear &&
        packet.colorWrapU==SsrTextureWrap::Clamp && packet.colorWrapV==SsrTextureWrap::Repeat &&
        packet.depthWrapU==SsrTextureWrap::Mirror && packet.depthWrapV==SsrTextureWrap::Clamp,
        "point depth retains independent effective filters and per-coordinate address modes");
    state.textureParameters={{{{0x2601,0x2601,0x812f,0x2901}},{{0x2601,0x2601,0x812f,0x2901}}}};
    check(captureSsrSamplerMetadata(api,101,202,packet,diagnostic) && packet.colorLinear && packet.depthLinear &&
        packet.colorWrapU==SsrTextureWrap::Clamp && packet.colorWrapV==SsrTextureWrap::Repeat &&
        packet.depthWrapU==packet.colorWrapU && packet.depthWrapV==packet.colorWrapV,
        "linear depth admits the same hardware-linear U/V policy as scene color");
    for(unsigned mismatch=0;mismatch<3;++mismatch)
    {
        state=makeState(); packet=priorPacket(); const auto original=packet;
        state.textureParameters={{{{0x2601,0x2601,0x8370,0x8370}},{{0x2601,0x2601,0x8370,0x8370}}}};
        if(mismatch==0) state.textureParameters[0][0]=state.textureParameters[0][1]=0x2600;
        else state.textureParameters[1][mismatch+1]=0x2901;
        check(!captureSsrSamplerMetadata(api,101,202,packet,diagnostic) && samePacket(packet,original) &&
            !diagnostic.empty() && state.textureReads==8,
            "incompatible linear-depth color-filter/U-wrap/V-wrap rejects before metadata publication");
    }
    for(unsigned fault=0;fault<8;++fault)
    {
        state=makeState(); packet=priorPacket(); const auto original=packet;
        unsigned color=101,depth=202;
        switch(fault)
        {
            case 0: color=0; break;
            case 1: depth=color; break;
            case 2: color=303; break;
            case 3: state.textureParameters[0][0]=0x2703; break; // mip filtering not represented
            case 4: state.textureParameters[0][1]=0x2600; break; // different min/mag filters
            case 5: state.textureParameters[1][2]=0x2900; break; // old GL_CLAMP differs from edge clamp
            case 6: state.textureParameters[1][3]=0x8743; break; // mirror-clamp is not mirrored repeat
            case 7: state.error=0x0502; break;
        }
        check(!captureSsrSamplerMetadata(api,color,depth,packet,diagnostic) && samePacket(packet,original) && !diagnostic.empty(),
            "unsupported or invalid actual texture metadata rejects atomically");
    }
    for(int query=1;query<=8;++query)
    {
        state=makeState(); state.failQuery=query; packet=priorPacket(); const auto original=packet;
        check(!captureSsrSamplerMetadata(api,101,202,packet,diagnostic) && samePacket(packet,original),
            "every texture-parameter GL error preserves the prior sampler generation");
    }
    state=makeState(); packet=priorPacket(); api.glGetTextureParameteriv=nullptr;
    check(!captureSsrSamplerMetadata(api,101,202,packet,diagnostic) && state.queries==0,
        "missing DSA texture entry point cannot alter a binding or query a fallback texture");
    api.glGetTextureParameteriv=&getTexture;
    check(captureSsrSamplerMetadata(api,101,202,packet,diagnostic),"corrected texture metadata retries successfully");
}
void samplerBindings()
{
    auto state=makeState(); mock=&state; Api api; auto packet=priorPacket(); const auto before=packet;
    std::string diagnostic="prior-error";
    check(captureSsrSamplerBindings(api,7,diagnostic) && diagnostic.empty() && state.currentProgram==91 &&
        state.integerReads==2 && state.indexedReads==2 && state.textureReads==0 && state.floatReads==0,
        "non-current linked scene sampler units are checked without bindings or texture/pixel reads");
    check(samePacket(packet,before),"binding admission cannot publish or modify parameter metadata");
    const int successfulQueries=state.queries;
    for(std::size_t scene=0;scene<2;++scene)
    {
        state=makeState(); state.samplerBindings[static_cast<std::size_t>(state.sceneUnits[scene])]=317;
        check(!captureSsrSamplerBindings(api,7,diagnostic) && !diagnostic.empty() && state.textureReads==0 && samePacket(packet,before),
            "either nonzero sampler override rejects before texture-object metadata can be trusted");
        for(unsigned fault=0;fault<5;++fault)
        {
            state=makeState(); const std::size_t uniform=8+scene;
            switch(fault)
            {
                case 0: state.uniforms[uniform].name+="_missing"; break;
                case 1: state.uniforms[uniform].type=0x1406; break;
                case 2: state.uniforms[uniform].size=2; break;
                case 3: state.uniforms[uniform].location=-1; break;
                case 4: state.sceneUnits[scene]=-1; break;
            }
            check(!captureSsrSamplerBindings(api,7,diagnostic) && !diagnostic.empty() && samePacket(packet,before),
                "missing/wrong-shape/location/negative-unit scene sampler rejects without publication");
        }
        state=makeState(); state.sceneUnits[scene]=64;
        check(!captureSsrSamplerBindings(api,7,diagnostic) && state.indexedReads>0 && !diagnostic.empty(),
            "unit beyond the implementation limit rejects through the indexed GL query error");
    }
    for(int query=1;query<=successfulQueries;++query)
    {
        state=makeState(); state.failQuery=query;
        check(!captureSsrSamplerBindings(api,7,diagnostic) && samePacket(packet,before) && !diagnostic.empty(),
            "every sampler-binding metadata/unit/override query GL error fails without publication");
    }
    for(unsigned fault=0;fault<4;++fault)
    {
        state=makeState(); unsigned program=7;
        switch(fault)
        {
            case 0: program=0; break;
            case 1: program=8; break;
            case 2: state.linked=0; break;
            case 3: state.error=0x0502; break;
        }
        check(!captureSsrSamplerBindings(api,program,diagnostic) && !diagnostic.empty() && samePacket(packet,before),
            "invalid explicit program/link/dirty boundary rejects scene sampler admission");
    }
    state=makeState(); api.glGetUniformiv=nullptr;
    check(!captureSsrSamplerBindings(api,7,diagnostic) && state.queries==0,"missing integer-uniform query rejects without side effects");
    api.glGetUniformiv=&getUniformIntegers; api.glGetIntegeri_v=nullptr;
    check(!captureSsrSamplerBindings(api,7,diagnostic) && state.queries==0,"missing indexed sampler query rejects without side effects");
    api.glGetIntegeri_v=&getIndexedInteger;
    check(captureSsrSamplerBindings(api,7,diagnostic) && diagnostic.empty(),"corrected no-override scene sampler state retries successfully");
}
}
int main()
{
    positives(); shapeNegatives(); valueNegatives(); queryErrors(); samplers(); samplerBindings();
    std::cout<<"PASS SSR linked control/sampler capture CPU checks="<<checks
        <<" one-vec3-per-Poisson-element no GL bindings/writes/images or GPU execution\n";
    return 0;
}
