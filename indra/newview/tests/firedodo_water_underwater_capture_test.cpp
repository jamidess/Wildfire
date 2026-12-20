// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_water_underwater_capture.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <vector>

namespace
{
struct Uniform
{
    const char* name;
    std::uint32_t type;
    int size=1;
    std::vector<float> data;
    int integer=0;
};
struct UnderwaterApiState
{
    int program=7,linked=1,active=0x84c5;
    unsigned error=0;
    int calls=0,floatReads=0,integerReads=0,failCall=-1;
    std::vector<std::string> names;
    std::vector<Uniform> uniforms;
    std::map<int,int> bindings{{2,101},{4,103}};
    int minFilter=0x2601,magFilter=0x2601,wrapS=0x812f,wrapT=0x2901,sampler=0;
    void call() { if(++calls==failCall) error=0x0502; }
    int find(const char* name)
    {
        names.emplace_back(name);
        for(std::size_t i=0;i<uniforms.size();++i) if(names.back()==uniforms[i].name) return static_cast<int>(i);
        return -1;
    }
};
UnderwaterApiState* testCurrentProgram=nullptr;
void integer(unsigned field,int* output)
{
    testCurrentProgram->call();
    switch(field) {
    case 0x8b8d: *output=testCurrentProgram->program; break;
    case 0x84e0: *output=testCurrentProgram->active; break;
    case 0x8b4d: *output=16; break;
    case 0x8069: *output=testCurrentProgram->bindings[testCurrentProgram->active-0x84c0]; break;
    case 0x8919: *output=testCurrentProgram->sampler; break;
    default: std::abort();
    }
}
void programQuery(unsigned,unsigned,int* output) { testCurrentProgram->call(); *output=testCurrentProgram->linked; }
void indices(unsigned,int count,const char* const* names,unsigned* output)
{
    testCurrentProgram->call();
    for(int i=0;i<count;++i) { const int value=testCurrentProgram->find(names[i]); output[i]=value<0?0xffffffffu:static_cast<unsigned>(value); }
}
void metadata(unsigned,int count,const unsigned* input,unsigned field,int* output)
{
    testCurrentProgram->call();
    for(int i=0;i<count;++i) output[i]=field==0x8a37?static_cast<int>(testCurrentProgram->uniforms[input[i]].type):testCurrentProgram->uniforms[input[i]].size;
}
int location(unsigned,const char* name) { testCurrentProgram->call(); return testCurrentProgram->find(name); }
void floats(unsigned,int field,float* output)
{
    testCurrentProgram->call(); ++testCurrentProgram->floatReads;
    const auto& values=testCurrentProgram->uniforms[static_cast<std::size_t>(field)].data;
    std::copy(values.begin(),values.end(),output);
}
void uniformInteger(unsigned,int field,int* output)
{
    testCurrentProgram->call(); ++testCurrentProgram->integerReads; *output=testCurrentProgram->uniforms[static_cast<std::size_t>(field)].integer;
}
unsigned error() { const auto result=testCurrentProgram->error; testCurrentProgram->error=0; return result; }
void active(unsigned unit) { testCurrentProgram->call(); testCurrentProgram->active=static_cast<int>(unit); }
void textureInteger(unsigned,unsigned field,int* output)
{
    testCurrentProgram->call();
    switch(field) {
    case 0x2801: *output=testCurrentProgram->minFilter; break;
    case 0x2800: *output=testCurrentProgram->magFilter; break;
    case 0x2802: *output=testCurrentProgram->wrapS; break;
    case 0x2803: *output=testCurrentProgram->wrapT; break;
    case 0x813c: case 0x884c: *output=0; break;
    default: std::abort();
    }
}
void textureFloat(unsigned,unsigned,float* output) { testCurrentProgram->call(); *output=1.f; }
struct Api
{
    decltype(&integer) glGetIntegerv=&integer;
    decltype(&programQuery) glGetProgramiv=&programQuery;
    decltype(&indices) glGetUniformIndices=&indices;
    decltype(&metadata) glGetActiveUniformsiv=&metadata;
    decltype(&location) glGetUniformLocation=&location;
    decltype(&floats) glGetUniformfv=&floats;
    decltype(&uniformInteger) glGetUniformiv=&uniformInteger;
    decltype(&error) glGetError=&error;
    decltype(&active) glActiveTexture=&active;
    decltype(&textureInteger) glGetTexParameteriv=&textureInteger;
    decltype(&textureFloat) glGetTexParameterfv=&textureFloat;
};
int checks=0;
void check(bool result,const char* message)
{
    ++checks;
    if(!result) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
UnderwaterApiState state()
{
    UnderwaterApiState result;
    // Independent column-major matrices: x/y scaling+translation, GL z=.6z+.2w.
    const std::vector<float> clip={2,0,0,0, 0,3,0,0, 0,0,.6f,0, .25f,-.5f,.2f,1};
    const std::vector<float> model={1,0,0,0, 0,1,0,0, 0,0,1,0, 4,5,-6,1};
    result.uniforms={{"modelview_projection_matrix",0x8b5c,1,clip},
        {"modelview_matrix",0x8b5c,1,model}, {"waterPlane",0x8b52,1,{0,0,1,-3}},
        {"waterFogColor",0x8b52,1,{.1f,.25f,.5f,.8f}},
        {"waterFogDensity",0x1406,1,{2.25f}}, {"waterFogKS",0x1406,1,{.7f}},
        {"eyeVec",0x8b51,1,{4,5,2}}, {"waveDir1",0x8b50,1,{.3f,-.2f}},
        {"waveDir2",0x8b50,1,{-.4f,.1f}}, {"time",0x1406,1,{8.5f}},
        {"refScale",0x1406,1,{.125f}}, {"screenTex",0x8b5e,1,{},2},
        {"exclusionTex",0x8b5e,1,{},4}, {"bumpMap",0x8b5e,1,{},6}};
    return result;
}
firedodo_native::WaterParameters seed()
{
    firedodo_native::WaterParameters result;
    result.underwater=true; result.productionOptics=true;
    result.refScale=999; result.phaseTime=999; return result;
}
bool capture(UnderwaterApiState& source,firedodo_native::WaterParameters& output,
    firedodo_native::WaterDrawMatrices& matrices,std::string& diagnostic)
{
    testCurrentProgram=&source; Api api;
    return firedodo_native::captureWaterUnderwaterDrawState(api,7,output,matrices,diagnostic);
}
void validDraws()
{
    auto source=state(); auto output=seed(); firedodo_native::WaterDrawMatrices matrices; std::string diagnostic;
    check(capture(source,output,matrices,diagnostic),"actual linked underwater draw");
    check(output.underwaterFog.captured && output.underwaterFog.waterPlane[3]==-3 &&
        output.underwaterFog.fogColor[2]==.5f && output.underwaterFog.density==2.25f &&
        output.underwaterFog.ks==.7f && output.fogDensity==2.25f,"owned effective fog packet");
    check(output.phaseTime==8.5f && output.refScale==.125f && output.eye[1]==5 &&
        output.waveDirection1[0]==.3f && output.waveDirection2[1]==.1f,"linked wave and below refraction scale");
    check(matrices.modelViewProjection[0]==2 && matrices.modelViewProjection[5]==3 &&
        matrices.modelViewProjection[10]==.3f && matrices.modelViewProjection[11]==.6f &&
        matrices.modelView[3]==4 && matrices.modelView[7]==5 && matrices.modelView[11]==-6 &&
        matrices.glModelViewProjection[11]==.2f && matrices.validReferenceClip(),"column-major transpose and D3D z conversion");
    check(std::find(source.names.begin(),source.names.end(),"normal_matrix")==source.names.end() &&
        std::find(source.names.begin(),source.names.end(),"kd")==source.names.end(),"optimized inactive matrix and kd never queried");
    source.uniforms[3].data[2]=99;
    check(output.underwaterFog.fogColor[2]==.5f,"uniform storage mutation cannot alter captured generation");
    source=state(); source.uniforms[0].data={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; output=seed();
    check(capture(source,output,matrices,diagnostic) && matrices.modelViewProjection[10]==.5f &&
        matrices.modelViewProjection[11]==.5f,"identity GL clip maps near/far exactly");
}
void rejectedDraws()
{
    for(int control=0;control<10;++control)
    {
        auto source=state(); auto output=seed(); firedodo_native::WaterDrawMatrices matrices; std::string diagnostic;
        switch(control) {
        case 0: source.uniforms[2].type=0x8b51; break;
        case 1: source.uniforms[4].size=2; break;
        case 2: source.uniforms.erase(source.uniforms.begin()+5); break;
        case 3: source.program=8; break;
        case 4: source.linked=0; break;
        case 5: source.error=0x0500; break;
        case 6: source.uniforms[4].data[0]=-1; break;
        case 7: source.uniforms[0].data[0]=(std::numeric_limits<float>::quiet_NaN)(); break;
        case 8: source.uniforms[2].data={0,0,0,-3}; break;
        case 9: source.uniforms[5].data[0]=-1; break;
        }
        check(!capture(source,output,matrices,diagnostic),"unsupported linked draw rejected");
        check(!output.underwaterFog.captured && !matrices.glClipCaptured && !diagnostic.empty(),"draw rejection atomically clears packet");
        if(control<6) check(source.floatReads==0,"metadata/state rejected before fixed-size float read");
    }
    // Inject errors at each real query boundary, including late payload reads.
    for(int fail:{1,2,3,4,5,6,9,17,18,23,27})
    {
        auto source=state(); source.failCall=fail; auto output=seed();
        firedodo_native::WaterDrawMatrices matrices; std::string diagnostic;
        check(!capture(source,output,matrices,diagnostic) && !output.underwaterFog.captured,
            "GL query error cannot publish a partial draw");
    }
}
void samplers()
{
    auto source=state(); testCurrentProgram=&source; Api api; firedodo_native::WaterSceneSampling output; std::string diagnostic;
    check(firedodo_native::captureWaterUnderwaterSceneSampling(api,7,{{101,0,103}},output,diagnostic),
        "actual underwater scene bindings need no depth texture");
    check(output.captured && output.depthUnused && output.samplers[0].v==firedodo_native::WaterSceneAddress::Repeat &&
        source.active==0x84c5 && std::find(source.names.begin(),source.names.end(),"depthMap")==source.names.end(),
        "unused depth metadata and active texture restoration");
    for(int control=0;control<5;++control)
    {
        source=state(); testCurrentProgram=&source;
        switch(control) {
        case 0: source.uniforms[11].type=0x1404; break;
        case 1: source.uniforms[12].size=2; break;
        case 2: source.bindings[4]=999; break;
        case 3: source.sampler=17; break;
        case 4: source.minFilter=0x2703; break;
        }
        check(!firedodo_native::captureWaterUnderwaterSceneSampling(api,7,{{101,0,103}},output,diagnostic) &&
            !output.captured && !output.depthUnused && source.active==0x84c5,"unsupported sampler atomic restore");
        if(control<2) check(source.integerReads==0,"sampler shape validated before scalar read");
    }
    source=state(); testCurrentProgram=&source;
    check(!firedodo_native::captureWaterSceneSampling(api,7,{{101,0,103}},output,diagnostic),
        "ordinary above-water path still requires depthMap");
}
}
int main()
{
    validDraws(); rejectedDraws(); samplers();
    std::cout<<"PASS underwater linked capture CPU checks="<<checks<<" no GL image or GPU execution\n";
    return 0;
}
