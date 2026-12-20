// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_sampling.h"
#include <sstream>
#include <string>

namespace firedodo_native
{
// Query only the active production bindings. No textures/samplers/uniforms are
// modified. Raw active-unit changes are restored even on rejected state; callers
// can keep their rendering cache unchanged. Api is injectable for CPU controls.
template<class Api>
bool captureWaterSceneSampling(Api& api,std::uint32_t program,
    const std::array<std::uint32_t,3>& textures,WaterSceneSampling& output,
    std::string& diagnostic,bool underwater=false)
{
    output={}; diagnostic.clear();
    int active=0,current=0,units=0;
    api.glGetIntegerv(0x84e0,&active); // GL_ACTIVE_TEXTURE
    api.glGetIntegerv(0x8b8d,&current); // GL_CURRENT_PROGRAM
    api.glGetIntegerv(0x8b4d,&units); // GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS
    struct Restore {
        Api& api; int active;
        ~Restore() { api.glActiveTexture(static_cast<std::uint32_t>(active)); }
    } restore{api,active};
    WaterSceneSampling candidate; candidate.depthUnused=underwater;
    std::ostringstream details;
    bool valid=program && current>0 && std::uint32_t(current)==program && units>0;
    const char* names[]={"screenTex","depthMap","exclusionTex"};
    for(unsigned index=0;index<3 && valid;++index)
    {
        if(underwater && index==1) { details<<" [role=depthMap unused=1]"; continue; }
        const auto location=api.glGetUniformLocation(program,names[index]);
        int unit=-1;
        if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(unit<0 || unit>=units || !textures[index]) { valid=false; break; }
        api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit)); // GL_TEXTURE0
        int bound=0,sampler=0;
        api.glGetIntegerv(0x8069,&bound); // GL_TEXTURE_BINDING_2D
        api.glGetIntegerv(0x8919,&sampler); // GL_SAMPLER_BINDING
        details<<" [role="<<names[index]<<" unit="<<unit<<" texture="<<bound<<" sampler="<<sampler;
        if(bound<=0 || std::uint32_t(bound)!=textures[index] || sampler) {
            details<<" unsupported-binding]"; valid=false; break;
        }
        int minFilter=0,magFilter=0,wrapS=0,wrapT=0,base=0,compare=0;
        float anisotropy=0;
        const auto query=[&](std::uint32_t name,int& value) { api.glGetTexParameteriv(0x0de1,name,&value); };
        query(0x2801,minFilter); query(0x2800,magFilter); // MIN/MAG_FILTER
        query(0x2802,wrapS); query(0x2803,wrapT); // WRAP_S/T
        query(0x813c,base); query(0x884c,compare); // BASE_LEVEL/COMPARE_MODE
        api.glGetTexParameterfv(0x0de1,0x84fe,&anisotropy); // MAX_ANISOTROPY
        valid=waterSceneSamplerFromGL(minFilter,magFilter,wrapS,wrapT,base,compare,anisotropy,
            candidate.samplers[index]);
        details<<" filter="<<minFilter<<','<<magFilter<<" wrap="<<wrapS<<','<<wrapT
            <<" base="<<base<<" compare="<<compare<<" anisotropy="<<anisotropy
            <<" supported="<<valid<<']';
    }
    const auto error=api.glGetError(); valid=valid && error==0;
    details<<" glError="<<error;
    diagnostic=details.str();
    if(valid) { candidate.captured=true; output=candidate; }
    return valid;
}
}
