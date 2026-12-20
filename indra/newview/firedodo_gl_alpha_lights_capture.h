// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_alpha_blend.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace firedodo_native
{
// The forward shader uses the actual seven hardware-light slots selected for
// this draw. Optimized-out fields are zero; slot zero belongs to directional
// lighting and is not queried here. A failure never publishes a partial table.
template<class Api>
bool captureAlphaBlendLights(Api& api,std::uint32_t program,AlphaBlendLights& lights,
    std::string& diagnostic,const char* diagnosticPrefix="alpha")
{
    lights={}; diagnostic.clear();
    const std::string prefix=diagnosticPrefix?diagnosticPrefix:"alpha";
    if(!program || !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetError)
        { diagnostic="missing-"+prefix+"-light-entry-point"; return false; }
    AlphaBlendLights candidate;
    const auto lightUniform=[&](const char* field,unsigned index,
        std::array<float,4>& output,unsigned components)
    {
        const auto name=std::string(field)+"["+std::to_string(index)+"]";
        const auto location=api.glGetUniformLocation(program,name.c_str());
        if(api.glGetError()!=0)
            { diagnostic=prefix+"-light-location:"+name; return false; }
        if(location<0) return true;
        std::array<float,4> values{};
        api.glGetUniformfv(program,location,values.data());
        if(api.glGetError()!=0)
            { diagnostic=prefix+"-light-query:"+name; return false; }
        for(unsigned component=0;component<components;++component)
        {
            if(!std::isfinite(values[component]))
                { diagnostic="nonfinite-"+prefix+"-light:"+name; return false; }
            output[component]=values[component];
        }
        return true;
    };
    for(unsigned index=1;index<8;++index)
        if(!lightUniform("light_position",index,candidate.position[index],4) ||
            !lightUniform("light_direction",index,candidate.direction[index],3) ||
            !lightUniform("light_attenuation",index,candidate.attenuation[index],4) ||
            !lightUniform("light_diffuse",index,candidate.diffuse[index],3)) return false;
    lights=std::move(candidate);
    return true;
}
}
