// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace firedodo_native
{
// Binding evidence only: a nonzero sampler is observed faithfully, but this
// helper does not grant the pixel reader support for sampler objects.
struct ImpostorIndexedBindings
{
    std::array<std::uint32_t,2> images{},samplers{};
    std::array<int,2> units{{-1,-1}};
};

struct ImpostorIndexedSelectorLayout
{
    std::uint32_t buffer=0;
    int stride=0;
    std::uintptr_t offset=0;
};

// Observe the actual scalar integer selector and linked tex0/tex1 uniforms.
// No texture, sampler, program or vertex state is rebound. The sole temporary
// change is GL_ACTIVE_TEXTURE, restored before any result is published.
template<class Api>
bool captureImpostorIndexedBindings(Api& api,std::uint32_t program,
    const ImpostorIndexedSelectorLayout& layout,const std::array<std::uint32_t,2>& expected,
    ImpostorIndexedBindings& output,std::string& diagnostic)
{
    output={}; diagnostic.clear();
    const auto reject=[&](const char* reason){diagnostic=reason; return false;};
    if(!program || !layout.buffer || layout.stride<=0 || !expected[0] || !expected[1] || expected[0]==expected[1])
        return reject("indexed-impostor-expected-bindings");
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetActiveUniform ||
       !api.glGetUniformLocation || !api.glGetUniformiv || !api.glGetAttribLocation ||
       !api.glGetVertexAttribiv || !api.glGetVertexAttribPointerv || !api.glActiveTexture || !api.glGetError)
        return reject("indexed-impostor-binding-entry-point");
    int current=0,linked=0,count=0,capacity=0;
    api.glGetIntegerv(0x8b8d,&current); // GL_CURRENT_PROGRAM
    api.glGetProgramiv(program,0x8b82,&linked); // GL_LINK_STATUS
    api.glGetProgramiv(program,0x8b86,&count); // GL_ACTIVE_UNIFORMS
    api.glGetProgramiv(program,0x8b87,&capacity); // GL_ACTIVE_UNIFORM_MAX_LENGTH
    if(api.glGetError()!=0 || current<=0 || static_cast<std::uint32_t>(current)!=program || !linked ||
       count<2 || count>16384 || capacity<=0 || capacity>4096)
        return reject("indexed-impostor-linked-program");
    std::array<bool,2> found{};
    std::vector<char> name(static_cast<std::size_t>(capacity));
    for(int at=0;at<count;++at) {
        int length=0,size=0; std::uint32_t type=0;
        api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),capacity,&length,&size,&type,name.data());
        if(api.glGetError()!=0 || length<0 || length>=capacity)
            return reject("indexed-impostor-uniform-reflection");
        const std::string actual(name.data(),static_cast<std::size_t>(length));
        for(unsigned slot=0;slot<2;++slot) {
            const std::string scalar=slot?"tex1":"tex0";
            if(actual==scalar || actual==scalar+"[0]") {
                if(found[slot] || actual!=scalar || size!=1 || type!=0x8b5e) // GL_SAMPLER_2D
                    return reject("indexed-impostor-sampler-layout");
                found[slot]=true;
            }
        }
    }
    if(!found[0] || !found[1]) return reject("indexed-impostor-required-samplers");
    const int selector=api.glGetAttribLocation(program,"texture_index");
    if(api.glGetError()!=0 || selector<0) return reject("indexed-impostor-active-selector");
    const auto attribute=[&](std::uint32_t field){int value=0; api.glGetVertexAttribiv(selector,field,&value); return value;};
    const int enabled=attribute(0x8622),buffer=attribute(0x889f),size=attribute(0x8623),type=attribute(0x8625);
    const int stride=attribute(0x8624),normalized=attribute(0x886a),integer=attribute(0x88fd),divisor=attribute(0x88fe);
    void* pointer=nullptr; api.glGetVertexAttribPointerv(selector,0x8645,&pointer);
    if(api.glGetError()!=0 || enabled!=1 || buffer<=0 || static_cast<std::uint32_t>(buffer)!=layout.buffer ||
       size!=1 || type!=0x1405 || stride!=layout.stride || normalized!=0 || integer!=1 || divisor!=0 ||
       reinterpret_cast<std::uintptr_t>(pointer)!=layout.offset)
        return reject("indexed-impostor-selector-layout");
    int original=0,limit=0;
    api.glGetIntegerv(0x84e0,&original); api.glGetIntegerv(0x8b4d,&limit);
    if(api.glGetError()!=0 || limit<=0 || original<0x84c0 || original-0x84c0>=limit)
        return reject("indexed-impostor-active-unit");
    struct Restore {
        Api& api; std::uint32_t unit; bool done=false;
        ~Restore(){if(!done) api.glActiveTexture(unit);}
    } restore{api,static_cast<std::uint32_t>(original)};
    ImpostorIndexedBindings candidate;
    for(unsigned slot=0;slot<2;++slot) {
        const int location=api.glGetUniformLocation(program,slot?"tex1":"tex0");
        int unit=-1;
        if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(api.glGetError()!=0 || location<0 || unit<0 || unit>=limit)
            return reject("indexed-impostor-linked-unit");
        api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
        int image=0,sampler=0;
        api.glGetIntegerv(0x8069,&image); api.glGetIntegerv(0x8919,&sampler);
        if(api.glGetError()!=0 || image<=0 || static_cast<std::uint32_t>(image)!=expected[slot] || sampler<0)
            return reject("indexed-impostor-effective-palette");
        candidate.images[slot]=static_cast<std::uint32_t>(image);
        candidate.samplers[slot]=static_cast<std::uint32_t>(sampler); candidate.units[slot]=unit;
    }
    api.glActiveTexture(static_cast<std::uint32_t>(original)); restore.done=true;
    if(api.glGetError()!=0) return reject("indexed-impostor-unit-restoration");
    output=candidate; return true;
}
}
