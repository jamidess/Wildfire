// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
// Additional proof for a four-plane material lease. The established three-plane
// observer still certifies all other uniforms/raster/samplers. This observes
// only the extra switch and emissive binding, never rendered texture pixels.
template<class Api>
bool captureImpostorMainMaterialState(Api& api,std::uint32_t program,
    std::uint32_t expectedEmissive,std::string& diagnostic)
{
    diagnostic.clear();
    const auto fail=[&](const char* reason){diagnostic=reason;return false;};
    if(!program || !expectedEmissive)return fail("impostor-material-source-missing");
    try {
        int current=0,count=0,capacity=0;
        api.glGetIntegerv(0x8b8d,&current);
        api.glGetProgramiv(program,0x8b86,&count);api.glGetProgramiv(program,0x8b87,&capacity);
        if(api.glGetError()!=0 || current<=0 || static_cast<std::uint32_t>(current)!=program ||
           count<2 || count>16384 || capacity<=0 || capacity>4096)
            return fail("impostor-material-program-reflection");
        std::array<bool,2> found{};
        constexpr std::array<const char*,2> names{{"impostor_pbr_materials","emissiveMap"}};
        constexpr std::array<std::uint32_t,2> types{{0x1406,0x8b5e}};
        std::vector<char> name(static_cast<std::size_t>(capacity));
        for(int at=0;at<count;++at) {
            int length=0,size=0;std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),capacity,&length,&size,&type,name.data());
            if(api.glGetError()!=0 || length<=0 || length>=capacity)return fail("impostor-material-active-uniform");
            const std::string observed(name.data(),static_cast<std::size_t>(length));
            for(unsigned field=0;field<2;++field) {
                const auto n=std::strlen(names[field]);
                if(observed.size()>n && observed.compare(0,n,names[field])==0 && observed[n]=='[')
                    return fail("impostor-material-uniform-array");
                if(observed==names[field]) {
                    if(found[field] || size!=1 || type!=types[field])return fail("impostor-material-uniform-type");
                    found[field]=true;
                }
            }
        }
        if(!found[0] || !found[1])return fail("impostor-material-uniform-missing");
        const int mode=api.glGetUniformLocation(program,names[0]),sampler=api.glGetUniformLocation(program,names[1]);
        if(api.glGetError()!=0 || mode<0 || sampler<0)return fail("impostor-material-uniform-location");
        float selected=0;int unit=-1,original=0,maxUnits=0;
        api.glGetUniformfv(program,mode,&selected);api.glGetUniformiv(program,sampler,&unit);
        api.glGetIntegerv(0x84e0,&original);api.glGetIntegerv(0x8b4d,&maxUnits);
        if(api.glGetError()!=0 || selected!=1.f || unit<0 || unit>=maxUnits ||
           original<0x84c0 || original-0x84c0>=maxUnits)return fail("impostor-material-mode-or-unit");
        struct Restore {Api& api;std::uint32_t active;bool done=false;
            ~Restore(){if(!done)api.glActiveTexture(active);}
            bool restore(){api.glActiveTexture(active);done=true;return api.glGetError()==0;}
        } restore{api,static_cast<std::uint32_t>(original)};
        api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
        int texture=0,samplerObject=0;api.glGetIntegerv(0x8069,&texture);api.glGetIntegerv(0x8919,&samplerObject);
        if(api.glGetError()!=0 || texture<=0 || static_cast<std::uint32_t>(texture)!=expectedEmissive || samplerObject)
            return fail("impostor-material-emissive-binding");
        constexpr std::array<std::uint32_t,10> fields{{0x2801,0x2800,0x2802,0x2803,0x8e42,0x8e43,0x8e44,0x8e45,0x813c,0x884c}};
        constexpr std::array<int,10> expected{{0x2601,0x2601,0x8370,0x8370,0x1903,0x1904,0x1905,0x1906,0,0}};
        for(unsigned field=0;field<fields.size();++field) {
            int value=0;api.glGetTextureParameteriv(expectedEmissive,fields[field],&value);
            if(api.glGetError()!=0 || value!=expected[field])return fail("impostor-material-emissive-sampler");
        }
        return restore.restore()?true:fail("impostor-material-active-unit-restore");
    }catch(...){return fail("impostor-material-observer-exception");}
}
}
