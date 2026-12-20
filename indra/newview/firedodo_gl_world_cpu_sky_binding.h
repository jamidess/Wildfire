// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum WorldCpuSkyField : std::uint32_t
{
    WorldCpuSkyCube=1, WorldCpuSkyMatrix=2, WorldCpuSkyAmbiance=4,
    WorldCpuSkyBrdf=8, WorldCpuSkyLightFunc=16, WorldCpuSkySpecularOcclusion=32
};
struct WorldCpuSkyBinding
{
    std::uint32_t fields=0,cube=0,brdf=0,lightFunc=0;
    std::array<float,9> environmentTransform{};
    float ambiance=0;
    bool specularOcclusion=false;
};

// Only observes the environment provider. World G-buffer/shadow/scene samplers
// remain owned by their existing native passes; none of their pixels are read.
// Optimized ordinary alpha can retain only ambiance; shiny can retain only the
// cube. A caller that knows the actual pass supplies its required linked roles.
template<class Api>
bool captureWorldCpuSkyBinding(Api& api,std::uint32_t program,std::uint32_t expectedCube,
    std::uint32_t expectedBrdf,std::uint32_t expectedLightFunc,std::uint32_t required,
    WorldCpuSkyBinding& output,std::string& diagnostic,bool hasAnisotropy=false)
{
    output={};diagnostic.clear();
    const auto fail=[&](const std::string& reason){diagnostic=reason;return false;};
    if(!program || !expectedCube || (required&~63u))return fail("world-cpu-sky-owner-or-role");
    int current=0,linked=0,count=0,capacity=0;
    api.glGetIntegerv(0x8b8d,&current);api.glGetProgramiv(program,0x8b82,&linked);
    api.glGetProgramiv(program,0x8b86,&count);api.glGetProgramiv(program,0x8b87,&capacity);
    if(api.glGetError()!=0 || current<=0 || std::uint32_t(current)!=program || !linked ||
       count<=0 || count>16384 || capacity<=0 || capacity>4096)
        return fail("world-cpu-sky-linked-program");
    if(api.glGetUniformBlockIndex(program,"ReflectionProbes")!=0xffffffffu || api.glGetError()!=0)
        return fail("world-cpu-sky-class3-block");
    struct Field {const char* name;std::uint32_t type,bit;bool found=false;};
    std::array<Field,9> fields{{
        {"environmentMap",0x8b60,WorldCpuSkyCube},{"env_mat",0x8b5b,WorldCpuSkyMatrix},
        {"reflection_probe_ambiance",0x1406,WorldCpuSkyAmbiance},{"brdfLut",0x8b5e,WorldCpuSkyBrdf},
        {"lightFunc",0x8b5e,WorldCpuSkyLightFunc},{"use_specular_occlusion",0x1404,WorldCpuSkySpecularOcclusion},
        {"mirror_flag",0x1406,0},
        {"has_planar_mirror",0x1404,0},{"heroProbeCount",0x1404,0}}};
    const std::array<const char*,9> forbidden{{"reflectionProbes","irradianceProbes","heroProbes",
        "refmapCount","refSphere","refParams","refBox","refIndex","refNeighbor"}};
    std::vector<char> name(std::size_t(capacity),0);std::uint32_t observed=0;
    for(int index=0;index<count;++index) {
        int length=0,size=0;std::uint32_t type=0;
        api.glGetActiveUniform(program,std::uint32_t(index),capacity,&length,&size,&type,name.data());
        if(api.glGetError()!=0 || length<=0 || length>=capacity)return fail("world-cpu-sky-reflection");
        const std::string actual(name.data(),std::size_t(length));
        for(const auto* blocked:forbidden) {
            const std::string base(blocked);
            if(actual==base || actual.rfind(base+"[",0)==0 || actual.rfind(base+".",0)==0)
                return fail("world-cpu-sky-class3-field:"+actual);
        }
        for(auto& field:fields) {
            const std::string base(field.name);
            if(actual.rfind(base+"[",0)==0)return fail("world-cpu-sky-array-field:"+base);
            if(actual==base) {
                if(field.found || size!=1 || type!=field.type)return fail("world-cpu-sky-field-type:"+base);
                field.found=true;observed|=field.bit;
            }
        }
    }
    if((observed&required)!=required)return fail("world-cpu-sky-missing-role");
    if(bool(observed&WorldCpuSkyCube)!=bool(observed&WorldCpuSkyMatrix))
        return fail("world-cpu-sky-incomplete-cube-transform");
    const auto location=[&](unsigned field){return api.glGetUniformLocation(program,fields[field].name);};
    WorldCpuSkyBinding candidate;candidate.fields=observed;
    if(fields[1].found) {
        const auto at=location(1);if(at<0)return fail("world-cpu-sky-matrix-location");
        std::array<float,9> matrix{};api.glGetUniformfv(program,at,matrix.data());
        for(float value:matrix)if(!std::isfinite(value))return fail("world-cpu-sky-matrix");
        for(unsigned row=0;row<3;++row)for(unsigned column=0;column<3;++column)
            candidate.environmentTransform[row*3+column]=matrix[column*3+row];
    }
    if(fields[2].found) {
        const auto at=location(2);if(at<0)return fail("world-cpu-sky-ambiance-location");
        api.glGetUniformfv(program,at,&candidate.ambiance);
        // LLSettingsSky's actual supported range is [0,10]. GLSL deliberately
        // extrapolates mix() above one; do not silently clamp the world result.
        if(!std::isfinite(candidate.ambiance) || candidate.ambiance<0 || candidate.ambiance>10)
            return fail("world-cpu-sky-ambiance");
    }
    if(fields[5].found) {
        const auto at=location(5);if(at<0)return fail("world-cpu-sky-specular-location");
        int value=0;api.glGetUniformiv(program,at,&value);
        if(value!=0 && value!=1)return fail("world-cpu-sky-specular-mode");
        candidate.specularOcclusion=value!=0;
    }
    for(unsigned field=6;field<fields.size();++field)if(fields[field].found) {
        const auto at=location(field);if(at<0)return fail("world-cpu-sky-flag-location");
        if(field==6){float value=0;api.glGetUniformfv(program,at,&value);
            if(value!=0 || !std::isfinite(value))return fail("world-cpu-sky-active-mirror");}
        else {int value=0;api.glGetUniformiv(program,at,&value);
            if(value)return fail("world-cpu-sky-active-planar-or-hero");}
    }
    int original=0,units=0;api.glGetIntegerv(0x84e0,&original);api.glGetIntegerv(0x8b4d,&units);
    if(api.glGetError()!=0 || original<0x84c0 || units<=0 || original-0x84c0>=units)
        return fail("world-cpu-sky-active-unit");
    struct Restore {Api& api;unsigned unit;~Restore(){api.glActiveTexture(unit);}} restore{api,unsigned(original)};
    for(unsigned field:{0u,3u,4u})if(fields[field].found) {
        int unit=-1;const auto at=location(field);
        if(at<0)return fail("world-cpu-sky-sampler-location");
        api.glGetUniformiv(program,at,&unit);
        if(api.glGetError()!=0 || unit<0 || unit>=units)return fail("world-cpu-sky-sampler-unit");
        api.glActiveTexture(0x84c0u+unsigned(unit));
        int texture=0,sampler=0;api.glGetIntegerv(field?0x8069:0x8514,&texture);api.glGetIntegerv(0x8919,&sampler);
        const auto expected=field==0?expectedCube:field==3?expectedBrdf:expectedLightFunc;
        if(api.glGetError()!=0 || !expected || sampler || texture<=0 || std::uint32_t(texture)!=expected)
            return fail("world-cpu-sky-bound-owner-or-sampler");
        if(field==3)candidate.brdf=expected;
        if(field==4)candidate.lightFunc=expected;
        if(field)continue;
        candidate.cube=expected;
        if(!api.glIsEnabled(0x884f))return fail("world-cpu-sky-nonseamless-cube");
        for(const auto& entry:std::array<std::pair<unsigned,int>,7>{{{0x2801,0x2601},{0x2800,0x2601},
            {0x2802,0x812f},{0x2803,0x812f},{0x8072,0x812f},{0x813c,0},{0x884c,0}}}) {
            int value=0;api.glGetTexParameteriv(0x8513,entry.first,&value);
            if(value!=entry.second)return fail("world-cpu-sky-cube-policy");
        }
        float bias=0,minimum=0,maximum=0,anisotropy=1;
        api.glGetTexParameterfv(0x8513,0x8501,&bias);api.glGetTexParameterfv(0x8513,0x813a,&minimum);
        api.glGetTexParameterfv(0x8513,0x813b,&maximum);
        if(hasAnisotropy)api.glGetTexParameterfv(0x8513,0x84fe,&anisotropy);
        if(bias!=0 || !std::isfinite(minimum) || !std::isfinite(maximum) || minimum>0 || maximum<0 || anisotropy!=1)
            return fail("world-cpu-sky-cube-lod");
        std::array<int,4> swizzle{};api.glGetTexParameteriv(0x8513,0x8e46,swizzle.data());
        if(swizzle!=std::array<int,4>{{6403,6404,6405,6406}})return fail("world-cpu-sky-cube-swizzle");
        for(unsigned face=0;face<6;++face)for(const auto& entry:std::array<std::pair<unsigned,int>,3>{{
            {0x1000,64},{0x1001,64},{0x1003,0x8058}}}) {
            int value=0;api.glGetTexLevelParameteriv(0x8515+face,0,entry.first,&value);
            if(value!=entry.second)return fail("world-cpu-sky-cube-face");
        }
    }
    if(api.glGetError()!=0)return fail("world-cpu-sky-query");
    output=candidate;return true;
}
}
