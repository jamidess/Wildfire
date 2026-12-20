// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_probe_uniform_buffer.h"
#include <functional>
#include <iostream>
#include <stdexcept>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void need(bool value,const char* message)
{
    if(!value) throw std::runtime_error(message);
    ++checks;
}
struct Api
{
    std::function<void(std::uint32_t,std::uint32_t,std::uint32_t,int*)> glGetActiveUniformBlockiv;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetIntegeri_v;
    std::function<void(std::uint32_t,std::uint32_t,std::int64_t*)> glGetInteger64i_v;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetNamedBufferParameteriv;
    std::function<std::uint32_t()> glGetError;
};
struct Mock
{
    static constexpr std::uint32_t program=17,block=3,managerBuffer=41;
    static constexpr std::size_t cpuBytes=256;
    Api api;
    int blockBytes=256,binding=2,bindingLimit=8,bound=41,allocationBytes=256;
    std::int64_t start=0,size=0; // Real stock BindBufferBase observation.
    std::uint32_t error=0;
    unsigned queries=0,errorAt=0,throwAt=0;
    void query()
    {
        ++queries;
        if(queries==errorAt) error=0x502;
        if(queries==throwAt) throw std::runtime_error("mock query exception");
    }
    Mock()
    {
        api.glGetActiveUniformBlockiv=[this](std::uint32_t p,std::uint32_t b,std::uint32_t name,int* out) {
            query(); if(p!=program || b!=block) error=0x502;
            if(name==0x8a40) *out=blockBytes; else if(name==0x8a3f) *out=binding; else error=0x502;
        };
        api.glGetIntegerv=[this](std::uint32_t name,int* out) {
            query(); if(name!=0x8a2f) error=0x502; *out=bindingLimit;
        };
        api.glGetIntegeri_v=[this](std::uint32_t name,std::uint32_t index,int* out) {
            query(); if(name!=0x8a28 || index!=static_cast<std::uint32_t>(binding)) error=0x502; *out=bound;
        };
        api.glGetInteger64i_v=[this](std::uint32_t name,std::uint32_t index,std::int64_t* out) {
            query(); if(index!=static_cast<std::uint32_t>(binding)) error=0x502;
            if(name==0x8a29) *out=start; else if(name==0x8a2a) *out=size; else error=0x502;
        };
        api.glGetNamedBufferParameteriv=[this](std::uint32_t buffer,std::uint32_t name,int* out) {
            query(); if(buffer!=managerBuffer || name!=0x8764) error=0x502; *out=allocationBytes;
        };
        api.glGetError=[this]() { const auto result=error; error=0; return result; };
    }
    Mock(const Mock&)=delete;
    Mock& operator=(const Mock&)=delete;
};
ProbeUniformBufferObservation seed;
ProbeUniformBufferObservation accepts(Mock& mock)
{
    ProbeUniformBufferObservation output;
    std::string diagnostic="previous failure";
    need(captureProbeUniformBufferBinding(mock.api,Mock::program,Mock::block,Mock::managerBuffer,
        Mock::cpuBytes,output,diagnostic),"valid linked manager UBO observation accepted");
    need(output.valid() && diagnostic.empty(),"successful metadata observation is complete and clears old diagnostic");
    need(output.buffer==Mock::managerBuffer && output.blockBytes==mock.blockBytes && output.binding==mock.binding &&
        output.indexedStart==mock.start && output.indexedSize==mock.size && output.allocationBytes==mock.allocationBytes,
        "successful observation retains exact linked and original indexed metadata");
    return output;
}
void rejects(Mock& mock,std::uint32_t program=Mock::program,std::uint32_t block=Mock::block,
    std::uint32_t buffer=Mock::managerBuffer,std::size_t bytes=Mock::cpuBytes)
{
    auto output=seed;
    std::string diagnostic;
    need(!captureProbeUniformBufferBinding(mock.api,program,block,buffer,bytes,output,diagnostic),
        "invalid observation rejected without publication");
    need(!diagnostic.empty(),"rejection retains a named diagnostic");
    need(!output.captured && !output.valid() && output.blockBytes==0 && output.binding==-1 && output.buffer==0 &&
        output.indexedStart==0 && output.indexedSize==0 && output.allocationBytes==0 && output.effectiveBytes==0,
        "every rejection clears all previously valid observation fields");
}
void run()
{
    Mock base;seed=accepts(base);
    need(seed.indexedSize==0 && seed.effectiveBytes==Mock::cpuBytes,
        "stock Base binding indexed zero resolves only to exact verified full allocation");
    const auto queryCount=base.queries;
    { Mock mock;mock.size=256;need(accepts(mock).effectiveBytes==256,"explicit full Range accepted"); }
    { Mock mock;mock.blockBytes=128;mock.size=128;
      need(accepts(mock).effectiveBytes==128,"explicit range may cover linked block within full manager allocation"); }
    { Mock mock;mock.blockBytes=128;mock.size=192;
      need(accepts(mock).effectiveBytes==192,"explicit larger valid range retains its original effective length"); }
    { Mock mock;mock.blockBytes=128;
      need(accepts(mock).effectiveBytes==256,"smaller linked block does not truncate Base allocation witness"); }

    { Mock mock;rejects(mock,0);need(mock.queries==0,"invalid program rejected before driver queries"); }
    { Mock mock;rejects(mock,Mock::program,0xffffffffu); }
    { Mock mock;rejects(mock,Mock::program,Mock::block,0); }
    { Mock mock;rejects(mock,Mock::program,Mock::block,Mock::managerBuffer,0); }
    { Mock mock;rejects(mock,Mock::program,Mock::block,Mock::managerBuffer,
        static_cast<std::size_t>(std::numeric_limits<int>::max())+1); }
    for(unsigned change=0;change<23;++change)
    {
        Mock mock;
        switch(change)
        {
        case 0:mock.blockBytes=0;break; case 1:mock.blockBytes=-1;break; case 2:mock.blockBytes=257;break;
        case 3:mock.binding=-1;break; case 4:mock.binding=mock.bindingLimit;break;
        case 5:mock.bindingLimit=0;break; case 6:mock.bindingLimit=-1;break;
        case 7:mock.bound=0;break; case 8:++mock.bound;break; case 9:mock.bound=-1;break;
        case 10:mock.start=-1;break; case 11:mock.start=16;break; case 12:mock.size=-1;break;
        case 13:mock.size=255;break; case 14:mock.size=257;break;
        case 15:mock.allocationBytes=0;break; case 16:mock.allocationBytes=-1;break;
        case 17:mock.allocationBytes=255;break; case 18:mock.allocationBytes=257;break;
        case 19:mock.blockBytes=128;mock.size=127;break;
        case 20:mock.size=256;mock.allocationBytes=255;break;
        case 21:mock.size=256;mock.start=16;break;
        case 22:mock.error=0x502;break;
        }
        rejects(mock);
    }
    // Exercise each actual production query boundary, rather than validating
    // an already populated SourceScene that bypasses the live GL collector.
    for(unsigned at=1;at<=queryCount;++at)
    {
        { Mock mock;mock.errorAt=at;rejects(mock); }
        { Mock mock;mock.throwAt=at;rejects(mock); }
    }
    for(unsigned missing=0;missing<6;++missing)
    {
        Mock mock;
        switch(missing)
        {
        case 0:mock.api.glGetActiveUniformBlockiv={};break;
        case 1:mock.api.glGetIntegerv={};break;
        case 2:mock.api.glGetIntegeri_v={};break;
        case 3:mock.api.glGetInteger64i_v={};break;
        case 4:mock.api.glGetNamedBufferParameteriv={};break;
        case 5:mock.api.glGetError={};break;
        }
        rejects(mock);need(mock.queries==0,"missing API rejected before all observation queries");
    }
    std::cout<<"[PASS] Probe uniform buffer CPU="<<checks
        <<" validPathQueries="<<queryCount<<" GLContexts=0 bindings=0 payloadReads=0 imageReads=0\n";
}
}
int main()
{
    try { run();return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n';return 1; }
}
