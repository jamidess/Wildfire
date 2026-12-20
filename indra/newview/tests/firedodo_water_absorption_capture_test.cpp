// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_water_absorption_capture.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

namespace
{
struct AbsorptionUniform
{
    const char* name;
    std::uint32_t type;
    int size=1;
    int location=0;
    std::vector<float> payload;
};
struct AbsorptionApiState
{
    int program=7,linked=1,viewport[4]={0,0,64,32};
    unsigned error=0;
    int queries=0,floatReads=0,failQuery=-1;
    std::vector<AbsorptionUniform> uniforms;
    void queried() { if(++queries==failQuery) error=0x0502; }
};
AbsorptionApiState* absorptionTestState=nullptr;
void testInteger(unsigned field,int* output)
{
    auto& s=*absorptionTestState; s.queried();
    if(field==0x8b8d) *output=s.program;
    else if(field==0x0ba2) std::copy(s.viewport,s.viewport+4,output);
    else std::abort();
}
void testProgram(unsigned,unsigned,int* output)
{ absorptionTestState->queried(); *output=absorptionTestState->linked; }
int findUniform(const char* name)
{
    const auto& uniforms=absorptionTestState->uniforms;
    for(std::size_t i=0;i<uniforms.size();++i) if(std::string(name)==uniforms[i].name) return static_cast<int>(i);
    return -1;
}
void testIndices(unsigned,int count,const char* const* names,unsigned* output)
{
    absorptionTestState->queried();
    for(int i=0;i<count;++i) { const int found=findUniform(names[i]); output[i]=found<0?0xffffffffu:static_cast<unsigned>(found); }
}
void testMetadata(unsigned,int count,const unsigned* input,unsigned field,int* output)
{
    absorptionTestState->queried();
    for(int i=0;i<count;++i) {
        const auto& uniform=absorptionTestState->uniforms[input[i]];
        output[i]=field==0x8a37?static_cast<int>(uniform.type):uniform.size;
    }
}
int testLocation(unsigned,const char* name)
{
    absorptionTestState->queried(); const int found=findUniform(name);
    return found<0?-1:absorptionTestState->uniforms[static_cast<std::size_t>(found)].location;
}
void testFloats(unsigned,int location,float* output)
{
    absorptionTestState->queried(); ++absorptionTestState->floatReads;
    for(const auto& uniform:absorptionTestState->uniforms) if(uniform.location==location) {
        std::copy(uniform.payload.begin(),uniform.payload.end(),output); return;
    }
    std::abort();
}
unsigned testError()
{ const auto value=absorptionTestState->error; absorptionTestState->error=0; return value; }
struct Api
{
    decltype(&testInteger) glGetIntegerv=&testInteger;
    decltype(&testProgram) glGetProgramiv=&testProgram;
    decltype(&testIndices) glGetUniformIndices=&testIndices;
    decltype(&testMetadata) glGetActiveUniformsiv=&testMetadata;
    decltype(&testLocation) glGetUniformLocation=&testLocation;
    decltype(&testFloats) glGetUniformfv=&testFloats;
    decltype(&testError) glGetError=&testError;
};
int checkCount=0;
void check(bool result,const char* message)
{
    ++checkCount;
    if(!result) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
AbsorptionApiState makeState()
{
    AbsorptionApiState result;
    // Off-axis GL perspective: a=2,b=3,c=.25,d=-.2,near=1,far=100.
    // The inverse below is derived analytically, in actual GL column storage.
    result.uniforms={{"waterPlane",0x8b52,1,3,{.6f,0,.8f,-4}},
        {"inv_proj",0x8b5c,1,9,{.5f,0,0,0, 0,1.f/3.f,0,0,
            0,0,0,-99.f/200.f, .125f,-.2f/3.f,-1,101.f/200.f}}};
    return result;
}
bool capture(AbsorptionApiState& state,firedodo_native::WaterAbsorptionSnapshot& output,
    std::string& diagnostic,firedodo_native::Id frame=25,firedodo_native::Extent extent={64,32})
{
    absorptionTestState=&state; Api api;
    return firedodo_native::captureWaterAbsorption(api,7,frame,extent,output,diagnostic);
}
std::array<double,3> reconstruct(const firedodo_native::WaterAbsorptionSnapshot& packet,
    double x,double y,double depth)
{
    const double clip[4]={x,y,depth,1}; double eye[4]={};
    for(unsigned component=0;component<4;++component)
        for(unsigned row=0;row<4;++row) eye[component]+=clip[row]*packet.inverseProjection[row*4+component];
    return {{eye[0]/eye[3],eye[1]/eye[3],eye[2]/eye[3]}};
}
void positives()
{
    auto state=makeState(); firedodo_native::WaterAbsorptionSnapshot packet; std::string diagnostic;
    check(capture(state,packet,diagnostic) && packet.valid(),"bound linked tilted-plane packet");
    check(packet.frame==25 && packet.extent.width==64 && packet.extent.height==32 &&
        packet.waterPlane==std::array<float,4>{{.6f,0,.8f,-4}},"exact owned frame/extent/plane");
    // Project real eye points with the ORIGINAL analytical GL projection,
    // then reconstruct from its [0,1] depth using the captured ROW packet.
    for(const std::array<double,3> position: {std::array<double,3>{{1.5,-2,-12}},
        std::array<double,3>{{-.2,.1,-1}},std::array<double,3>{{8,6,-80}}})
    {
        const double clipX=2*position[0]+.25*position[2];
        const double clipY=3*position[1]-.2*position[2];
        const double clipZ=-(101.0/99)*position[2]-200.0/99;
        const double clipW=-position[2];
        const auto actual=reconstruct(packet,clipX/clipW,clipY/clipW,(clipZ/clipW+1)*.5);
        check(std::abs(actual[0]-position[0])<.0003 && std::abs(actual[1]-position[1])<.0003 &&
            std::abs(actual[2]-position[2])<.003,"perspective native-depth reconstruction matches independent eye point");
    }
    const auto originalPlane=packet.waterPlane; state.uniforms[0].payload[3]=100;
    state.uniforms[1].payload.assign(16,0);
    check(packet.waterPlane==originalPlane && packet.valid(),"source mutation cannot change captured packet");
    state=makeState(); state.uniforms[1].payload={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    check(capture(state,packet,diagnostic,26),"fresh frame replaces prior capture");
    const auto eye=reconstruct(packet,.2,-.4,.25);
    check(packet.frame==26 && eye[0]==.2 && eye[1]==-.4 && eye[2]==-.5,"identity inverse still converts native z once");
}
void negatives()
{
    for(int control=0;control<15;++control)
    {
        auto state=makeState(); firedodo_native::WaterAbsorptionSnapshot packet; std::string diagnostic;
        check(capture(state,packet,diagnostic),"negative starts with previous valid generation");
        state.queries=state.floatReads=0;
        auto frame=firedodo_native::Id(25); firedodo_native::Extent extent={64,32};
        switch(control) {
        case 0: frame=0; break;
        case 1: frame=firedodo_native::invalidCompletion; break;
        case 2: extent={32,32}; break;
        case 3: state.program=8; break;
        case 4: state.linked=0; break;
        case 5: state.uniforms[0].type=0x8b51; break;
        case 6: state.uniforms[1].size=2; break;
        case 7: state.uniforms[1].location=-1; break;
        case 8: state.uniforms.erase(state.uniforms.begin()); break;
        case 9: state.uniforms[0].payload[0]=(std::numeric_limits<float>::infinity)(); break;
        case 10: state.uniforms[0].payload={0,0,2,-4}; break;
        case 11: state.uniforms[1].payload.assign(16,0); break;
        case 12: state.error=0x0500; break;
        case 13: state.uniforms[1].payload[10]=(std::numeric_limits<float>::quiet_NaN)(); break;
        case 14: state.uniforms[0].size=2; break;
        }
        check(!capture(state,packet,diagnostic,frame,extent) && !packet.valid() && packet.frame==0 &&
            !diagnostic.empty(),"invalid state atomically clears old generation");
        if(control<9 || control==12 || control==14) check(state.floatReads==0,"preflight metadata precedes fixed-size payload reads");
        if(control==12) check(state.queries==0,"pre-existing GL error rejected without draining query loop");
    }
    for(int fail=1;fail<=10;++fail)
    {
        auto state=makeState(); state.failQuery=fail; firedodo_native::WaterAbsorptionSnapshot packet; std::string diagnostic;
        check(!capture(state,packet,diagnostic) && packet.frame==0 && !packet.valid(),"each GL query error is atomic");
    }
    auto state=makeState(); absorptionTestState=&state; Api api; api.glGetUniformIndices=nullptr;
    firedodo_native::WaterAbsorptionSnapshot packet; std::string diagnostic;
    check(!firedodo_native::captureWaterAbsorption(api,7,25,{64,32},packet,diagnostic) && state.queries==0,
        "missing entry point has no GL side effect");
    state=makeState(); check(capture(state,packet,diagnostic) && packet.valid(),"retry after failed admission succeeds");
}
}
int main()
{
    positives(); negatives();
    std::cout<<"PASS water absorption linked capture CPU checks="<<checkCount<<" no GL writes/images or GPU execution\n";
    return 0;
}
