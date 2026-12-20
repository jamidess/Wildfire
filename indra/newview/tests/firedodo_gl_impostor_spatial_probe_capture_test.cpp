// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_impostor_spatial_probe_capture.h"
#include <cstring>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace impostor_spatial_probe_test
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
    int type,size,block,offset,stride,matrixStride=0,rowMajor=0;
    bool present=true;
};
struct Mock
{
    static constexpr std::uint32_t program=123,block=7;
    Api api;
    ImpostorSpatialProbeBindingExpected expected;
    std::array<Field,9> fields{{{"irradianceProbes",0x900c,1,-1,-1,0},
        {"env_mat",0x8b5b,1,-1,-1,0},{"refBox[0]",0x8b5c,256,7,0,64,16,0},
        {"refSphere[0]",0x8b52,256,7,16448,16},{"refParams[0]",0x8b52,256,7,20544,16},
        {"refIndex[0]",0x8b55,256,7,24656,16},{"refNeighbor[0]",0x8b55,1024,7,28752,16},
        {"refBucket[0]",0x8b55,256,7,45136,16},{"refmapCount",0x1404,1,7,49232,0}}};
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
    void upload() {
        for(std::size_t at=0;at<expected.influences.size();++at) {
            const auto& item=expected.influences[at]; const auto offset=static_cast<std::ptrdiff_t>(at)*16;
            put(expected.sphereOffset+offset,item.sphere); put(expected.parametersOffset+offset,item.parameters);
            put(expected.indexOffset+offset,item.index);
            if(item.index[3]<0) put(expected.boxOffset+static_cast<std::ptrdiff_t>(at)*64,item.box);
            for(std::size_t n=0;n<item.neighbors.size();++n)
                put(expected.neighborOffset+static_cast<std::ptrdiff_t>(item.index[1])*16+static_cast<std::ptrdiff_t>(n)*4,item.neighbors[n]);
        }
        for(std::size_t at=0;at<256;++at) put(expected.bucketOffset+static_cast<std::ptrdiff_t>(at)*16,expected.buckets[at]);
        const auto count=static_cast<std::int32_t>(expected.influences.size()); put(expected.countOffset,count);
    }
    Mock() : bytes(49248,0) {
        expected.irradianceTexture=701; expected.uniformBuffer=603; expected.uniformBufferBytes=49248;
        expected.arrayCubes=10; expected.probeLevel=3;
        expected.environmentTransform={{0,-1,0,1,0,0,0,0,1}};
        expected.influences.resize(3); expected.buckets.fill(1);
        expected.influences[0].sphere={{.25f,-.5f,1.f,4096.f}};
        expected.influences[0].parameters={{.7f,1.f,.6f,-4096.f}};
        expected.influences[0].index={{0,-1,17,0}};
        expected.influences[1].sphere={{.1f,-.2f,-1.f,6.f}};
        expected.influences[1].parameters={{.9f,.8f,.7f,-7.f}};
        expected.influences[1].index={{3,0,1,-1}};
        expected.influences[1].box={{1,0,0,0,0,.5f,0,0,0,0,.25f,0,.3f,-.7f,.2f,1}};
        expected.influences[1].neighbors={2};
        expected.influences[2].sphere={{.3f,-.4f,-3.f,7.f}};
        expected.influences[2].parameters={{.6f,.5f,.4f,-10.f}};
        expected.influences[2].index={{9,-1,-99,1}};
        for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column)
            environmentGL[column*3+row]=expected.environmentTransform[row*3+column];
        upload();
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
                else if(name==0x8a3c) result[at]=field.stride;
                else if(name==0x8a3d) result[at]=field.matrixStride; else if(name==0x8a3e) result[at]=field.rowMajor; else error=0x502;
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
static ImpostorSpatialProbeBindingObservation seed;
static ImpostorSpatialProbeBindingObservation accepts(Mock& mock) {
    ImpostorSpatialProbeBindingObservation result; std::string diagnostic;
    const auto prior=mock.active;
    check(captureImpostorSpatialProbeBindings(mock.api,Mock::program,mock.expected,result,diagnostic)&&
        result.valid()&&diagnostic.empty(),"linked spatial source admits an immutable owned observation");
    check(mock.active==prior&&mock.payloadReads>0,"successful metadata observation restores active texture unit");
    ++captures; return result;
}
static void rejects(Mock& mock,bool beforePayload=true,const ImpostorSpatialProbeBindingExpected* expected=nullptr) {
    auto output=seed; std::string diagnostic;
    const auto prior=mock.active;
    check(!captureImpostorSpatialProbeBindings(mock.api,Mock::program,expected?*expected:mock.expected,output,diagnostic)&&
        !output.captured&&!output.valid()&&!diagnostic.empty(),"rejected spatial observation atomically clears output and names refusal");
    check(mock.active==prior,"rejected observation restores original texture unit");
    if(beforePayload) check(mock.payloadReads==0,"binding and reflected layout rejection precedes payload reads");
}
struct Manager {
    struct Matrix { float mMatrix[4][4]{}; } refBox[256],heroBox;
    struct Vector { float mV[4]{}; } refSphere[256],refParams[256],heroSphere;
    std::int32_t refIndex[256][4]{},refNeighbor[4096]{},refBucket[256][4]{};
    std::int32_t refmapCount=0,heroShape=0,heroMipCount=0,heroProbeCount=0;
};
static_assert(sizeof(Manager)==49248,"test independently models actual stock std140 block");
static Manager manager(const Mock& mock) {
    Manager result;
    std::memcpy(&result,mock.bytes.data(),sizeof(result));
    return result;
}
static void run() {
    Mock valid; seed=accepts(valid);
    check(seed.environmentTransform==valid.expected.environmentTransform&&seed.influences.size()==3&&
        seed.influences[0].index[2]==17&&seed.influences[2].index[2]==-99&&
        seed.influences[1].neighbors==std::vector<std::int32_t>{2}&&
        seed.influences[1].box==valid.expected.influences[1].box&&seed.buckets==valid.expected.buckets,
        "source rotation, sparse cube identities, manual box, raw ignored count and neighbors remain exact");
    const auto saved=seed;
    valid.bytes.assign(valid.bytes.size(),0); valid.expected.influences.clear(); valid.environmentGL={};
    check(seed.influences[1].box==saved.influences[1].box&&seed.influences[1].neighbors==saved.influences[1].neighbors,
        "captured spatial fields own memory independently of manager and GL buffer");
    for(std::uint32_t level=1;level<=3;++level) { Mock mock; mock.expected.probeLevel=level; (void)accepts(mock); }
    { Mock mock; mock.rangeSize=0; (void)accepts(mock); }
    { Mock mock; const float nan=std::numeric_limits<float>::quiet_NaN();
      mock.put(0,nan); mock.put(mock.expected.bucketOffset+4,nan);
      mock.put(mock.expected.neighborOffset+4,nan); (void)accepts(mock);
      check(true,"unused automatic box, bucket yzw and neighbor padding are not consumed dependencies"); }
    { Mock mock; auto source=manager(mock); ImpostorSpatialProbeBindingExpected result; std::string diagnostic;
      check(makeImpostorSpatialProbeBindingExpected(source,701,603,10,3,mock.expected.environmentTransform,result,diagnostic)&&
          result.valid()&&result.influences[2].index[2]==-99&&result.influences[1].neighbors.size()==1,
          "manager builder retains raw ignored count and consumes only bounded referenced neighbor span");
      source.refIndex[1][1]=1024; source.refIndex[1][2]=1;
      check(!makeImpostorSpatialProbeBindingExpected(source,701,603,10,3,mock.expected.environmentTransform,result,diagnostic)&&
          !result.valid()&&!diagnostic.empty(),"builder rejects neighbor range before touching out-of-range source memory");
      source=manager(mock); source.refmapCount=257;
      check(!makeImpostorSpatialProbeBindingExpected(source,701,603,10,3,mock.expected.environmentTransform,result,diagnostic)&&
          !result.valid(),"builder atomically rejects invalid count before source arrays"); }
    for(unsigned field=0;field<9;++field) {
        { Mock mock; mock.fields[field].present=false; rejects(mock); }
        { Mock mock; ++mock.fields[field].type; rejects(mock); }
        { Mock mock; ++mock.fields[field].size; rejects(mock); }
        { Mock mock; ++mock.fields[field].block; rejects(mock); }
        if(field>=2) {
            { Mock mock; ++mock.fields[field].offset; rejects(mock); }
            { Mock mock; ++mock.fields[field].stride; rejects(mock); }
            { Mock mock; ++mock.fields[field].matrixStride; rejects(mock); }
            { Mock mock; ++mock.fields[field].rowMajor; rejects(mock); }
        }
    }
    for(unsigned change=0;change<23;++change) {
        Mock mock;
        switch(change) {
        case 0: mock.current=124; break; case 1: mock.linked=0; break; case 2: mock.blockPresent=false; break;
        case 3: --mock.blockSize; break; case 4: mock.binding=-1; break; case 5: mock.binding=mock.bindingLimit; break;
        case 6: mock.bindingLimit=0; break; case 7: ++mock.buffer; break; case 8: mock.rangeStart=16; break;
        case 9: --mock.rangeSize; break; case 10: --mock.bufferSize; break; case 11: mock.missingLocation=true; break;
        case 12: mock.unit=-1; break; case 13: mock.unit=mock.units; break; case 14: mock.units=0; break;
        case 15: ++mock.texture; break; case 16: mock.sampler=9; break; case 17: ++mock.environmentGL[1]; break;
        case 18: mock.error=0x502; break; case 19: mock.fields[8].size=2; break;
        case 20: mock.rangeSize=-1; break; case 21: mock.rangeSize=0; mock.rangeStart=16; break;
        case 22: mock.rangeSize=0; --mock.bufferSize; break;
        }
        rejects(mock);
    }
    for(unsigned change=0;change<28;++change) {
        Mock mock; auto expected=mock.expected;
        switch(change) {
        case 0: expected.irradianceTexture=0; break; case 1: expected.uniformBuffer=0; break;
        case 2: ++expected.uniformBufferBytes; break; case 3: expected.influences.clear(); break;
        case 4: expected.arrayCubes=0; break; case 5: expected.arrayCubes=259; break;
        case 6: expected.probeLevel=0; break; case 7: expected.probeLevel=4; break;
        case 8: expected.influences[0].index[0]=1; break; case 9: expected.influences[0].index[3]=1; break;
        case 10: expected.influences[0].sphere[3]=4095; break;
        case 11: expected.influences[1].parameters[0]=-1; break; case 12: expected.influences[1].parameters[1]=65; break;
        case 13: expected.influences[1].parameters[2]=1.01f; break;
        case 14: expected.influences[1].parameters[3]=std::numeric_limits<float>::infinity(); break;
        case 15: expected.environmentTransform[0]=std::numeric_limits<float>::quiet_NaN(); break;
        case 16: expected.influences[1].sphere[0]=std::numeric_limits<float>::infinity(); break;
        case 17: expected.influences[1].box[0]=std::numeric_limits<float>::quiet_NaN(); break;
        case 18: expected.influences[1].neighbors={3}; break; case 19: expected.influences[1].neighbors={-1}; break;
        case 20: expected.influences[1].index[1]=1024; break; case 21: expected.influences[1].index[2]=2; break;
        case 22: expected.influences[2].neighbors={1}; break;
        case 23: expected.influences[2].index[0]=10; break;
        case 24: expected.influences[1].index[3]=std::numeric_limits<std::int32_t>::min(); break;
        case 25: expected.buckets[255]=257; break; case 26: expected.buckets[0]=-1; break;
        case 27: expected.influences[1].index[1]=-2; break;
        }
        rejects(mock,true,&expected);
    }
    for(unsigned change=0;change<8;++change) {
        Mock mock;
        if(change==0) { auto value=mock.expected.influences[1].sphere; ++value[0]; mock.put(mock.expected.sphereOffset+16,value); }
        else if(change==1) { auto value=mock.expected.influences[1].parameters; ++value[0]; mock.put(mock.expected.parametersOffset+16,value); }
        else if(change==2) { auto value=mock.expected.influences[1].index; value[0]=9; mock.put(mock.expected.indexOffset+16,value); }
        else if(change==3) { auto value=mock.expected.influences[1].box; ++value[12]; mock.put(64,value); }
        else if(change==4) { const std::int32_t value=1; mock.put(mock.expected.neighborOffset,value); }
        else if(change==5) { const std::int32_t value=2; mock.put(mock.expected.bucketOffset+255*16,value); }
        else if(change==6) { const std::int32_t value=4; mock.put(mock.expected.countOffset,value); }
        else { auto value=mock.expected.influences[2].index; ++value[2]; mock.put(mock.expected.indexOffset+32,value); }
        rejects(mock,false);
    }
    { Mock mock; mock.throwPayload=true; rejects(mock,false); }
    { Mock mock; auto items=mock.expected.influences;
      items[1]=items[2];
      items.resize(32,items[2]);
      check(impostorSpatialProbeDefinedSelector(items),"31 ordinary local candidates leave exactly one stock default slot");
      items.push_back(items[2]);
      check(!impostorSpatialProbeDefinedSelector(items),"32 outer local candidates reject rather than overflow default append");
      items=mock.expected.influences; items[1].neighbors.assign(30,2); items[1].index[2]=30;
      check(impostorSpatialProbeDefinedSelector(items),"first accepted local plus30 neighbors leaves default slot");
      items[1].neighbors.push_back(2); items[1].index[2]=31;
      check(!impostorSpatialProbeDefinedSelector(items),"neighbor slots count repeats conservatively before default append");
      items=mock.expected.influences; items.insert(items.begin()+1,items[2]); items[2].neighbors.assign(30,2);
      check(!impostorSpatialProbeDefinedSelector(items),"accepted no-neighbor prefix contributes to neighbor-bearing bound"); }
    Mock countCalls; (void)accepts(countCalls);
    for(unsigned operation=1;operation<=countCalls.calls;++operation) {
        Mock mock; mock.errorAt=operation; rejects(mock,false);
    }
    for(unsigned missing=0;missing<15;++missing) {
        Mock mock;
        switch(missing) {
        case 0: mock.api.glGetIntegerv={}; break; case 1: mock.api.glGetProgramiv={}; break;
        case 2: mock.api.glGetUniformIndices={}; break; case 3: mock.api.glGetActiveUniformsiv={}; break;
        case 4: mock.api.glGetUniformLocation={}; break; case 5: mock.api.glGetUniformiv={}; break;
        case 6: mock.api.glGetUniformfv={}; break; case 7: mock.api.glGetUniformBlockIndex={}; break;
        case 8: mock.api.glGetActiveUniformBlockiv={}; break; case 9: mock.api.glGetIntegeri_v={}; break;
        case 10: mock.api.glGetInteger64i_v={}; break; case 11: mock.api.glGetNamedBufferParameteriv={}; break;
        case 12: mock.api.glGetNamedBufferSubData={}; break; case 13: mock.api.glActiveTexture={}; break;
        case 14: mock.api.glGetError={}; break;
        }
        rejects(mock);
    }
    std::cout<<"[PASS] Impostor spatial probe capture CPU="<<checks<<" validCaptures="<<captures
        <<" devices=0 GLContexts=0 sceneImageReads=0 fixedStd140Bytes=49248 selectorLocalBound=31"<<std::endl;
}
}
int main() {
    try { impostor_spatial_probe_test::run(); return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
