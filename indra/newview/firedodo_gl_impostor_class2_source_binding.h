// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_gl_world_cpu_sky_binding.h"

namespace firedodo_native
{
// The avatar source's reflection result is optimized to ambiance alone. Keep
// the complete witness when additional roles survive linkage, but never invent
// observations for an inactive cube/matrix/LUT. Source-owned shadows retain
// their separate caster/depth proof; no image is read by this observer.
template<class Api>
bool captureImpostorClass2AvatarBinding(Api& api,std::uint32_t program,
    std::uint32_t cube,std::uint32_t brdf,std::uint32_t lightFunc,
    bool sourceSunShadow,bool sourceContactDepth,WorldCpuSkyBinding& output,
    std::string& diagnostic,bool hasAnisotropy=false)
{
    output={};diagnostic.clear();
    int current=0,linked=0,count=0,capacity=0;
    api.glGetIntegerv(0x8b8d,&current);api.glGetProgramiv(program,0x8b82,&linked);
    api.glGetProgramiv(program,0x8b86,&count);api.glGetProgramiv(program,0x8b87,&capacity);
    if(!program || current<=0 || std::uint32_t(current)!=program || !linked || count<=0 ||
       count>16384 || capacity<=0 || capacity>4096 || api.glGetError()!=0) {
        diagnostic="source-class2-avatar-linked-program";return false;
    }
    std::vector<char> name(static_cast<std::size_t>(capacity),0);bool contactField=false;
    for(int index=0;index<count;++index) {
        int length=0,size=0;std::uint32_t type=0;
        api.glGetActiveUniform(program,std::uint32_t(index),capacity,&length,&size,&type,name.data());
        if(api.glGetError()!=0 || length<=0 || length>=capacity) {
            diagnostic="source-class2-avatar-reflection";return false;
        }
        const std::string actual(name.data(),static_cast<std::size_t>(length));
        const auto matches=[&](const char* base) {
            const std::string field(base);return actual==field || actual.rfind(field+"[",0)==0 || actual.rfind(field+".",0)==0;
        };
        if(matches("sceneMap") || matches("normalMap") || matches("firedodoSceneDepth") ||
           (matches("depthMap") && !sourceSunShadow)) {
            diagnostic="source-class2-avatar-unowned-input:"+actual;return false;
        }
        for(const char* shadow:{"shadowMap0","shadowMap1","shadowMap2","shadowMap3"})
            if(matches(shadow) && !sourceSunShadow) {
                diagnostic="source-class2-avatar-unowned-shadow:"+actual;return false;
            }
        if(matches("rtx_contact_shadows")) {
            if(actual!="rtx_contact_shadows" || contactField || type!=0x1404 || size!=1) {
                diagnostic="source-class2-avatar-contact-field";return false;
            }
            contactField=true;
        }
    }
    if(contactField) {
        const auto at=api.glGetUniformLocation(program,"rtx_contact_shadows");int enabled=-1;
        if(at<0){diagnostic="source-class2-avatar-contact-location";return false;}
        api.glGetUniformiv(program,at,&enabled);
        if(api.glGetError()!=0 || (enabled!=0 && enabled!=1) ||
           (enabled && (!sourceSunShadow || !sourceContactDepth))) {
            diagnostic="source-class2-avatar-contact-proof";return false;
        }
    }
    return captureWorldCpuSkyBinding(api,program,cube,brdf,lightFunc,WorldCpuSkyAmbiance,
        output,diagnostic,hasAnisotropy);
}
}
