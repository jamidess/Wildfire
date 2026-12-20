// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_ambient_occlusion_capture.h"
#include "../firedodo_native_directional_shadow_filter_parameters.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace
{
struct AoUniform
{
    std::string name;
    unsigned type=0;
    int size=1,location=0;
    std::vector<float> values;
    int integer=0;
};
struct AoTexture
{
    int name=0,width=64,height=32,format=0x805b;
    int minFilter=0x2600,magFilter=0x2600,s=0x812f,t=0x812f,base=0,compare=0,sampler=0;
    std::array<int,4> swizzle{{0x1903,0x1904,0x1905,0x1906}};
    float bias=0,minLod=-1000,maxLod=1000,anisotropy=1;
};
struct AoApiFixture
{
    int program=7,linked=1,active=0x84c9;
    std::array<int,4> viewport{{0,0,64,32}},scissor{{0,0,64,32}};
    std::array<int,2> polygon{{0x1b02,0x1b02}};
    std::array<double,2> range{{0,1}};
    std::array<unsigned char,4> colorMask{{1,1,1,1}};
    unsigned char depthWrite=0;
    int depthFunction=0x0207,cullFace=0x0405,frontFace=0x0901;
    int clipOrigin=0x8ca1,clipDepth=0x935e;
    unsigned error=0;
    int queries=0,floatReads=0,intReads=0,selectorWrites=0,failQuery=-1;
    std::set<unsigned> enabled{0x0b71,0x0b44};
    std::vector<AoUniform> uniforms;
    std::map<int,AoTexture> textures;
    std::map<std::string,int> nameQueries;
    void query() { if(++queries==failQuery) error=0x0502; }
};
AoApiFixture* aoFixture=nullptr;
void aoInteger(unsigned field,int* output)
{
    auto& fixture=*aoFixture; fixture.query();
    switch(field) {
    case 0x8b8d:*output=fixture.program;break;
    case 0x0ba2:std::copy(fixture.viewport.begin(),fixture.viewport.end(),output);break;
    case 0x0b40:std::copy(fixture.polygon.begin(),fixture.polygon.end(),output);break;
    case 0x0c10:std::copy(fixture.scissor.begin(),fixture.scissor.end(),output);break;
    case 0x0b74:*output=fixture.depthFunction;break;
    case 0x0b45:*output=fixture.cullFace;break;
    case 0x0b46:*output=fixture.frontFace;break;
    case 0x9126:*output=1;break;
    case 0x935c:*output=fixture.clipOrigin;break;
    case 0x935d:*output=fixture.clipDepth;break;
    case 0x84e0:*output=fixture.active;break;
    case 0x8b4d:*output=16;break;
    case 0x8069:*output=fixture.textures[fixture.active-0x84c0].name;break;
    case 0x8919:*output=fixture.textures[fixture.active-0x84c0].sampler;break;
    default:std::abort();
    }
}
void aoBoolean(unsigned field,unsigned char* output)
{
    aoFixture->query();
    if(field==0x0c23) std::copy(aoFixture->colorMask.begin(),aoFixture->colorMask.end(),output);
    else if(field==0x0b72) *output=aoFixture->depthWrite;
    else std::abort();
}
void aoDouble(unsigned field,double* output)
{
    aoFixture->query(); if(field!=0x0b70) std::abort();
    std::copy(aoFixture->range.begin(),aoFixture->range.end(),output);
}
unsigned char aoEnabled(unsigned field)
{ aoFixture->query(); return aoFixture->enabled.count(field)?1:0; }
void aoProgram(unsigned,unsigned field,int* output)
{ aoFixture->query(); if(field!=0x8b82) std::abort(); *output=aoFixture->linked; }
int aoFind(const std::string& name)
{
    for(std::size_t index=0;index<aoFixture->uniforms.size();++index)
        if(aoFixture->uniforms[index].name==name) return static_cast<int>(index);
    return -1;
}
void aoIndices(unsigned,int count,const char* const* names,unsigned* output)
{
    aoFixture->query();
    for(int index=0;index<count;++index) {
        ++aoFixture->nameQueries[names[index]];
        const int found=aoFind(names[index]);
        output[index]=found<0?0xffffffffu:static_cast<unsigned>(found);
    }
}
void aoMetadata(unsigned,int count,const unsigned* indices,unsigned field,int* output)
{
    aoFixture->query();
    for(int index=0;index<count;++index) {
        const auto& uniform=aoFixture->uniforms[indices[index]];
        if(field==0x8a37) output[index]=static_cast<int>(uniform.type);
        else if(field==0x8a38) output[index]=uniform.size;
        else std::abort();
    }
}
int aoLocation(unsigned,const char* name)
{
    aoFixture->query(); ++aoFixture->nameQueries[name]; const int found=aoFind(name);
    return found<0?-1:aoFixture->uniforms[static_cast<std::size_t>(found)].location;
}
AoUniform& aoAt(int location)
{
    for(auto& uniform:aoFixture->uniforms) if(uniform.location==location) return uniform;
    std::abort();
}
void aoFloatUniform(unsigned,int location,float* output)
{
    aoFixture->query(); ++aoFixture->floatReads;
    const auto& values=aoAt(location).values;
    std::copy(values.begin(),values.end(),output);
}
void aoIntUniform(unsigned,int location,int* output)
{ aoFixture->query(); ++aoFixture->intReads; *output=aoAt(location).integer; }
void aoActive(unsigned value)
{ aoFixture->query(); ++aoFixture->selectorWrites; aoFixture->active=static_cast<int>(value); }
void aoTextureInteger(unsigned,unsigned field,int* output)
{
    aoFixture->query(); const auto& texture=aoFixture->textures[aoFixture->active-0x84c0];
    switch(field) {
    case 0x2801:*output=texture.minFilter;break;
    case 0x2800:*output=texture.magFilter;break;
    case 0x2802:*output=texture.s;break;
    case 0x2803:*output=texture.t;break;
    case 0x813c:*output=texture.base;break;
    case 0x884c:*output=texture.compare;break;
    case 0x8e46:std::copy(texture.swizzle.begin(),texture.swizzle.end(),output);break;
    default:std::abort();
    }
}
void aoTextureFloat(unsigned,unsigned field,float* output)
{
    aoFixture->query(); const auto& texture=aoFixture->textures[aoFixture->active-0x84c0];
    switch(field) {
    case 0x8501:*output=texture.bias;break;
    case 0x813a:*output=texture.minLod;break;
    case 0x813b:*output=texture.maxLod;break;
    case 0x84fe:*output=texture.anisotropy;break;
    default:std::abort();
    }
}
void aoTextureLevel(unsigned,int,unsigned field,int* output)
{
    aoFixture->query(); const auto& texture=aoFixture->textures[aoFixture->active-0x84c0];
    if(field==0x1000) *output=texture.width;
    else if(field==0x1001) *output=texture.height;
    else if(field==0x1003) *output=texture.format;
    else std::abort();
}
unsigned aoError()
{ const unsigned error=aoFixture->error; aoFixture->error=0; return error; }
struct AoApi
{
    decltype(&aoInteger) glGetIntegerv=&aoInteger;
    decltype(&aoBoolean) glGetBooleanv=&aoBoolean;
    decltype(&aoDouble) glGetDoublev=&aoDouble;
    decltype(&aoEnabled) glIsEnabled=&aoEnabled;
    decltype(&aoProgram) glGetProgramiv=&aoProgram;
    decltype(&aoIndices) glGetUniformIndices=&aoIndices;
    decltype(&aoMetadata) glGetActiveUniformsiv=&aoMetadata;
    decltype(&aoLocation) glGetUniformLocation=&aoLocation;
    decltype(&aoFloatUniform) glGetUniformfv=&aoFloatUniform;
    decltype(&aoIntUniform) glGetUniformiv=&aoIntUniform;
    decltype(&aoActive) glActiveTexture=&aoActive;
    decltype(&aoTextureInteger) glGetTexParameteriv=&aoTextureInteger;
    decltype(&aoTextureFloat) glGetTexParameterfv=&aoTextureFloat;
    decltype(&aoTextureLevel) glGetTexLevelParameteriv=&aoTextureLevel;
    decltype(&aoError) glGetError=&aoError;
};
int aoCheckCount=0;
void aoCheck(bool result,const char* message)
{
    ++aoCheckCount;
    if(!result) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
void aoAdd(AoApiFixture& fixture,const char* name,unsigned type,std::vector<float> values,int integer=0,int size=1)
{
    fixture.uniforms.push_back({name,type,size,static_cast<int>(fixture.uniforms.size())+10,std::move(values),integer});
}
std::vector<float> aoGlInverse()
{
    // Independent inverse of off-axis GL perspective: a=2,b=3,c=.25,d=-.2,
    // near=1,far=100. Stored as GL COLUMN-major bytes.
    return {.5f,0,0,0, 0,1.f/3.f,0,0, 0,0,0,-99.f/200.f, .125f,-.2f/3.f,-1,101.f/200.f};
}
AoApiFixture aoBlur(unsigned phase)
{
    AoApiFixture fixture;
    aoAdd(fixture,"inv_proj",0x8b5c,aoGlInverse());
    aoAdd(fixture,"screen_res",0x8b50,{64,32});
    aoAdd(fixture,"delta",0x8b50,{phase==0?1.f:0.f,phase==0?0.f:1.f});
    aoAdd(fixture,"dist_factor",0x1406,{.01f+float(phase)*.005f});
    aoAdd(fixture,"kern_scale",0x1406,{1.5f+float(phase)});
    aoAdd(fixture,"kern[0]",0x8b51,{1,2,0},0,4);
    aoAdd(fixture,"kern[1]",0x8b51,{.8f,1.6f,1});
    aoAdd(fixture,"kern[2]",0x8b51,{.4f,.7f,2});
    aoAdd(fixture,"kern[3]",0x8b51,{.1f,.3f,3});
    aoAdd(fixture,"depthMap",0x8b5e,{},1);
    aoAdd(fixture,"normalMap",0x8b5e,{},2);
    aoAdd(fixture,"lightMap",0x8b5e,{},3);
    fixture.textures[1].name=51; fixture.textures[1].format=0x81a6;
    fixture.textures[1].s=0x2901; fixture.textures[1].t=phase==0?0x2901:0x8370;
    fixture.textures[2].name=52; fixture.textures[3].name=56; fixture.textures[3].format=0x881a;
    fixture.textures[3].s=phase==0?0x8370:0x812f; fixture.textures[3].t=0x8370;
    return fixture;
}
using Filter=firedodo_native::DirectionalShadowFilterParameters;
using Blur=firedodo_native::AmbientOcclusionBlurParameters;
bool capture(AoApiFixture& fixture,unsigned phase,Blur& output,std::string& diagnostic,
    firedodo_native::Id frame=71,firedodo_native::Extent extent={64,32})
{
    aoFixture=&fixture; AoApi api;
    return firedodo_native::captureAmbientOcclusionBlur(api,7,frame,extent,phase,output,diagnostic,true,true);
}
Filter makeFilter(bool hdr=true)
{
    Filter output; output.frame=71; output.extent={64,32}; output.blurEnabled=true; output.lightMapHdr=hdr;
    std::string diagnostic;
    for(unsigned phase=0;phase<2;++phase) {
        auto fixture=aoBlur(phase);
        fixture.textures[3].format=phase==0&&!hdr?0x8058:0x881a;
        aoCheck(capture(fixture,phase,output.blur[phase],diagnostic),"actual linked blur phase captured");
        aoCheck(fixture.active==0x84c9,"actual blur capture restores active selector");
    }
    return output;
}
void packetChecks()
{
    using namespace firedodo_native;
    Filter empty;
    aoCheck(!empty.valid(),"filter without frame/extent invalid");
    empty.frame=71; empty.extent={64,32};
    aoCheck(empty.valid() && empty.validFor(71,{64,32}),"disabled blur needs no unused phase metadata");
    empty.lightMapHdr=false;
    aoCheck(empty.valid(),"disabled raw UNORM format policy valid");
    auto filter=makeFilter();
    aoCheck(filter.validFor(71,{64,32}),"both complete actual blur phases admit red filter");
    aoCheck(!filter.validFor(72,{64,32}) && !filter.validFor(71,{32,64}),"filter frame and extent match exact");
    aoCheck(filter.blur[0].delta==std::array<float,2>{{1,0}} &&
        filter.blur[1].delta==std::array<float,2>{{0,1}},"ordered horizontal and vertical phases retained");
    aoCheck(filter.blur[0].kernel[0][0]==1 && filter.blur[0].kernel[0][1]==2 &&
        filter.blur[0].kernel[1][0]==.8f && filter.blur[0].kernel[1][1]==1.6f,
        "red and green kernel columns remain independent");
    aoCheck(filter.blur[0].distFactor!=filter.blur[1].distFactor &&
        filter.blur[0].kernScale!=filter.blur[1].kernScale,"each invocation retains actual scalar metadata");
    aoCheck(filter.blur[0].depthWrapV==SkyTextureWrap::Repeat &&
        filter.blur[1].depthWrapV==SkyTextureWrap::Mirror &&
        filter.blur[0].lightWrapU==SkyTextureWrap::Mirror &&
        filter.blur[1].lightWrapU==SkyTextureWrap::Clamp,"each phase preserves depth and light wrap semantics");
    auto candidate=filter;
    for(auto& phase:candidate.blur) for(auto& tap:phase.kernel) tap[1]=0;
    aoCheck(candidate.valid(),"red-only filter admits unused zero green weights");
    aoCheck(!candidate.blur[0].valid(0),"red-only validator remains distinct from stricter existing AO contract");
    candidate=filter; candidate.blur[0].kernel[0][0]=0;
    aoCheck(!candidate.valid(),"zero horizontal red center weight rejected");
    candidate=filter; candidate.blur[1].kernel[0][0]=0;
    aoCheck(!candidate.valid(),"zero vertical red center weight rejected");
    for(unsigned phase=0;phase<2;++phase) for(unsigned tap=0;tap<4;++tap) {
        candidate=filter; candidate.blur[phase].kernel[tap][0]=-.1f;
        aoCheck(!candidate.valid(),"negative red tap rejected");
        candidate=filter; candidate.blur[phase].kernel[tap][0]=std::numeric_limits<float>::quiet_NaN();
        aoCheck(!candidate.valid(),"nonfinite red tap rejected");
        candidate=filter; candidate.blur[phase].kernel[tap][2]=std::numeric_limits<float>::infinity();
        aoCheck(!candidate.valid(),"nonfinite tap offset rejected");
    }
    for(unsigned phase=0;phase<2;++phase) {
        candidate=filter; candidate.blur[phase].frame=72;
        aoCheck(!candidate.valid(),"foreign phase frame rejected");
        candidate=filter; candidate.blur[phase].extent={32,64};
        aoCheck(!candidate.valid(),"foreign phase extent rejected");
        candidate=filter; candidate.blur[phase].delta={{1,1}};
        aoCheck(!candidate.valid(),"non-axis phase delta rejected");
        candidate=filter; candidate.blur[phase].delta=filter.blur[1-phase].delta;
        aoCheck(!candidate.valid(),"swapped invocation orientation rejected");
        candidate=filter; candidate.blur[phase].inverseProjection.fill(0);
        aoCheck(!candidate.valid(),"singular phase reconstruction rejected");
        candidate=filter; candidate.blur[phase].distFactor=std::numeric_limits<float>::quiet_NaN();
        aoCheck(!candidate.valid(),"nonfinite per-phase depth distance factor rejected");
        candidate=filter; candidate.blur[phase].kernScale=std::numeric_limits<float>::infinity();
        aoCheck(!candidate.valid(),"nonfinite per-phase kernel scale rejected");
        candidate=filter; candidate.blur[phase].lightWrapU=static_cast<SkyTextureWrap>(9);
        aoCheck(!candidate.valid(),"unknown native light wrap rejected");
    }
    candidate=filter; candidate.frame=0; aoCheck(!candidate.valid(),"zero filter frame rejected");
    candidate=filter; candidate.frame=invalidCompletion; aoCheck(!candidate.valid(),"sentinel filter frame rejected");
    candidate=filter; candidate.extent={16385,32}; aoCheck(!candidate.valid(),"oversized filter extent rejected");
    candidate=filter; candidate.blurEnabled=false; candidate.blur={};
    aoCheck(candidate.valid(),"disabled policy does not require absent blur invocations");
    candidate=filter; candidate.blur[1].inverseProjection[0]*=1.25f;
    aoCheck(candidate.valid(),"phase matrices remain independently owned valid metadata until main camera admission");
    const auto unorm=makeFilter(false);
    aoCheck(unorm.valid() && !unorm.lightMapHdr,"actual raw/final RGBA8 policy independent of half intermediate");
    auto copied=filter;
    filter.blur[0].kernel[1][0]=.03125f;
    aoCheck(copied.blur[0].kernel[1][0]==.8f,"filter owns captured invocation metadata by value");
}
void actualCaptureChecks()
{
    using namespace firedodo_native;
    std::string diagnostic;
    for(unsigned phase=0;phase<2;++phase) {
        auto fixture=aoBlur(phase); Blur output;
        aoCheck(capture(fixture,phase,output,diagnostic),"actual blur observer positive");
        const auto kernel=output.kernel; const auto inverse=output.inverseProjection;
        fixture.uniforms[5].values={91,92,93}; fixture.uniforms[6].values={81,82,83};
        fixture.uniforms[0].values.assign(16,0);
        aoCheck(output.kernel==kernel && output.inverseProjection==inverse,
            "GL caller mutation cannot alter owned phase kernel or inverse");
        fixture=aoBlur(phase); fixture.textures[1].minFilter=fixture.textures[1].magFilter=0x2601;
        aoCheck(capture(fixture,phase,output,diagnostic) && output.depthLinear,
            "actual inherited bilinear depth filter observed for each phase");
        for(int format:{0x881a,0x8058,0x1908}) {
            fixture=aoBlur(phase); fixture.textures[3].format=format;
            aoCheck(capture(fixture,phase,output,diagnostic),"existing observer admits RGBA16F and eight-bit light source formats");
        }
        fixture=aoBlur(phase); fixture.textures[3].minFilter=fixture.textures[3].magFilter=0x2601;
        aoCheck(!capture(fixture,phase,output,diagnostic),"actual light map must retain observed Point sampling");
        fixture=aoBlur(phase); fixture.textures[2].minFilter=fixture.textures[2].magFilter=0x2601;
        aoCheck(!capture(fixture,phase,output,diagnostic),"actual normal map must retain observed Point sampling");
        fixture=aoBlur(phase); fixture.uniforms[5].values[1]=0;
        aoCheck(!capture(fixture,phase,output,diagnostic),"existing shared AO capture remains stricter on green center weight");
        fixture=aoBlur(phase); fixture.uniforms[5].values[0]=0;
        aoCheck(capture(fixture,phase,output,diagnostic),"AO capture alone does not prove positive red center weight");
        Filter filter=makeFilter(); filter.blur[phase]=output;
        aoCheck(!filter.valid(),"red admission independently rejects AO-valid zero red center");
        fixture=aoBlur(phase); fixture.uniforms[6].values[0]=-.1f;
        aoCheck(!capture(fixture,phase,output,diagnostic),"actual observer rejects negative red weights");
        fixture=aoBlur(phase); fixture.uniforms[5].type=0x8b52;
        aoCheck(!capture(fixture,phase,output,diagnostic) && fixture.floatReads==0,
            "malformed vec3 kernel rejected before fixed payload reads");
        fixture=aoBlur(phase); fixture.uniforms[5].size=3;
        aoCheck(!capture(fixture,phase,output,diagnostic) && fixture.floatReads==0,
            "short active kernel array rejected before payload reads");
        fixture=aoBlur(phase); fixture.uniforms[8].location=-1;
        aoCheck(!capture(fixture,phase,output,diagnostic),"missing fourth actual kernel element rejected");
        fixture=aoBlur(phase); fixture.uniforms[2].values={phase==0?0.f:1.f,phase==0?1.f:0.f};
        aoCheck(!capture(fixture,phase,output,diagnostic),"actual wrong invocation delta rejected");
        fixture=aoBlur(phase); fixture.uniforms[1].values={32,64};
        aoCheck(!capture(fixture,phase,output,diagnostic),"actual blur screen resolution must match raster extent");
        fixture=aoBlur(phase); fixture.viewport[1]=1;
        aoCheck(!capture(fixture,phase,output,diagnostic),"actual offset fullscreen viewport rejected");
        fixture=aoBlur(phase); fixture.enabled.insert(0x0bd0);
        aoCheck(capture(fixture,phase,output,diagnostic),
            "existing capture does not claim GL DITHER disabled or emulate its driver pattern");
        aoCheck(fixture.active==0x84c9,"dither observation contract does not mutate texture selector");
    }
    auto filter=makeFilter(); auto fixture=aoBlur(0); aoFixture=&fixture;
    const int queries=fixture.queries;
    aoCheck(filter.valid() && filter.validFor(71,{64,32}) && fixture.queries==queries,
        "reusing copied existing blur packets adds no GL queries");
    for(unsigned phase=0;phase<2;++phase) {
        fixture=aoBlur(phase); fixture.viewport={{0,0,16384,16384}};
        fixture.uniforms[1].values={16384,16384};
        for(auto& entry:fixture.textures) entry.second.width=entry.second.height=16384;
        Blur output;
        aoCheck(capture(fixture,phase,output,diagnostic,71,{16384,16384}),
            "existing main blur observer admits full sixteen-K extent");
    }
}
}
int main()
{
    packetChecks(); actualCaptureChecks();
    std::cout<<"[PASS] Main directional red shadow filter capture: checks="<<aoCheckCount
        <<" actualBlurPhases=2 redColumn=independent greenZeroNative=valid extraGLQueries=0"
        <<" renderedGLImports=0 devices=0 GLContexts=0 waits=0 ditherPatternClaim=0\n";
    return 0;
}
