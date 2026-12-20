// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_impostor_probe_capture.h"
#include <cstring>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace impostor_probe_test
{
using namespace firedodo_native;
static unsigned checks=0,captures=0;
static void check(bool value,const char* message) { ++checks; if(!value) throw std::runtime_error(message); }
struct Api
{
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetProgramiv;
    std::function<void(std::uint32_t,int,const char* const*,std::uint32_t*)> glGetUniformIndices;
    std::function<void(std::uint32_t,int,const std::uint32_t*,std::uint32_t,int*)> glGetActiveUniformsiv;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<std::uint32_t(std::uint32_t,const char*)> glGetUniformBlockIndex;
    std::function<void(std::uint32_t,std::uint32_t,std::uint32_t,int*)> glGetActiveUniformBlockiv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetIntegeri_v;
    std::function<void(std::uint32_t,std::uint32_t,std::int64_t*)> glGetInteger64i_v;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetNamedBufferParameteriv;
    std::function<void(std::uint32_t,std::ptrdiff_t,std::ptrdiff_t,void*)> glGetNamedBufferSubData;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<std::uint32_t()> glGetError;
};
struct Field
{
    const char* name;
    int type,size,block,offset,stride;
    bool present=true;
};
struct Mock
{
    static constexpr std::uint32_t program=123,block=7;
    Api api;
    ImpostorDefaultProbeBindingExpected expected;
    std::array<Field,6> fields{{{"irradianceProbes",0x900c,1,-1,-1,0},
        {"env_mat",0x8b5b,1,-1,-1,0},{"refSphere[0]",0x8b52,256,7,16448,16},
        {"refParams[0]",0x8b52,256,7,20544,16},{"refIndex[0]",0x8b55,256,7,24656,16},
        {"refmapCount",0x1404,1,7,49232,0}}};
    std::array<float,9> environmentGL{};
    std::vector<unsigned char> bytes;
    int current=123,linked=1,blockSize=49248,binding=3,bindingLimit=16,buffer=603,bufferSize=49248;
    int unit=5,units=32,active=0x84c2,texture=701,sampler=0;
    std::int64_t rangeStart=0,rangeSize=49248;
    std::uint32_t error=0;
    bool blockPresent=true,missingLocation=false,throwPayload=false;
    unsigned calls=0,errorAt=0,payloadReads=0,activeWrites=0;
    void step() { if(++calls==errorAt) error=0x502; }
    void id(std::uint32_t value) { if(value!=program) error=0x502; }
    template<class Value> void put(std::ptrdiff_t offset,const Value& value) {
        std::memcpy(bytes.data()+offset,&value,sizeof(value));
    }
    Mock() : bytes(49248,0) {
        expected.irradianceTexture=701; expected.uniformBuffer=603; expected.uniformBufferBytes=49248;
        expected.environmentTransform={{0,-1,0,1,0,0,0,0,1}};
        expected.sphere={{.25f,-.5f,1.f,4096.f}}; expected.parameters={{.7f,1.f,.6f,-4096.f}};
        expected.index={{0,-1,0,0}};
        for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column)
            environmentGL[column*3+row]=expected.environmentTransform[row*3+column];
        put(expected.sphereOffset,expected.sphere); put(expected.parametersOffset,expected.parameters);
        put(expected.indexOffset,expected.index); put(expected.countOffset,expected.count);
        api.glGetIntegerv=[this](std::uint32_t name,int* result) {
            step();
            if(name==0x8b8d) *result=current; else if(name==0x8a2f) *result=bindingLimit;
            else if(name==0x8b4d) *result=units; else if(name==0x84e0) *result=active;
            else if(name==0x900a) *result=active==0x84c0+unit?texture:0;
            else if(name==0x8919) *result=active==0x84c0+unit?sampler:0;
            else error=0x502;
        };
        api.glGetProgramiv=[this](std::uint32_t value,std::uint32_t name,int* result) {
            step(); id(value); if(name!=0x8b82) error=0x502; *result=linked;
        };
        api.glGetUniformIndices=[this](std::uint32_t value,int count,const char* const* names,std::uint32_t* result) {
            step(); id(value);
            for(int at=0;at<count;++at) {
                result[at]=0xffffffffu;
                for(unsigned field=0;field<fields.size();++field)
                    if(fields[field].present && std::strcmp(names[at],fields[field].name)==0) result[at]=field;
            }
        };
        api.glGetActiveUniformsiv=[this](std::uint32_t value,int count,const std::uint32_t* indices,std::uint32_t name,int* result) {
            step(); id(value);
            for(int at=0;at<count;++at) {
                if(indices[at]>=fields.size()) { error=0x502; return; }
                const auto& field=fields[indices[at]];
                if(name==0x8a37) result[at]=field.type; else if(name==0x8a38) result[at]=field.size;
                else if(name==0x8a3a) result[at]=field.block; else if(name==0x8a3b) result[at]=field.offset;
                else if(name==0x8a3c) result[at]=field.stride; else error=0x502;
            }
        };
        api.glGetUniformLocation=[this](std::uint32_t value,const char* name) {
            step(); id(value); if(missingLocation) return -1;
            return std::strcmp(name,"irradianceProbes")==0?21:std::strcmp(name,"env_mat")==0?22:-1;
        };
        api.glGetUniformiv=[this](std::uint32_t value,int location,int* result) {
            step(); id(value); if(location!=21) error=0x502; *result=unit;
        };
        api.glGetUniformfv=[this](std::uint32_t value,int location,float* result) {
            step(); id(value); if(location!=22) error=0x502;
            std::copy(environmentGL.begin(),environmentGL.end(),result);
        };
        api.glGetUniformBlockIndex=[this](std::uint32_t value,const char* name) {
            step(); id(value); return blockPresent&&std::strcmp(name,"ReflectionProbes")==0?block:0xffffffffu;
        };
        api.glGetActiveUniformBlockiv=[this](std::uint32_t value,std::uint32_t index,std::uint32_t name,int* result) {
            step(); id(value); if(index!=block) error=0x502;
            if(name==0x8a40) *result=blockSize; else if(name==0x8a3f) *result=binding; else error=0x502;
        };
        api.glGetIntegeri_v=[this](std::uint32_t name,std::uint32_t index,int* result) {
            step(); if(name!=0x8a28 || index!=static_cast<std::uint32_t>(binding)) error=0x502; *result=buffer;
        };
        api.glGetInteger64i_v=[this](std::uint32_t name,std::uint32_t index,std::int64_t* result) {
            step(); if(index!=static_cast<std::uint32_t>(binding)) error=0x502;
            if(name==0x8a29) *result=rangeStart; else if(name==0x8a2a) *result=rangeSize; else error=0x502;
        };
        api.glGetNamedBufferParameteriv=[this](std::uint32_t value,std::uint32_t name,int* result) {
            step(); if(value!=expected.uniformBuffer || name!=0x8764) error=0x502; *result=bufferSize;
        };
        api.glGetNamedBufferSubData=[this](std::uint32_t value,std::ptrdiff_t offset,std::ptrdiff_t size,void* result) {
            step(); ++payloadReads; if(throwPayload) throw std::runtime_error("mock buffer query exception");
            if(value!=expected.uniformBuffer || offset<0 || size<0 ||
               static_cast<std::uint64_t>(offset)+static_cast<std::uint64_t>(size)>bytes.size()) { error=0x502; return; }
            std::memcpy(result,bytes.data()+offset,static_cast<std::size_t>(size));
        };
        api.glActiveTexture=[this](std::uint32_t value) { step(); ++activeWrites; active=static_cast<int>(value); };
        api.glGetError=[this]() { const auto value=error; error=0; return value; };
    }
    Mock(const Mock&)=delete;
    Mock& operator=(const Mock&)=delete;
};
static ImpostorDefaultProbeBindingObservation seed;
static ImpostorDefaultProbeBindingObservation accepts(Mock& mock) {
    ImpostorDefaultProbeBindingObservation result; std::string diagnostic;
    const auto prior=mock.active;
    check(captureImpostorDefaultProbeBindings(mock.api,Mock::program,mock.expected,result,diagnostic)&&
        result.valid()&&diagnostic.empty(),"actual linked default probe metadata admits an immutable owned observation");
    check(mock.active==prior&&mock.payloadReads==4,"successful metadata reads preserve active unit and read only four UBO fields");
    ++captures; return result;
}
static void rejects(Mock& mock,bool beforePayload=true,const ImpostorDefaultProbeBindingExpected* expected=nullptr) {
    auto output=seed; std::string diagnostic;
    const auto prior=mock.active;
    check(!captureImpostorDefaultProbeBindings(mock.api,Mock::program,expected?*expected:mock.expected,output,diagnostic)&&
        !output.captured&&!output.valid()&&!diagnostic.empty(),"invalid probe observation clears a formerly valid packet with a named refusal");
    check(mock.active==prior,"all rejected observation paths restore the original active texture unit");
    if(beforePayload) check(mock.payloadReads==0,"metadata, binding and reflected shape rejection precede all UBO payload reads");
}
static void run() {
    Mock valid; seed=accepts(valid);
    check(seed.environmentTransform==valid.expected.environmentTransform&&seed.sphere==valid.expected.sphere&&
        seed.parameters==valid.expected.parameters&&seed.index==valid.expected.index&&seed.count==1,
        "asymmetric GL column matrix is transposed exactly once and all observed UBO fields are copied");
    const auto saved=seed;
    valid.bytes.assign(valid.bytes.size(),0); valid.expected.sphere={}; valid.environmentGL={};
    check(seed.sphere==saved.sphere&&seed.environmentTransform==saved.environmentTransform,
        "caller and driver metadata mutations cannot alter the captured owned packet");
    { Mock mock; mock.fields[5].present=false; const auto observed=accepts(mock);
      check(observed.count==1,"legitimately inactive level-zero count is read at the verified full-schema ABI slot"); }
    { Mock mock; for(unsigned at=2;at<5;++at) mock.fields[at].size=1; (void)accepts(mock); }
    { Mock mock; mock.rangeSize=0; const auto observed=accepts(mock);
      check(observed.uniformBufferBytes==ImpostorDefaultProbeBindingExpected::bufferBytes,
          "full Base binding stores effective named-buffer bytes when indexed size reports zero"); }
    { Mock mock; mock.expected.parameters[3]=-1.f; mock.put(mock.expected.parametersOffset,mock.expected.parameters);
      check(accepts(mock).parameters[3]==-1.f,"signed source-eye near metadata is finite input, not a positive distance"); }
    for(unsigned field=0;field<5;++field) { Mock mock; mock.fields[field].present=false; rejects(mock); }
    for(unsigned field=0;field<6;++field) {
        { Mock mock; ++mock.fields[field].type; rejects(mock); }
        { Mock mock; mock.fields[field].size=0; rejects(mock); }
        { Mock mock; ++mock.fields[field].block; rejects(mock); }
        if(field>=2) {
            { Mock mock; ++mock.fields[field].offset; rejects(mock); }
            { Mock mock; ++mock.fields[field].stride; rejects(mock); }
        }
    }
    for(unsigned field=2;field<5;++field) { Mock mock; mock.fields[field].size=257; rejects(mock); }
    for(unsigned change=0;change<23;++change) {
        Mock mock;
        switch(change) {
        case 0: mock.current=124; break; case 1: mock.linked=0; break; case 2: mock.blockPresent=false; break;
        case 3: --mock.blockSize; break; case 4: mock.binding=-1; break; case 5: mock.binding=mock.bindingLimit; break;
        case 6: mock.bindingLimit=0; break; case 7: ++mock.buffer; break; case 8: mock.rangeStart=16; break;
        case 9: --mock.rangeSize; break; case 10: --mock.bufferSize; break; case 11: mock.missingLocation=true; break;
        case 12: mock.unit=-1; break; case 13: mock.unit=mock.units; break; case 14: mock.units=0; break;
        case 15: ++mock.texture; break; case 16: mock.sampler=9; break; case 17: ++mock.environmentGL[1]; break;
        case 18: mock.error=0x502; break; case 19: mock.fields[5].size=2; break;
        case 20: mock.rangeSize=-1; break; case 21: mock.rangeSize=0; mock.rangeStart=16; break;
        case 22: mock.rangeSize=0; --mock.bufferSize; break;
        }
        rejects(mock);
    }
    for(unsigned change=0;change<17;++change) {
        Mock mock; auto expected=mock.expected;
        switch(change) {
        case 0: expected.irradianceTexture=0; break; case 1: expected.uniformBuffer=0; break;
        case 2: ++expected.uniformBufferBytes; break; case 3: expected.count=0; break; case 4: expected.count=2; break;
        case 5: expected.index[0]=1; break; case 6: expected.index[3]=-1; break; case 7: expected.sphere[3]=4095; break;
        case 8: expected.parameters[0]=-1; break; case 9: expected.parameters[0]=65; break;
        case 10: expected.parameters[1]=65; break; case 11: expected.parameters[2]=0; break;
        case 12: expected.parameters[2]=1.01f; break; case 13: expected.parameters[3]=std::numeric_limits<float>::infinity(); break;
        case 14: expected.environmentTransform[0]=std::numeric_limits<float>::quiet_NaN(); break;
        case 15: expected.sphere[0]=std::numeric_limits<float>::infinity(); break;
        case 16: expected.parameters[3]=std::numeric_limits<float>::quiet_NaN(); break;
        }
        rejects(mock,true,&expected);
    }
    for(unsigned field=0;field<4;++field) {
        Mock mock;
        if(field==0) { auto value=mock.expected.sphere; ++value[0]; mock.put(mock.expected.sphereOffset,value); }
        else if(field==1) { auto value=mock.expected.parameters; value[0]=std::numeric_limits<float>::quiet_NaN(); mock.put(mock.expected.parametersOffset,value); }
        else if(field==2) { auto value=mock.expected.index; value[0]=1; mock.put(mock.expected.indexOffset,value); }
        else { const std::int32_t value=2; mock.put(mock.expected.countOffset,value); }
        rejects(mock,false);
    }
    { Mock mock; mock.fields[5].present=false; const std::int32_t count=2; mock.put(mock.expected.countOffset,count); rejects(mock,false); }
    { Mock mock; mock.throwPayload=true; rejects(mock,false); }
    // Every actual GL query/selector operation in the successful path gets its
    // own injected failure. None may publish an apparently valid observation.
    Mock countCalls; (void)accepts(countCalls);
    for(unsigned operation=1;operation<=countCalls.calls;++operation) {
        Mock mock; mock.errorAt=operation; rejects(mock,false);
    }
    for(unsigned missing=0;missing<16;++missing) {
        Mock mock;
        switch(missing) {
        case 0: mock.api.glGetIntegerv={}; break; case 1: mock.api.glGetProgramiv={}; break;
        case 2: mock.api.glGetUniformIndices={}; break; case 3: mock.api.glGetActiveUniformsiv={}; break;
        case 4: mock.api.glGetUniformLocation={}; break; case 5: mock.api.glGetUniformiv={}; break;
        case 6: mock.api.glGetUniformfv={}; break; case 7: mock.api.glGetUniformBlockIndex={}; break;
        case 8: mock.api.glGetActiveUniformBlockiv={}; break; case 9: mock.api.glGetIntegeri_v={}; break;
        case 10: mock.api.glGetInteger64i_v={}; break; case 11: mock.api.glGetNamedBufferParameteriv={}; break;
        case 12: mock.api.glGetNamedBufferSubData={}; break; case 13: mock.api.glActiveTexture={}; break;
        case 14: mock.api.glGetError={}; break; case 15: mock.expected.parameters[1]=-1; break;
        }
        rejects(mock);
    }
    std::cout<<"[PASS] Impostor default probe capture CPU="<<checks<<" validCaptures="<<captures
        <<" devices=0 GLContexts=0 sceneImageReads=0 fixedStd140Bytes=49248"<<std::endl;
}
}
int main() {
    try { impostor_probe_test::run(); return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
