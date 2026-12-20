// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstdint>
#include <sstream>
#include <string>

namespace firedodo_native
{
// Resolve the shader's actual binding, not merely the viewer texture object.
// Raw active-unit changes are restored; sampler objects remain unsupported.
template<class Api>
bool resolveWaterNormalBinding(Api& api,std::uint32_t program,const char* uniform,
    std::uint32_t expected,std::string& diagnostic)
{
    int active=0,current=0,units=0,unit=-1,bound=0,sampler=0;
    api.glGetIntegerv(0x84e0,&active);
    struct Restore { Api& api; int active;
        ~Restore() { api.glActiveTexture(static_cast<std::uint32_t>(active)); }
    } restore{api,active};
    api.glGetIntegerv(0x8b8d,&current); api.glGetIntegerv(0x8b4d,&units);
    bool valid=program && expected && current>0 && std::uint32_t(current)==program && units>0;
    if(valid) {
        const auto location=api.glGetUniformLocation(program,uniform);
        if(location>=0) api.glGetUniformiv(program,location,&unit);
        valid=unit>=0 && unit<units;
    }
    if(valid) {
        api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
        api.glGetIntegerv(0x8069,&bound); api.glGetIntegerv(0x8919,&sampler);
        valid=bound>0 && std::uint32_t(bound)==expected && sampler==0;
    }
    const auto error=api.glGetError(); valid=valid && error==0;
    std::ostringstream details;
    details<<" role="<<uniform<<" unit="<<unit<<" expected="<<expected
        <<" bound="<<bound<<" sampler="<<sampler<<" bindingSupported="<<valid
        <<" bindingError="<<error;
    diagnostic=details.str(); return valid;
}
}
