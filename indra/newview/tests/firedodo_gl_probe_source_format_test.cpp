// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_probe_source_format.h"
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
// Only read-only metadata entry points are available to the production helper.
struct Api
{
    std::function<void(std::uint32_t,int,std::uint32_t,int*)> glGetTextureLevelParameteriv;
    std::function<std::uint32_t()> glGetError;
};
struct Mock
{
    static constexpr std::uint32_t texture=37;
    Api api;
    int reported=0x1908;
    std::array<int,4> bits{{8,8,8,8}},types{{0x8c17,0x8c17,0x8c17,0x8c17}};
    std::uint32_t error=0;
    unsigned queries=0,errorAt=0,throwAt=0;
    Mock()
    {
        api.glGetTextureLevelParameteriv=[this](std::uint32_t name,int level,std::uint32_t property,int* out) {
            ++queries;
            if(queries==errorAt) error=0x502;
            if(queries==throwAt) throw std::runtime_error("mock query exception");
            if(name!=texture || level!=0) error=0x502;
            if(property==0x1003) *out=reported;
            else if(property>=0x805c && property<=0x805f) *out=bits[property-0x805c];
            else if(property>=0x8c10 && property<=0x8c13) *out=types[property-0x8c10];
            else error=0x502;
        };
        api.glGetError=[this]() { const auto result=error;error=0;return result; };
    }
    Mock(const Mock&)=delete;
    Mock& operator=(const Mock&)=delete;
};
ProbeSourceTextureFormatObservation seed;
ProbeSourceTextureFormatObservation accepts(Mock& mock)
{
    ProbeSourceTextureFormatObservation output;
    std::string diagnostic="old failure";
    need(captureProbeSourceTextureFormat(mock.api,Mock::texture,output,diagnostic),
        "complete actual texture storage observation accepted");
    need(diagnostic.empty() && output.reportedFormat==static_cast<std::uint32_t>(mock.reported),
        "successful observation preserves raw internal format and clears old diagnostic");
    need(mock.error==0,"successful metadata queries leave a clean GL error state");
    return output;
}
void rejects(Mock& mock,const char* expected=nullptr,std::uint32_t texture=Mock::texture)
{
    auto output=seed;
    std::string diagnostic;
    need(!captureProbeSourceTextureFormat(mock.api,texture,output,diagnostic),
        "invalid storage cannot publish a source format");
    need(!diagnostic.empty() && (!expected || diagnostic.find(expected)!=std::string::npos),
        "named refusal identifies the actual metadata failure");
    need(!output.reportedFormat && !output.effectiveFormat && !output.canonicalized &&
        output.rgbaBits==std::array<int,4>{} && output.rgbaTypes==std::array<int,4>{},
        "every rejection clears every previously valid raw and canonical witness");
}
void run()
{
    Mock original;seed=accepts(original);
    need(seed.reportedFormat==0x1908 && seed.effectiveFormat==0x8058 && seed.canonicalized &&
        seed.rgbaBits==original.bits && seed.rgbaTypes==original.types && original.queries==9,
        "unsized RGBA canonicalizes only with all four 8-bit unsigned-normalized component witnesses");
    const auto successfulQueries=original.queries;
    for(int format:{0x8058,0x805b,0x881b,0x881a,0x81a6,0x8c43,0x1907})
    {
        Mock mock;mock.reported=format;mock.bits={};mock.types={};
        const auto output=accepts(mock);
        need(output.effectiveFormat==static_cast<std::uint32_t>(format) && !output.canonicalized &&
            output.rgbaBits==std::array<int,4>{} && output.rgbaTypes==std::array<int,4>{} && mock.queries==1,
            "sized and other positive formats forward unchanged without component queries or invented storage");
    }
    constexpr std::array<const char*,4> channels{{"red","green","blue","alpha"}};
    for(unsigned channel=0;channel<4;++channel)
    {
        for(int badBits:{-1,0,4,7,9,16})
        {
            Mock mock;mock.bits[channel]=badBits;
            const auto prefix=std::string(channels[channel])+"-bits="+std::to_string(badBits);
            rejects(mock,prefix.c_str());
        }
        for(int badType:{-1,0,0x1404,0x1405,0x1406,0x8f9c})
        {
            Mock mock;mock.types[channel]=badType;
            const auto prefix=std::string(channels[channel])+"-type="+std::to_string(badType);
            rejects(mock,prefix.c_str());
        }
    }
    { Mock mock;rejects(mock,"zero-texture",0);need(mock.queries==0,"zero object rejected before queries"); }
    for(int invalid:{0,-1}) { Mock mock;mock.reported=invalid;rejects(mock,"invalid-internal-format"); }
    { Mock mock;mock.error=0x502;rejects(mock,"upstream-error");
      need(mock.queries==0 && mock.error==0,"upstream error rejects before texture queries"); }
    for(unsigned at=1;at<=successfulQueries;++at)
    {
        { Mock mock;mock.errorAt=at;rejects(mock,"query-error");
          need(mock.error==0,"each injected GL query error is observed before rejection"); }
        { Mock mock;mock.throwAt=at;rejects(mock,"api-exception"); }
    }
    { Mock mock;mock.api.glGetTextureLevelParameteriv={};rejects(mock,"missing-entry-point");
      need(mock.queries==0,"missing level query API never touches texture metadata"); }
    { Mock mock;mock.api.glGetError={};rejects(mock,"missing-entry-point");
      need(mock.queries==0,"missing error API never touches texture metadata"); }
    std::cout<<"[PASS] Probe source format CPU="<<checks<<" unsizedQueries="<<successfulQueries
        <<" GLContexts=0 bindings=0 payloadReads=0 imageReads=0\n";
}
}
int main()
{
    try { run();return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n';return 1; }
}
