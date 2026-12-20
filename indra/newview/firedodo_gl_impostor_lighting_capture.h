// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_alpha_blend_capture.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
struct ImpostorLightingObservation
{
    TerrainLightingParameters lighting;
    AlphaBlendAtmosphereParameters atmosphere;
    bool captured=false;
    ImpostorLightingObservation() { lighting.preExposure=0.f; }
    void clear() { lighting={}; lighting.preExposure=0.f; atmosphere={}; captured=false; }
    bool valid() const {
        return captured && (lighting.classicMode==0.f || lighting.classicMode==1.f) && lighting.preExposure==1.f &&
            lighting.valid() && atmosphere.valid();
    }
};

// Keep the original classic-only packet contract for callers which have not
// admitted or captured the modern branch's irradiance dependencies.
struct ImpostorClassicLightingObservation : ImpostorLightingObservation
{
    bool valid() const { return ImpostorLightingObservation::valid() && lighting.classicMode==1.f; }
};

// Observe the actual full alphaV/alphaF lighting branch while linked
// and bound. Program-family, shadow and probe admission remain the caller's
// responsibility. This helper reads no image, environment object or native
// resource. The baseline supplies only fields optimized out of this program;
// selected sun/moon color and direction NEVER fall back to that baseline.
// Preserve their raw values: in particular do not normalize an offscreen
// direction or substitute the ordinary main camera's direction.
template<class Api>
bool captureImpostorPostLighting(Api& api,std::uint32_t program,
    const TerrainLightingParameters& inactiveBaseline,ImpostorLightingObservation& output,
    std::string& diagnostic)
{
    output.clear(); diagnostic.clear();
    const auto fail=[&](const auto& reason) {
        try { diagnostic=reason; } catch(...) { diagnostic.clear(); }
        return false;
    };
    if(!program || !inactiveBaseline.valid() || inactiveBaseline.preExposure!=1.f)
        return fail("invalid-impostor-lighting-program-or-baseline");
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetActiveUniform ||
       !api.glGetUniformLocation || !api.glGetUniformiv || !api.glGetUniformfv || !api.glGetError)
        return fail("missing-impostor-lighting-entry-point");
    try {
        int current=0; api.glGetIntegerv(0x8b8d,&current);
        if(api.glGetError()!=0 || current<0 || static_cast<std::uint32_t>(current)!=program)
            return fail("impostor-lighting-current-program");
        int linked=0,count=0,capacity=0;
        api.glGetProgramiv(program,0x8b82,&linked);
        api.glGetProgramiv(program,0x8b86,&count);
        api.glGetProgramiv(program,0x8b87,&capacity);
        if(api.glGetError()!=0 || !linked || count<=0 || count>16384 || capacity<=0 || capacity>4096)
            return fail("invalid-impostor-lighting-reflection");
        struct Uniform { const char* name; std::uint32_t type; bool found=false; };
        constexpr std::uint32_t scalar=0x1406,integer=0x1404,vec3=0x8b51,vec4=0x8b52;
        std::array<Uniform,24> uniforms{{
            {"classic_mode",integer,false},{"sun_up_factor",integer,false},
            {"sun_dir",vec3,false},{"moon_dir",vec3,false},
            {"sunlight_color",vec3,false},{"moonlight_color",vec3,false},
            {"lightnorm",vec3,false},{"ambient_color",vec3,false},{"blue_density",vec3,false},
            {"cloud_shadow",scalar,false},{"haze_density",scalar,false},{"density_multiplier",scalar,false},
            {"max_y",scalar,false},{"sky_sunlight_scale",scalar,false},{"sky_ambient_scale",scalar,false},
            {"blue_horizon",vec3,false},{"haze_horizon",scalar,false},{"distance_multiplier",scalar,false},
            {"glow",vec3,false},{"sun_moon_glow_factor",scalar,false},{"sky_hdr_scale",scalar,false},
            {"waterFogColor",vec4,false},{"waterFogDensity",scalar,false},{"waterFogKS",scalar,false}
        }};
        std::vector<char> name(static_cast<std::size_t>(capacity),0);
        for(int at=0;at<count;++at) {
            int length=0,size=0; std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),capacity,&length,&size,&type,name.data());
            if(api.glGetError()!=0 || length<=0 || length>=capacity)
                return fail("impostor-lighting-active-uniform-query");
            const std::string observed(name.data(),static_cast<std::size_t>(length));
            for(auto& expected:uniforms) {
                const auto fieldLength=std::strlen(expected.name);
                // Array reflection normally reports name[0]. Do not let a
                // recognized indexed name bypass admission before the common
                // atmosphere reader queries its base name into scalar/vec4.
                if(observed.size()>fieldLength && observed.compare(0,fieldLength,expected.name)==0 && observed[fieldLength]=='[')
                    return fail(std::string("impostor-lighting-indexed-uniform:")+expected.name);
                if(observed==expected.name) {
                    if(expected.found || size!=1 || type!=expected.type)
                        return fail(std::string("impostor-lighting-uniform-type-or-count:")+expected.name);
                    expected.found=true;
                }
            }
        }
        const auto readInteger=[&](unsigned index,int& value) {
            const auto& uniform=uniforms[index];
            if(!uniform.found) return fail(std::string("missing-impostor-lighting-uniform:")+uniform.name);
            const auto location=api.glGetUniformLocation(program,uniform.name);
            if(api.glGetError()!=0 || location<0) return fail(std::string("impostor-lighting-uniform-location:")+uniform.name);
            api.glGetUniformiv(program,location,&value);
            if(api.glGetError()!=0) return fail(std::string("impostor-lighting-integer-query:")+uniform.name);
            return true;
        };
        int classic=0,sunUp=0;
        if(!readInteger(0,classic) || !readInteger(1,sunUp)) return false;
        if(classic!=0 && classic!=1) return fail("impostor-lighting-classic-mode-domain");
        if(sunUp!=0 && sunUp!=1) return fail("impostor-lighting-sun-up-domain");
        ImpostorLightingObservation candidate; candidate.lighting=inactiveBaseline;
        candidate.lighting.classicMode=static_cast<float>(classic);
        const auto readFloat=[&](unsigned index,float* values,unsigned width,bool required=false) {
            const auto& uniform=uniforms[index];
            if(!uniform.found) return required?fail(std::string("missing-impostor-lighting-uniform:")+uniform.name):true;
            const auto location=api.glGetUniformLocation(program,uniform.name);
            if(api.glGetError()!=0 || location<0) return fail(std::string("impostor-lighting-uniform-location:")+uniform.name);
            std::array<float,16> observed{}; api.glGetUniformfv(program,location,observed.data());
            if(api.glGetError()!=0) return fail(std::string("impostor-lighting-float-query:")+uniform.name);
            for(unsigned lane=0;lane<width;++lane) if(!std::isfinite(observed[lane]))
                return fail(std::string("nonfinite-impostor-lighting-uniform:")+uniform.name);
            std::copy_n(observed.begin(),width,values); return true;
        };
        auto& light=candidate.lighting;
        if(!readFloat(sunUp==1?2:3,light.lightDirection.data(),3,true) ||
           !readFloat(sunUp==1?4:5,light.sunlight.data(),3,true) ||
           !readFloat(6,light.lightNorm.data(),3) || !readFloat(7,light.ambient.data(),3) ||
           !readFloat(8,light.blueDensity.data(),3) || !readFloat(9,&light.cloudShadow,1) ||
           !readFloat(10,&light.hazeDensity,1) || !readFloat(11,&light.densityMultiplier,1) ||
           !readFloat(12,&light.maxY,1) || !readFloat(13,&light.skySunlightScale,1) ||
           !readFloat(14,&light.skyAmbientScale,1)) return false;
        // The shared main observer permits inactive atmosphere uniforms.
        // Here reflection proved these fields active, so a failed location
        // query must not silently look like an optimized-out field.
        for(unsigned index=15;index<uniforms.size();++index) if(uniforms[index].found) {
            const auto location=api.glGetUniformLocation(program,uniforms[index].name);
            if(api.glGetError()!=0 || location<0)
                return fail(std::string("impostor-lighting-uniform-location:")+uniforms[index].name);
        }
        std::uint32_t fields=0;
        if(!captureAlphaBlendAtmosphere(api,program,candidate.atmosphere,fields,diagnostic)) return false;
        if(api.glGetError()!=0) return fail("impostor-lighting-atmosphere-query");
        candidate.captured=true;
        if(!candidate.valid()) return fail("invalid-impostor-lighting-observation");
        output=std::move(candidate); return true;
    }
    catch(...) { output.clear(); return fail("impostor-lighting-observation-allocation"); }
}

// Compatibility entry point: observing modern light uniforms alone never
// grants the old classic caller admission to an uncaptured probe branch.
template<class Api>
bool captureImpostorClassicPostLighting(Api& api,std::uint32_t program,
    const TerrainLightingParameters& inactiveBaseline,ImpostorClassicLightingObservation& output,
    std::string& diagnostic)
{
    output.clear();
    ImpostorLightingObservation candidate;
    if(!captureImpostorPostLighting(api,program,inactiveBaseline,candidate,diagnostic)) return false;
    if(candidate.lighting.classicMode!=1.f) {
        try { diagnostic="impostor-lighting-classic-only"; } catch(...) { diagnostic.clear(); }
        return false;
    }
    static_cast<ImpostorLightingObservation&>(output)=std::move(candidate);
    return output.valid();
}
}
