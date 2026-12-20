// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>

namespace firedodo_native
{
struct ImpostorCpuSkyBinding
{
    std::uint32_t cube=0,lut=0;
    std::array<float,9> environmentTransform{};
    float ambiance=0;
};

// Strict, pixel-free witness for the linked class2 reflection implementation.
// CPU sky provenance and copies belong to the caller; this function cannot
// import a rendered framebuffer, probe, scene color, atlas or depth image.
template<class Api>
bool captureImpostorCpuSkyBinding(Api& api,std::uint32_t program,bool pbr,
    std::uint32_t expectedCube,std::uint32_t expectedLut,
    ImpostorCpuSkyBinding& output,std::string& diagnostic,bool hasAnisotropy=false)
{
    output={};diagnostic.clear();
    const auto fail=[&](const std::string& reason){diagnostic=reason;return false;};
    if(!program || !expectedCube || !expectedLut)return fail("cpu-sky-missing-owner");
    int current=0,linked=0,count=0,capacity=0;
    api.glGetIntegerv(0x8b8d,&current);
    api.glGetProgramiv(program,0x8b82,&linked);
    api.glGetProgramiv(program,0x8b86,&count);
    api.glGetProgramiv(program,0x8b87,&capacity);
    if(api.glGetError()!=0 || current<=0 || std::uint32_t(current)!=program || !linked ||
       count<=0 || count>16384 || capacity<=0 || capacity>4096)return fail("cpu-sky-linked-program");
    struct Field {const char* name;std::uint32_t type;bool required,found=false;};
    std::array<Field,7> fields{{
        {"environmentMap",0x8b60,true},{"env_mat",0x8b5b,true},
        {"reflection_probe_ambiance",0x1406,true},{pbr?"brdfLut":"lightFunc",0x8b5e,true},
        {"mirror_flag",0x1406,false},{"has_planar_mirror",0x1404,false},{"heroProbeCount",0x1404,false}}};
    const std::array<const char*,14> forbidden{{"sceneMap","depthMap","normalMap","reflectionProbes",
        "irradianceProbes","refmapCount","refSphere","refParams","refBox","refIndex",
        "shadowMap0","shadowMap1","shadowMap2","shadowMap3"}};
    std::vector<char> name(std::size_t(capacity),0);
    for(int index=0;index<count;++index) {
        int length=0,size=0;std::uint32_t type=0;
        api.glGetActiveUniform(program,std::uint32_t(index),capacity,&length,&size,&type,name.data());
        if(api.glGetError()!=0 || length<=0 || length>=capacity)return fail("cpu-sky-uniform-reflection");
        const std::string actual(name.data(),std::size_t(length));
        for(const auto* blocked:forbidden) {
            const std::string base(blocked);
            if(actual==base || actual.rfind(base+"[",0)==0 || actual.rfind(base+".",0)==0)
                return fail("cpu-sky-unowned-dependency:"+actual);
        }
        for(auto& field:fields) {
            const std::string base(field.name);
            if(actual.rfind(base+"[",0)==0)return fail("cpu-sky-indexed-field:"+base);
            if(actual==base) {
                if(field.found || size!=1 || type!=field.type)return fail("cpu-sky-field-type:"+base);
                field.found=true;
            }
        }
    }
    for(const auto& field:fields)if(field.required && !field.found)return fail(std::string("cpu-sky-missing-field:")+field.name);
    const auto location=[&](unsigned field){return api.glGetUniformLocation(program,fields[field].name);};
    std::array<float,9> matrix{};float ambiance=0;
    const auto matrixAt=location(1),ambianceAt=location(2);
    if(matrixAt<0 || ambianceAt<0)return fail("cpu-sky-uniform-location");
    api.glGetUniformfv(program,matrixAt,matrix.data());api.glGetUniformfv(program,ambianceAt,&ambiance);
    // Stock sky settings permit [0,10]; mix() deliberately extrapolates above
    // one. Preserve the executed value instead of clamping the source result.
    if(api.glGetError()!=0 || !std::isfinite(ambiance) || ambiance<0 || ambiance>10)return fail("cpu-sky-ambiance");
    for(float value:matrix)if(!std::isfinite(value))return fail("cpu-sky-environment-matrix");
    for(unsigned field=4;field<fields.size();++field)if(fields[field].found) {
        const auto at=location(field);if(at<0)return fail("cpu-sky-flag-location");
        if(field==4){float value=0;api.glGetUniformfv(program,at,&value);
            if(value!=0 || !std::isfinite(value))return fail("cpu-sky-active-mirror");}
        else {int value=0;api.glGetUniformiv(program,at,&value);if(value)return fail("cpu-sky-active-hero-or-planar");}
    }
    int original=0,units=0;api.glGetIntegerv(0x84e0,&original);api.glGetIntegerv(0x8b4d,&units);
    if(api.glGetError()!=0 || original<0x84c0 || units<=0 || original-0x84c0>=units)return fail("cpu-sky-active-unit");
    struct Restore {Api& api;unsigned unit;~Restore(){api.glActiveTexture(unit);}} restore{api,unsigned(original)};
    for(unsigned role=0;role<2;++role) {
        int unit=-1;const auto at=location(role==0?0:3);
        if(at<0)return fail("cpu-sky-sampler-location");
        api.glGetUniformiv(program,at,&unit);
        if(api.glGetError()!=0 || unit<0 || unit>=units)return fail("cpu-sky-sampler-unit");
        api.glActiveTexture(0x84c0u+unsigned(unit));
        int texture=0,sampler=0;api.glGetIntegerv(role?0x8069:0x8514,&texture);api.glGetIntegerv(0x8919,&sampler);
        if(api.glGetError()!=0 || sampler || texture<=0 || std::uint32_t(texture)!=(role?expectedLut:expectedCube))
            return fail("cpu-sky-bound-owner-or-sampler");
        if(role)continue;
        if(!api.glIsEnabled(0x884f))return fail("cpu-sky-nonseamless-cube");
        const std::array<std::pair<unsigned,int>,7> policy{{{0x2801,0x2601},{0x2800,0x2601},
            {0x2802,0x812f},{0x2803,0x812f},{0x8072,0x812f},{0x813c,0},{0x884c,0}}};
        for(const auto& entry:policy){int value=0;api.glGetTexParameteriv(0x8513,entry.first,&value);
            if(value!=entry.second)return fail("cpu-sky-cube-policy");}
        float bias=0,minimum=0,maximum=0,anisotropy=1;
        api.glGetTexParameterfv(0x8513,0x8501,&bias);api.glGetTexParameterfv(0x8513,0x813a,&minimum);
        api.glGetTexParameterfv(0x8513,0x813b,&maximum);
        if(hasAnisotropy)api.glGetTexParameterfv(0x8513,0x84fe,&anisotropy);
        if(bias!=0 || !std::isfinite(minimum) || !std::isfinite(maximum) || minimum>0 || maximum<0 || anisotropy!=1)
            return fail("cpu-sky-cube-lod-or-anisotropy");
        std::array<int,4> swizzle{};api.glGetTexParameteriv(0x8513,0x8e46,swizzle.data());
        if(swizzle!=std::array<int,4>{{6403,6404,6405,6406}})return fail("cpu-sky-cube-swizzle");
        for(unsigned face=0;face<6;++face)for(const auto& entry:std::array<std::pair<unsigned,int>,3>{{
            {0x1000,64},{0x1001,64},{0x1003,0x8058}}}) {
            int value=0;api.glGetTexLevelParameteriv(0x8515+face,0,entry.first,&value);
            if(value!=entry.second)return fail("cpu-sky-cube-face-shape-or-format");
        }
    }
    if(api.glGetError()!=0)return fail("cpu-sky-binding-query");
    ImpostorCpuSkyBinding candidate;candidate.cube=expectedCube;candidate.lut=expectedLut;candidate.ambiance=ambiance;
    for(unsigned row=0;row<3;++row)for(unsigned column=0;column<3;++column)
        candidate.environmentTransform[row*3+column]=matrix[column*3+row];
    output=candidate;return true;
}
}
