// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_main_contact_capture.h"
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
AoApiFixture mainFixture(int mode=1)
{
    AoApiFixture fixture;
    aoAdd(fixture,"rtx_contact_shadows",0x1404,{},mode);
    aoAdd(fixture,"projection_matrix",0x8b5c,
        {2,0,0,0, 0,3,0,0, .25f,-.2f,-101.f/99.f,-1, 0,0,-200.f/99.f,0});
    aoAdd(fixture,"inv_proj",0x8b5c,aoGlInverse());
    aoAdd(fixture,"screen_res",0x8b50,{64,32});
    aoAdd(fixture,"depthMap",0x8b5e,{},1);
    aoAdd(fixture,"cube_snapshot",0x1404,{},0);
    AoTexture depth; depth.name=901; depth.format=0x81a6;
    fixture.textures[1]=depth;
    return fixture;
}
using Parameters=firedodo_native::DirectionalContactShadowParameters;
bool same(const Parameters& a,const Parameters& b)
{
    return a.frame==b.frame && a.extent.width==b.extent.width && a.extent.height==b.extent.height &&
        a.enabled==b.enabled && a.depthLinear==b.depthLinear &&
        a.projection==b.projection && a.inverseProjection==b.inverseProjection &&
        a.screenResolution==b.screenResolution && a.depthWrapU==b.depthWrapU && a.depthWrapV==b.depthWrapV;
}
bool capture(AoApiFixture& fixture,Parameters& output,std::string& diagnostic,
    unsigned expectedDepth=901,firedodo_native::Id frame=41,firedodo_native::Extent extent={64,32},
    bool clipControl=true,bool anisotropy=true)
{
    aoFixture=&fixture; AoApi api;
    return firedodo_native::captureMainContactShadowParameters(api,7,frame,extent,
        expectedDepth,output,diagnostic,clipControl,anisotropy);
}
template<class Mutation>
void rejects(Mutation mutation,const char* message,bool noPayload=false)
{
    auto fixture=mainFixture(); mutation(fixture);
    Parameters output; output.frame=123; output.extent={7,9}; output.projection.fill(19);
    const auto before=output; const int original=fixture.active;
    std::string diagnostic;
    aoCheck(!capture(fixture,output,diagnostic),message);
    aoCheck(!diagnostic.empty() && same(output,before),"failed observation keeps caller output and names reason");
    aoCheck(fixture.active==original,"failed observation restores actual active texture selector");
    if(noPayload) aoCheck(fixture.floatReads==0 && fixture.intReads==0,
        "all linked uniform shapes proved before payload reads");
}
void parameterChecks()
{
    auto fixture=mainFixture(); Parameters output; std::string diagnostic;
    aoCheck(capture(fixture,output,diagnostic),"effective linked main contact positive");
    aoCheck(output.enabled && output.frame==41 && output.validFor(41,{64,32}),"owned enabled main metadata");
    aoCheck(output.projection[2]==.25f && output.projection[6]==-.2f &&
        output.projection[14]==-1 && output.inverseProjection[3]==.125f,
        "raw GL column bytes transposed once to row-major column-vector matrices");
    aoCheck(output.screenResolution==std::array<float,2>{{64,32}} && !output.depthLinear,
        "actual linked screen resolution and point depth filter");
    aoCheck(fixture.active==0x84c9,"successful observation restores active texture selector");
    aoCheck(!output.validFor(42,{64,32}) && !output.validFor(41,{32,64}),"native packet rejects foreign frame or extent");
    auto candidate=output; candidate.frame=0; aoCheck(!candidate.valid(),"zero frame invalid");
    candidate=output; candidate.frame=firedodo_native::invalidCompletion;
    aoCheck(!candidate.valid(),"invalid completion frame invalid");
    candidate=output; candidate.extent={0,32}; aoCheck(!candidate.valid(),"zero main extent invalid");
    candidate=output; candidate.extent={16385,32}; aoCheck(!candidate.valid(),"oversized main extent invalid");
    candidate=output; candidate.projection[0]=-2; aoCheck(!candidate.valid(),"negative perspective focal invalid");
    candidate=output; candidate.projection[14]=1; aoCheck(!candidate.valid(),"wrong GL perspective handedness invalid");
    candidate=output; candidate.inverseProjection[0]+=.1f; aoCheck(!candidate.valid(),"inconsistent projection inverse invalid");
    candidate=output; candidate.projection[1]=std::numeric_limits<float>::quiet_NaN();
    aoCheck(!candidate.valid(),"nonfinite projection invalid");
    candidate=output; candidate.inverseProjection[2]=std::numeric_limits<float>::infinity();
    aoCheck(!candidate.valid(),"nonfinite inverse projection invalid");
    candidate=output; candidate.screenResolution[1]=0; aoCheck(!candidate.valid(),"zero linked screen resolution invalid");
    candidate=output; candidate.screenResolution[0]=16385; aoCheck(!candidate.valid(),"oversized linked screen resolution invalid");
    candidate=output; candidate.depthWrapU=static_cast<firedodo_native::SkyTextureWrap>(9);
    aoCheck(!candidate.valid(),"unsupported native depth wrap invalid");
    candidate=output; candidate.enabled=false; aoCheck(candidate.valid(),"disabled packet retains valid actual projection");
    candidate.projection.fill(0); aoCheck(!candidate.valid(),"disabled mode does not excuse invalid projection");
    fixture=mainFixture(0);
    aoCheck(capture(fixture,output,diagnostic) && !output.enabled && output.valid(),
        "linked mode zero observed instead of inferred enabled preference");
    aoCheck(fixture.floatReads==3 && fixture.intReads==3,
        "disabled linked main mode still observes all actual projection and sampler payloads");
    fixture=mainFixture(); fixture.viewport={{0,0,16384,16384}};
    fixture.textures[1].width=16384; fixture.textures[1].height=16384;
    fixture.uniforms[3].values={16384,16384};
    aoCheck(capture(fixture,output,diagnostic,901,41,{16384,16384}) && output.valid(),
        "main packet admits full 16384 extent without impostor 512 cap");
    fixture=mainFixture(); fixture.uniforms[3].values={128,48};
    aoCheck(capture(fixture,output,diagnostic) && output.screenResolution==std::array<float,2>{{128,48}},
        "actual linked PCF resolution preserved independently from raster extent");
    for(int format:{0x81a6,0x8cac,0x822e}) {
        fixture=mainFixture(); fixture.textures[1].format=format;
        aoCheck(capture(fixture,output,diagnostic),"D24 D32F and scalar R32F normalized depth admitted");
    }
    fixture=mainFixture(); fixture.textures[1].minFilter=fixture.textures[1].magFilter=0x2601;
    aoCheck(capture(fixture,output,diagnostic) && output.depthLinear,
        "inherited effective bilinear depth filter observed");
    fixture=mainFixture(); fixture.textures[1].s=0x2901; fixture.textures[1].t=0x8370;
    aoCheck(capture(fixture,output,diagnostic) && output.depthWrapU==firedodo_native::SkyTextureWrap::Repeat &&
        output.depthWrapV==firedodo_native::SkyTextureWrap::Mirror,"effective depth wrap modes observed");
    fixture=mainFixture();
    const auto before=output;
    aoCheck(!capture(fixture,output,diagnostic,902) && same(output,before),"foreign rendered depth binding rejected without output mutation");
    aoCheck(fixture.active==0x84c9,"foreign depth rejection restores selector");
    fixture=mainFixture();
    aoCheck(!capture(fixture,output,diagnostic,0) && fixture.queries==0,"missing expected target rejected without GL queries");
    fixture=mainFixture();
    aoCheck(!capture(fixture,output,diagnostic,901,0),"observer rejects zero source frame");
    fixture=mainFixture();
    aoCheck(!capture(fixture,output,diagnostic,901,41,{16385,32}),"observer rejects oversized extent");
}
void observerNegatives()
{
    for(std::size_t field=0;field<6;++field) {
        rejects([&](auto& f){ f.uniforms[field].type=0x8b52; },"wrong linked uniform type rejected",true);
        rejects([&](auto& f){ f.uniforms[field].size=2; },"uniform array payload rejected",true);
        rejects([&](auto& f){ f.uniforms[field].name+="[0]"; },"indexed linked scalar rejected",true);
        rejects([&](auto& f){ f.uniforms[field].location=-1; },"missing linked uniform location rejected",true);
    }
    rejects([](auto& f){ f.uniforms[0].integer=2; },"unknown contact selector rejected");
    rejects([](auto& f){ f.uniforms[0].integer=-1; },"negative contact selector rejected");
    rejects([](auto& f){ f.uniforms[5].integer=1; },"cube snapshot cannot become main contact metadata");
    rejects([](auto& f){ f.uniforms[1].values[0]=std::numeric_limits<float>::quiet_NaN(); },"bad linked perspective rejected");
    rejects([](auto& f){ f.uniforms[2].values[0]+=.2f; },"bad linked inverse rejected");
    rejects([](auto& f){ f.uniforms[3].values[0]=std::numeric_limits<float>::infinity(); },"nonfinite linked resolution rejected");
    rejects([](auto& f){ f.uniforms[4].integer=16; },"out-of-range depth sampler unit rejected");
    rejects([](auto& f){ f.uniforms[4].integer=-1; },"negative depth sampler unit rejected");
    rejects([](auto& f){ f.program=8; },"foreign current program rejected",true);
    rejects([](auto& f){ f.linked=0; },"unlinked program rejected",true);
    rejects([](auto& f){ f.viewport[0]=1; },"offset viewport rejected",true);
    rejects([](auto& f){ f.viewport[2]=32; },"different raster extent rejected",true);
    rejects([](auto& f){ f.enabled.insert(0x0be2); },"blended main shadow draw rejected",true);
    rejects([](auto& f){ f.enabled.erase(0x0b71); },"disabled depth test rejected",true);
    rejects([](auto& f){ f.depthFunction=0x0203; },"non-always fullscreen depth rejected",true);
    rejects([](auto& f){ f.depthWrite=1; },"depth writing fullscreen draw rejected",true);
    rejects([](auto& f){ f.colorMask[0]=0; },"partial lightmap color mask rejected",true);
    rejects([](auto& f){ f.cullFace=0x0404; },"culled screen triangle rejected",true);
    rejects([](auto& f){ f.range[0]=.2; },"nonstandard depth range rejected",true);
    rejects([](auto& f){ f.clipOrigin=0x8ca2; },"wrong clip origin rejected",true);
    rejects([](auto& f){ f.clipDepth=0x935f; },"zero-to-one GL clip mode rejected",true);
    rejects([](auto& f){ f.enabled.insert(0x3000); },"enabled clip plane rejected",true);
    rejects([](auto& f){ f.enabled.insert(0x0c11); f.scissor[2]=32; },"partial scissor rejected",true);
    rejects([](auto& f){ f.error=0x0502; },"preexisting GL error rejected",true);
    rejects([](auto& f){ f.textures[1].name=0; },"missing main depth texture rejected");
    rejects([](auto& f){ f.textures[1].sampler=1; },"unobserved sampler object rejected");
    rejects([](auto& f){ f.textures[1].width=32; },"foreign-sized depth rejected");
    rejects([](auto& f){ f.textures[1].format=0x8058; },"color image cannot substitute main depth");
    rejects([](auto& f){ f.textures[1].compare=0x884e; },"comparison depth cannot substitute raw depth");
    rejects([](auto& f){ f.textures[1].minFilter=0x2703; },"mipmapped depth filter rejected");
    rejects([](auto& f){ f.textures[1].magFilter=0x2601; },"mixed point-linear depth filter rejected");
    rejects([](auto& f){ f.textures[1].s=0x812d; },"unsupported depth wrap rejected");
    rejects([](auto& f){ f.textures[1].base=1; },"nonzero depth base level rejected");
    rejects([](auto& f){ f.textures[1].swizzle[0]=0x1904; },"swizzled depth rejected");
    rejects([](auto& f){ f.textures[1].bias=.1f; },"depth LOD bias rejected");
    rejects([](auto& f){ f.textures[1].minLod=1; },"depth LOD exclusion rejected");
    rejects([](auto& f){ f.textures[1].maxLod=-1; },"negative depth max LOD rejected");
    rejects([](auto& f){ f.textures[1].anisotropy=2; },"unmodeled anisotropy rejected");
    auto fixture=mainFixture(); Parameters output; std::string diagnostic;
    aoCheck(capture(fixture,output,diagnostic),"query fault census positive");
    const int queries=fixture.queries;
    for(int query=1;query<=queries;++query) {
        // Every GL metadata/query failure is fail-closed. The active selector
        // restore call itself restores the state even when our mock flags its
        // GL error, which is then explicitly observed by the caller.
        rejects([&](auto& f){ f.failQuery=query; },"injected GL query error rejected");
    }
}
}
int main()
{
    parameterChecks(); observerNegatives();
    std::cout<<"[PASS] Main opaque deferred contact observer: checks="<<aoCheckCount
        <<" mainExtentMax=16384 linkedMode=0,1 depthFilter=point,linear"
        <<" depthWrap=clamp,repeat,mirror renderedGLDepthImports=0 devices=0 GLContexts=0 waits=0\n";
    return 0;
}
