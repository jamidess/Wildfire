// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_lighting.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace firedodo_native
{
inline constexpr std::uint32_t waterLightingOptimizedAmbient=1u;
inline constexpr std::uint32_t waterLightingOptimizedCloudShadow=2u;
inline constexpr std::uint32_t waterLightingOptimizedSkyAmbientScale=4u;

// Capture the actual linked production-water inputs. The class3 water color
// consumes sunlight/attenuation and probe radiance; returned irradiance and
// additive atmospheric haze are unused. Only the three corresponding ambient
// uniforms may therefore be absent. An unexpectedly live uniform is still
// read strictly. No missing active color input acquires an invented value.
//
// A supplied boundary callback owns error collection (phase, uniform name),
// preserving the viewer's diagnostic evidence rather than draining it first.
template<class Api,class Boundary>
bool captureProductionWaterLighting(Api& api,std::uint32_t program,
    TerrainLightingParameters& lighting,WaterAtmosphereParameters& atmosphere,
    std::string& diagnostic,std::uint32_t* optimizedMask,Boundary&& boundary)
{
    TerrainLightingParameters candidate=lighting;
    lighting={}; atmosphere={}; diagnostic.clear();
    if(optimizedMask) *optimizedMask=0;
    if(!program || !api.glGetUniformLocation || !api.glGetUniformfv ||
        !api.glGetUniformiv || !api.glGetError)
    {
        diagnostic="water-lighting-entry-point"; return false;
    }
    if(!boundary("lighting","production-entry-pending"))
    {
        diagnostic="water-lighting-entry"; return false;
    }
    WaterAtmosphereParameters candidateAtmosphere;
    std::uint32_t candidateMask=0;
    const auto location=[&](const char* name,int& result,std::uint32_t optionalBit)
    {
        result=api.glGetUniformLocation(program,name);
        if(!boundary("lighting-uniform-location",name))
        {
            diagnostic=std::string("water-lighting-location:")+name; return false;
        }
        if(result<0)
        {
            if(!optionalBit)
            {
                diagnostic=std::string("water-lighting-missing:")+name; return false;
            }
            candidateMask|=optionalBit;
        }
        return true;
    };
    const auto read3=[&](const char* name,std::array<float,3>& output,
        std::uint32_t optionalBit=0)
    {
        int field=-1;
        if(!location(name,field,optionalBit)) return false;
        output={};
        if(field<0) return true;
        std::array<float,3> values{};
        api.glGetUniformfv(program,field,values.data());
        if(!boundary("lighting-glGetUniformfv",name))
        {
            diagnostic=std::string("water-lighting-query:")+name; return false;
        }
        for(float value:values) if(!std::isfinite(value))
        {
            diagnostic=std::string("water-lighting-nonfinite:")+name; return false;
        }
        output=values; return true;
    };
    const auto read1=[&](const char* name,float& output,
        std::uint32_t optionalBit=0,float absentValue=0.f)
    {
        int field=-1;
        if(!location(name,field,optionalBit)) return false;
        output=absentValue;
        if(field<0) return true;
        float value=0;
        api.glGetUniformfv(program,field,&value);
        if(!boundary("lighting-glGetUniformfv",name))
        {
            diagnostic=std::string("water-lighting-query:")+name; return false;
        }
        if(!std::isfinite(value))
        {
            diagnostic=std::string("water-lighting-nonfinite:")+name; return false;
        }
        output=value; return true;
    };
    const auto readInt=[&](const char* name,int& output)
    {
        int field=-1;
        if(!location(name,field,0)) return false;
        int value=0;
        api.glGetUniformiv(program,field,&value);
        if(!boundary("lighting-glGetUniformiv",name))
        {
            diagnostic=std::string("water-lighting-query:")+name; return false;
        }
        if(value!=0 && value!=1)
        {
            diagnostic=std::string("water-lighting-range:")+name; return false;
        }
        output=value; return true;
    };
    int sunUp=0,classic=0;
    if(!readInt("sun_up_factor",sunUp) || !readInt("classic_mode",classic) ||
        !read3(sunUp?"sunlight_color":"moonlight_color",candidate.sunlight) ||
        !read3("ambient_color",candidate.ambient,waterLightingOptimizedAmbient) ||
        !read3("blue_density",candidate.blueDensity) ||
        !read3("lightnorm",candidate.lightNorm) ||
        !read1("haze_density",candidate.hazeDensity) ||
        !read1("cloud_shadow",candidate.cloudShadow,waterLightingOptimizedCloudShadow) ||
        !read1("density_multiplier",candidate.densityMultiplier) ||
        !read1("distance_multiplier",candidateAtmosphere.distanceMultiplier) ||
        !read1("max_y",candidate.maxY) ||
        !read1("sky_sunlight_scale",candidate.skySunlightScale) ||
        !read1("sky_ambient_scale",candidate.skyAmbientScale,
            waterLightingOptimizedSkyAmbientScale,1.f)) return false;
    candidate.classicMode=static_cast<float>(classic);
    candidate.preExposure=1.f; // Stock water applies no punctual pre-exposure.
    if(!candidate.valid() || !candidateAtmosphere.valid())
    {
        diagnostic="water-lighting-invalid-packet"; return false;
    }
    lighting=std::move(candidate); atmosphere=candidateAtmosphere;
    if(optimizedMask) *optimizedMask=candidateMask;
    return true;
}

template<class Api>
bool captureProductionWaterLighting(Api& api,std::uint32_t program,
    TerrainLightingParameters& lighting,WaterAtmosphereParameters& atmosphere,
    std::string& diagnostic,std::uint32_t* optimizedMask=nullptr)
{
    return captureProductionWaterLighting(api,program,lighting,atmosphere,
        diagnostic,optimizedMask,[&](const char*,const char*) { return api.glGetError()==0; });
}
}
