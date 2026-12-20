// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_water_lighting_capture.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void require(bool condition,const std::string& message)
{
    ++checks;
    if(!condition) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
struct Uniform
{
    std::string name;
    std::vector<float> values;
    int integer=0;
    bool integral=false;
};
struct Source
{
    std::vector<Uniform> uniforms{
        {"sun_up_factor",{},1,true},{"classic_mode",{},0,true},
        {"sunlight_color",{.8f,.6f,.4f},0,false},
        {"moonlight_color",{.11f,.23f,.37f},0,false},
        {"ambient_color",{.12f,.24f,.36f},0,false},
        {"blue_density",{.01f,.02f,.03f},0,false},
        {"lightnorm",{.3f,.4f,.5f},0,false},
        {"haze_density",{.08f},0,false},{"cloud_shadow",{.4f},0,false},
        {"density_multiplier",{.001f},0,false},
        {"distance_multiplier",{1.25f},0,false},{"max_y",{800.f},0,false},
        {"sky_sunlight_scale",{1.6f},0,false},
        {"sky_ambient_scale",{2.2f},0,false}};
    std::set<std::string> absent;
    std::string badLocation,badQuery;
    unsigned pending=0,errorQueries=0,floatQueries=0,intQueries=0;
    std::vector<std::string> locations,reads;
    Uniform& at(const std::string& name)
    {
        const auto found=std::find_if(uniforms.begin(),uniforms.end(),
            [&](const Uniform& value) { return value.name==name; });
        require(found!=uniforms.end(),"known fixture uniform "+name); return *found;
    }
    unsigned consumeError()
    {
        const auto error=pending; pending=0; return error;
    }
};
struct Api
{
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<unsigned()> glGetError;
    explicit Api(Source& source)
    {
        glGetUniformLocation=[&](std::uint32_t program,const char* name)
        {
            require(program==83,"query actual fixture program"); source.locations.emplace_back(name);
            if(source.badLocation==name) source.pending=0x0502;
            if(source.absent.count(name)) return -1;
            const auto found=std::find_if(source.uniforms.begin(),source.uniforms.end(),
                [&](const Uniform& value) { return value.name==name; });
            require(found!=source.uniforms.end(),"requested uniform belongs to stock inventory");
            return static_cast<int>(std::distance(source.uniforms.begin(),found))+1;
        };
        glGetUniformfv=[&](std::uint32_t program,int location,float* output)
        {
            require(program==83 && location>0 &&
                static_cast<std::size_t>(location)<=source.uniforms.size(),"valid actual float location");
            const auto& value=source.uniforms[static_cast<std::size_t>(location-1)];
            require(!value.integral,"float entry point used only for float uniform");
            std::copy(value.values.begin(),value.values.end(),output);
            ++source.floatQueries; source.reads.push_back(value.name);
            if(source.badQuery==value.name) source.pending=0x0502;
        };
        glGetUniformiv=[&](std::uint32_t program,int location,int* output)
        {
            require(program==83 && location>0 &&
                static_cast<std::size_t>(location)<=source.uniforms.size(),"valid actual integer location");
            const auto& value=source.uniforms[static_cast<std::size_t>(location-1)];
            require(value.integral,"integer entry point used only for integer uniform");
            *output=value.integer; ++source.intQueries; source.reads.push_back(value.name);
            if(source.badQuery==value.name) source.pending=0x0502;
        };
        glGetError=[&]() { ++source.errorQueries; return source.consumeError(); };
    }
};
bool equalLighting(const TerrainLightingParameters& a,const TerrainLightingParameters& b)
{
    return a.lightDirection==b.lightDirection && a.sunlight==b.sunlight && a.ambient==b.ambient &&
        a.lightNorm==b.lightNorm && a.blueDensity==b.blueDensity && a.preExposure==b.preExposure &&
        a.classicMode==b.classicMode && a.skyAmbientScale==b.skyAmbientScale &&
        a.skySunlightScale==b.skySunlightScale && a.cloudShadow==b.cloudShadow &&
        a.hazeDensity==b.hazeDensity && a.densityMultiplier==b.densityMultiplier && a.maxY==b.maxY &&
        a.ssaoIrradianceScale==b.ssaoIrradianceScale && a.ssaoIrradianceMax==b.ssaoIrradianceMax &&
        a.ssaoEffectValue==b.ssaoEffectValue && a.ssaoEffectSaturation==b.ssaoEffectSaturation;
}
TerrainLightingParameters metadata()
{
    TerrainLightingParameters value;
    value.lightDirection={{.6f,.8f,0.f}}; value.preExposure=9;
    value.ssaoIrradianceScale=1.2f; value.ssaoIrradianceMax=.25f;
    value.ssaoEffectValue=.7f; value.ssaoEffectSaturation=.3f;
    value.sunlight={{9,9,9}}; value.ambient={{8,8,8}};
    return value;
}
void cpuChecks()
{
    Source source; Api api(source); TerrainLightingParameters lighting;
    WaterAtmosphereParameters atmosphere;
    std::string diagnostic; std::uint32_t mask=0;
    const auto reset=[&]()
    {
        source=Source{}; lighting=metadata(); atmosphere.distanceMultiplier=31;
        diagnostic="stale"; mask=999;
    };
    const auto capture=[&]()
    {
        return captureProductionWaterLighting(api,83,lighting,atmosphere,diagnostic,&mask);
    };
    const auto cleared=[&]()
    {
        require(equalLighting(lighting,TerrainLightingParameters{}) &&
            atmosphere.distanceMultiplier==WaterAtmosphereParameters{}.distanceMultiplier && mask==0,
            "failure clears complete caller packet and optimized mask atomically");
    };
    const auto reject=[&](const std::string& expected)
    {
        require(!capture(),"reject "+expected);
        require(diagnostic==expected,"specific failure diagnostic: "+diagnostic); cleared();
    };
    unsigned captures=0,rejections=0;
    for(unsigned absent=0;absent<8;++absent) for(int sun=0;sun<2;++sun) for(int classic=0;classic<2;++classic)
    {
        reset(); source.at("sun_up_factor").integer=sun; source.at("classic_mode").integer=classic;
        if(absent&1u) source.absent.insert("ambient_color");
        if(absent&2u) source.absent.insert("cloud_shadow");
        if(absent&4u) source.absent.insert("sky_ambient_scale");
        // The non-selected color must never become an invented required input.
        source.at(sun?"moonlight_color":"sunlight_color").values[0]=
            std::numeric_limits<float>::quiet_NaN();
        require(capture(),"all optional absence combinations and both active sun/classic branches"); ++captures;
        require(diagnostic.empty() && mask==absent,"mask records only absent proven-dead fields");
        const auto& selected=source.at(sun?"sunlight_color":"moonlight_color").values;
        require(lighting.sunlight==std::array<float,3>{{selected[0],selected[1],selected[2]}},
            "actual selected sun or moon color owned");
        require(lighting.ambient==((absent&1u)?std::array<float,3>{}:
            std::array<float,3>{{.12f,.24f,.36f}}) && lighting.cloudShadow==((absent&2u)?0.f:.4f) &&
            lighting.skyAmbientScale==((absent&4u)?1.f:2.2f),"only unused absent inputs receive neutral values");
        require(lighting.blueDensity==std::array<float,3>{{.01f,.02f,.03f}} &&
            lighting.lightNorm==std::array<float,3>{{.3f,.4f,.5f}} && lighting.hazeDensity==.08f &&
            lighting.densityMultiplier==.001f && atmosphere.distanceMultiplier==1.25f &&
            lighting.maxY==800.f && lighting.skySunlightScale==1.6f &&
            lighting.classicMode==static_cast<float>(classic) && lighting.preExposure==1.f,
            "every active production float/scalar copied exactly without terrain approximation");
        const auto original=metadata();
        require(lighting.lightDirection==original.lightDirection &&
            lighting.ssaoIrradianceScale==original.ssaoIrradianceScale &&
            lighting.ssaoIrradianceMax==original.ssaoIrradianceMax &&
            lighting.ssaoEffectValue==original.ssaoEffectValue &&
            lighting.ssaoEffectSaturation==original.ssaoEffectSaturation,"actual unrelated metadata preserved");
        const auto saved=lighting;
        for(auto& uniform:source.uniforms) for(auto& value:uniform.values) value=63;
        require(equalLighting(lighting,saved) && atmosphere.distanceMultiplier==1.25f,
            "captured packet owns values after source mutation");
        require(source.locations.size()==13 && source.intQueries==2 &&
            source.reads.size()==13-((absent&1u)?1u:0u)-((absent&2u)?1u:0u)-((absent&4u)?1u:0u),
            "bounded actual query inventory and no read of absent field");
    }
    for(int sun=0;sun<2;++sun)
    {
        Source inventory; inventory.at("sun_up_factor").integer=sun;
        for(const auto& field:inventory.uniforms)
        {
            if(field.name==(sun?"moonlight_color":"sunlight_color")) continue;
            const bool optional=field.name=="ambient_color" || field.name=="cloud_shadow" ||
                field.name=="sky_ambient_scale";
            reset(); source.at("sun_up_factor").integer=sun; source.absent.insert(field.name);
            if(optional) { require(capture(),"optional clean -1 admitted"); ++captures; }
            else { reject("water-lighting-missing:"+field.name); ++rejections; }
            reset(); source.at("sun_up_factor").integer=sun; source.badLocation=field.name;
            reject("water-lighting-location:"+field.name); ++rejections;
            reset(); source.at("sun_up_factor").integer=sun; source.badQuery=field.name;
            reject("water-lighting-query:"+field.name); ++rejections;
            reset(); source.at("sun_up_factor").integer=sun;
            require(capture(),"corrected query retry succeeds"); ++captures;
            if(optional)
            {
                reset(); source.at("sun_up_factor").integer=sun;
                source.absent.insert(field.name); source.badLocation=field.name;
                reject("water-lighting-location:"+field.name); ++rejections;
            }
            if(!field.integral) for(std::size_t component=0;component<field.values.size();++component)
                for(const float invalid:{std::numeric_limits<float>::quiet_NaN(),
                    std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity()})
                {
                    reset(); source.at("sun_up_factor").integer=sun;
                    source.at(field.name).values[component]=invalid;
                    reject("water-lighting-nonfinite:"+field.name); ++rejections;
                    reset(); source.at("sun_up_factor").integer=sun;
                    require(capture(),"finite corrected retry succeeds"); ++captures;
                }
        }
    }
    for(const char* name:{"sun_up_factor","classic_mode"}) for(const int invalid:{-1,2,99})
    {
        reset(); source.at(name).integer=invalid;
        reject(std::string("water-lighting-range:")+name); ++rejections;
    }
    struct Range { const char* name; float low,high; };
    for(const auto& range:std::vector<Range>{{"sunlight_color",0,64},{"ambient_color",0,64},
        {"blue_density",0,64},{"lightnorm",-1,1},{"haze_density",0,64},{"cloud_shadow",0,1},
        {"density_multiplier",0,64},{"distance_multiplier",0,64},{"max_y",.001f,1000000},
        {"sky_sunlight_scale",0,64},{"sky_ambient_scale",0,64}})
        for(std::size_t component=0;component<Source{}.at(range.name).values.size();++component)
            for(float invalid:{range.name==std::string("max_y")?0.f:range.low-1.f,range.high+1.f})
            {
                reset(); source.at(range.name).values[component]=invalid;
                reject("water-lighting-invalid-packet"); ++rejections;
                reset(); require(capture(),"range corrected retry succeeds"); ++captures;
            }
    reset(); lighting.lightDirection={{2,0,0}};
    reject("water-lighting-invalid-packet"); ++rejections;
    reset(); lighting.ssaoIrradianceScale=std::numeric_limits<float>::quiet_NaN();
    reject("water-lighting-invalid-packet"); ++rejections;
    reset(); source.pending=0x0502; reject("water-lighting-entry"); ++rejections;
    require(source.locations.empty(),"pending error rejects before any uniform query");
    for(unsigned missing=0;missing<5;++missing)
    {
        reset(); Api absentApi(source);
        if(missing==0) absentApi.glGetUniformLocation=nullptr;
        if(missing==1) absentApi.glGetUniformfv=nullptr;
        if(missing==2) absentApi.glGetUniformiv=nullptr;
        if(missing==3) absentApi.glGetError=nullptr;
        require(!captureProductionWaterLighting(absentApi,missing==4?0u:83u,lighting,atmosphere,
            diagnostic,&mask) && diagnostic=="water-lighting-entry-point","missing entry point/program rejected");
        cleared(); require(source.locations.empty(),"entry rejection performs no GL queries"); ++rejections;
    }
    reset(); std::vector<std::pair<std::string,std::string>> boundaries;
    require(captureProductionWaterLighting(api,83,lighting,atmosphere,diagnostic,&mask,
        [&](const char* phase,const char* name)
        {
            boundaries.emplace_back(phase,name); return source.consumeError()==0;
        }),"viewer-owned boundary collector capture succeeds"); ++captures;
    require(source.errorQueries==0 && boundaries.size()==27 &&
        boundaries.front()==std::make_pair(std::string("lighting"),std::string("production-entry-pending")) &&
        boundaries.back()==std::make_pair(std::string("lighting-glGetUniformfv"),std::string("sky_ambient_scale")),
        "every entry/location/read reaches caller collector without an earlier GL error drain");
    reset(); source.badQuery="sky_ambient_scale";
    require(!captureProductionWaterLighting(api,83,lighting,atmosphere,diagnostic,&mask,
        [&](const char*,const char*) { return source.consumeError()==0; }) &&
        diagnostic=="water-lighting-query:sky_ambient_scale","collector retains late optional live read error");
    cleared(); require(source.errorQueries==0,"failure also preserves collector ownership"); ++rejections;
    reset(); require(captureProductionWaterLighting(api,83,lighting,atmosphere,diagnostic),
        "mask is optional and successful retry clears stale diagnostic"); ++captures;
    std::cout<<"[PASS] Production water lighting CPU checks="<<checks<<" captures="<<captures<<
        " rejections="<<rejections<<": active sun/moon/classic values, all 8 dead-field combinations, strict location/query/nonfinite/ranges, atomic retry and boundary ownership; no GL context\n";
}
}
int main() { cpuChecks(); return 0; }
