// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_impostor_lighting_capture.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace impostor_lighting_test
{
using namespace firedodo_native;
static unsigned checks=0,captures=0;
static void check(bool value,const char* message) { ++checks; if(!value) throw std::runtime_error(message); }
struct Uniform
{
    std::string name;
    std::uint32_t type=0x1406;
    int size=1,integer=0;
    std::array<float,4> value{};
    std::string reflectedName;
};
struct Api
{
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetProgramiv;
    std::function<void(std::uint32_t,std::uint32_t,int,int*,int*,std::uint32_t*,char*)> glGetActiveUniform;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<std::uint32_t()> glGetError;
};
struct Mock
{
    static constexpr std::uint32_t program=123;
    std::vector<Uniform> uniforms;
    Api api;
    int current=static_cast<int>(program),capacity=128;
    bool linked=true;
    std::uint32_t error=0;
    std::string missingLocation,errorUniform;
    unsigned queryError=0,floatReads=0;
    Mock() {
        const auto scalar=[&](const char* name,float value) { uniforms.push_back({name,0x1406,1,0,{{value,0,0,0}}}); };
        const auto vector=[&](const char* name,std::array<float,4> value,std::uint32_t type=0x8b51) {
            uniforms.push_back({name,type,1,0,value});
        };
        uniforms.push_back({"classic_mode",0x1404,1,1,{}}); uniforms.push_back({"sun_up_factor",0x1404,1,1,{}});
        vector("sun_dir",{{1,0,0,0}}); vector("moon_dir",{{0,-1,0,0}});
        vector("sunlight_color",{{.8f,.6f,.4f,0}}); vector("moonlight_color",{{.03f,.07f,.11f,0}});
        vector("lightnorm",{{0,1,0,0}}); vector("ambient_color",{{.2f,.3f,.4f,0}});
        vector("blue_density",{{.005f,.007f,.01f,0}});
        scalar("cloud_shadow",.2f); scalar("haze_density",.02f); scalar("density_multiplier",.0001f); scalar("max_y",100);
        scalar("sky_sunlight_scale",1.7f); scalar("sky_ambient_scale",.9f);
        vector("blue_horizon",{{.1f,.2f,.3f,0}}); scalar("haze_horizon",.15f); scalar("distance_multiplier",.2f);
        vector("glow",{{1.1f,0,-1.2f,0}}); scalar("sun_moon_glow_factor",.4f); scalar("sky_hdr_scale",1.2f);
        vector("waterFogColor",{{.01f,.02f,.03f,.4f}},0x8b52); scalar("waterFogDensity",.005f); scalar("waterFogKS",1.5f);
        api.glGetIntegerv=[this](std::uint32_t name,int* value) {
            if(name!=0x8b8d) error=0x502;
            *value=current; if(queryError==1) error=0x502;
        };
        api.glGetProgramiv=[this](std::uint32_t id,std::uint32_t name,int* value) {
            if(id!=program) error=0x502;
            if(name==0x8b82) *value=linked?1:0;
            else if(name==0x8b86) *value=static_cast<int>(uniforms.size());
            else if(name==0x8b87) *value=capacity;
            else error=0x502;
            if(queryError==2) error=0x502;
        };
        api.glGetActiveUniform=[this](std::uint32_t id,std::uint32_t index,int room,int* length,int* size,std::uint32_t* type,char* name) {
            if(id!=program || index>=uniforms.size()) { error=0x502; return; }
            const auto& source=uniforms[index];
            const auto& reflected=source.reflectedName.empty()?source.name:source.reflectedName;
            *length=static_cast<int>(reflected.size()); *size=source.size; *type=source.type;
            if(room<=*length) { error=0x502; return; }
            std::memcpy(name,reflected.c_str(),reflected.size()+1);
            if(queryError==3) error=0x502;
        };
        api.glGetUniformLocation=[this](std::uint32_t id,const char* name) {
            if(id!=program || queryError==4) error=0x502;
            if(missingLocation==name) return -1;
            for(std::size_t at=0;at<uniforms.size();++at) if(uniforms[at].name==name) return static_cast<int>(at)+1;
            return -1;
        };
        api.glGetUniformiv=[this](std::uint32_t id,int location,int* value) {
            if(id!=program || location<=0 || static_cast<std::size_t>(location)>uniforms.size()) { error=0x502; return; }
            const auto& source=uniforms[static_cast<std::size_t>(location)-1]; *value=source.integer;
            if(queryError==5 || errorUniform==source.name) error=0x502;
        };
        api.glGetUniformfv=[this](std::uint32_t id,int location,float* value) {
            if(id!=program || location<=0 || static_cast<std::size_t>(location)>uniforms.size()) { error=0x502; return; }
            const auto& source=uniforms[static_cast<std::size_t>(location)-1];
            const unsigned width=source.type==0x8b51?3u:source.type==0x8b52?4u:1u;
            std::copy_n(source.value.begin(),width,value); ++floatReads;
            if(queryError==6 || errorUniform==source.name) error=0x502;
        };
        api.glGetError=[this]() { const auto result=error; error=0; return result; };
    }
    Mock(const Mock&)=delete;
    Mock& operator=(const Mock&)=delete;
    Uniform& get(const char* name) {
        for(auto& value:uniforms) if(value.name==name) return value;
        throw std::runtime_error("fixture uniform missing");
    }
    void erase(const char* name) {
        uniforms.erase(std::remove_if(uniforms.begin(),uniforms.end(),[&](const auto& value) { return value.name==name; }),uniforms.end());
    }
};
static TerrainLightingParameters baseline()
{
    TerrainLightingParameters result; result.lightDirection={{0,0,1}}; result.sunlight={{.91f,.92f,.93f}};
    result.ambient={{.01f,.02f,.03f}}; result.blueDensity={{.001f,.002f,.003f}};
    result.cloudShadow=.11f; result.hazeDensity=.12f; result.densityMultiplier=.13f; result.maxY=99;
    result.skyAmbientScale=1.3f; result.skySunlightScale=1.4f; return result;
}
static ImpostorClassicLightingObservation observed(Mock& mock)
{
    ImpostorClassicLightingObservation result; std::string diagnostic;
    check(captureImpostorClassicPostLighting(mock.api,Mock::program,baseline(),result,diagnostic)&&result.valid()&&diagnostic.empty(),
        "effective linked classic lighting captures without environment/probe reads or a GL context"); ++captures; return result;
}
static ImpostorClassicLightingObservation validSeed;
static ImpostorLightingObservation validModernSeed;
static void rejects(Mock& mock,const char* message,const TerrainLightingParameters& source=baseline(),std::uint32_t program=Mock::program)
{
    auto output=validSeed; std::string diagnostic;
    check(output.valid(),"negative observation starts with a previously valid caller-owned packet");
    check(!captureImpostorClassicPostLighting(mock.api,program,source,output,diagnostic)&&!output.valid()&&
        !output.captured&&output.lighting.preExposure==0.f&&!diagnostic.empty(),message);
}
static ImpostorLightingObservation observedGeneric(Mock& mock,const TerrainLightingParameters& source=baseline())
{
    ImpostorLightingObservation result; std::string diagnostic;
    check(captureImpostorPostLighting(mock.api,Mock::program,source,result,diagnostic)&&result.valid()&&diagnostic.empty(),
        "generic observer captures only actual linked mode and uniforms without granting probe ownership");
    ++captures; return result;
}
static void rejectsGeneric(Mock& mock,const char* message,const TerrainLightingParameters& source=baseline(),
    std::uint32_t program=Mock::program)
{
    auto output=validModernSeed; std::string diagnostic;
    check(output.valid()&&output.lighting.classicMode==0.f,"generic negative starts with an owned modern observation");
    check(!captureImpostorPostLighting(mock.api,program,source,output,diagnostic)&&!output.valid()&&
        !output.captured&&output.lighting.preExposure==0.f&&!diagnostic.empty(),message);
}
static void success()
{
    Mock sun; const auto day=observed(sun); validSeed=day;
    check(day.lighting.lightDirection==std::array<float,3>{{1,0,0}}&&day.lighting.lightDirection!=baseline().lightDirection,
        "impostor-view linked direction overrides the distinct ordinary main camera baseline without normalization");
    check(day.lighting.sunlight==std::array<float,3>{{.8f,.6f,.4f}}&&day.lighting.classicMode==1&&day.lighting.preExposure==1,
        "actual day branch preserves linked sun color and direct source exposure");
    check(day.lighting.ambient==std::array<float,3>{{.2f,.3f,.4f}}&&day.lighting.blueDensity==std::array<float,3>{{.005f,.007f,.01f}}&&
        day.lighting.cloudShadow==.2f&&day.lighting.hazeDensity==.02f&&day.lighting.densityMultiplier==.0001f&&
        day.lighting.maxY==100&&day.lighting.skySunlightScale==1.7f&&day.lighting.skyAmbientScale==.9f,
        "all active atmosphere lighting fields come from actual linked uniforms");
    check(day.atmosphere.blueHorizon==std::array<float,3>{{.1f,.2f,.3f}}&&day.atmosphere.hazeHorizon==.15f&&
        day.atmosphere.distanceMultiplier==.2f&&day.atmosphere.glow==std::array<float,3>{{1.1f,0,-1.2f}}&&
        day.atmosphere.sunMoonGlowFactor==.4f&&day.atmosphere.skyHdrScale==1.2f&&
        day.atmosphere.waterFogColor==std::array<float,4>{{.01f,.02f,.03f,.4f}}&&
        day.atmosphere.waterFogDensity==.005f&&day.atmosphere.waterFogKS==1.5f,
        "active haze/glow/sky and water fog fields are owned with their actual reflected types");
    sun.get("sun_up_factor").integer=0; sun.get("ambient_color").value={{.4f,.2f,.1f,0}}; sun.get("glow").value[0]=2;
    const auto night=observed(sun);
    check(night.lighting.lightDirection==std::array<float,3>{{0,-1,0}}&&night.lighting.sunlight==std::array<float,3>{{.03f,.07f,.11f}},
        "actual night selection captures moon direction and moon color instead of sun or environment fallback");
    check(day.lighting.sunlight!=night.lighting.sunlight&&day.lighting.ambient[0]==.2f&&day.atmosphere.glow[0]==1.1f&&
        night.lighting.ambient[0]==.4f&&night.atmosphere.glow[0]==2,
        "separate physical post-pass observations remain immutable after source uniform mutation");
    Mock inactive; inactive.erase("moon_dir"); inactive.erase("moonlight_color"); inactive.erase("ambient_color");
    inactive.erase("sky_sunlight_scale"); inactive.erase("waterFogKS"); const auto omitted=observed(inactive);
    check(omitted.lighting.sunlight==day.lighting.sunlight&&omitted.lighting.ambient==baseline().ambient&&
        omitted.lighting.skySunlightScale==baseline().skySunlightScale&&omitted.atmosphere.waterFogKS==1,
        "only genuinely inactive optional fields retain baseline/default values; unselected branch may be optimized out");
}
static void negatives()
{
    for(bool night:{false,true}) for(const char* name:night?std::array<const char*,4>{{"classic_mode","sun_up_factor","moon_dir","moonlight_color"}}:
        std::array<const char*,4>{{"classic_mode","sun_up_factor","sun_dir","sunlight_color"}}) {
        Mock missing; missing.get("sun_up_factor").integer=night?0:1; missing.erase(name);
        rejects(missing,"missing required selection/selected color/direction rejects and clears previous output");
        Mock location; location.get("sun_up_factor").integer=night?0:1; location.missingLocation=name;
        rejects(location,"active required uniform with missing location never falls back to environment values");
    }
    for(const char* name:{"classic_mode","sun_up_factor","sun_dir","moon_dir","sunlight_color","moonlight_color", "lightnorm", "ambient_color", "blue_density", "cloud_shadow", "haze_density", "density_multiplier", "max_y", "sky_sunlight_scale", "sky_ambient_scale", "blue_horizon", "haze_horizon", "distance_multiplier", "glow", "sun_moon_glow_factor", "sky_hdr_scale", "waterFogColor", "waterFogDensity", "waterFogKS"}) {
        Mock type; auto& wrong=type.get(name); wrong.type=wrong.type==0x1404?0x1406:0x1404;
        rejects(type,"wrong reflected type of any active represented lighting/fog uniform refuses before value reads");
        Mock array; array.get(name).size=2; rejects(array,"represented uniform arrays cannot alias one native scalar/vector packet");
    }
    for(const char* name:{"sun_dir","sunlight_color","lightnorm","ambient_color","blue_density","cloud_shadow","haze_density",
        "density_multiplier","max_y","sky_sunlight_scale","sky_ambient_scale","blue_horizon","haze_horizon","distance_multiplier",
        "glow","sun_moon_glow_factor","sky_hdr_scale","waterFogColor","waterFogDensity","waterFogKS"}) {
        Mock nonfinite; nonfinite.get(name).value[0]=std::numeric_limits<float>::quiet_NaN();
        rejects(nonfinite,"nonfinite consumed linked lighting/fog field refuses atomic owned observation");
    }
    Mock nightNan; nightNan.get("sun_up_factor").integer=0; nightNan.get("moonlight_color").value[1]=std::numeric_limits<float>::infinity();
    rejects(nightNan,"nonfinite selected moon color refuses without substituting the finite sun color");
    for(const char* name:{"waterFogColor","glow","ambient_color"}) {
        Mock indexed; auto& field=indexed.get(name); field.reflectedName=std::string(name)+"[0]"; field.size=2;
        rejects(indexed,"indexed active uniform name cannot bypass typed admission through its later base-name location");
        check(indexed.floatReads==0,"indexed reflection refuses before a scalar/vec4 buffer can receive an incompatible source value");
        Mock indexedMatrix; auto& matrix=indexedMatrix.get(name); matrix.reflectedName=std::string(name)+"[0]"; matrix.type=0x8b5c;
        rejects(indexedMatrix,"indexed matrix reflection cannot bypass the bounded atmosphere vector reader");
    }
    Mock direction; direction.get("sun_dir").value={{2,0,0,0}};
    rejects(direction,"nonunit source light direction rejects rather than being normalized into different shader input");
    Mock classic; classic.get("classic_mode").integer=0;
    rejects(classic,"modern irradiance dependencies are outside this classic-only observer and clear output");
    Mock sunDomain; sunDomain.get("sun_up_factor").integer=2;
    rejects(sunDomain,"unsupported source sun-up domain cannot be guessed as a moon branch");
    Mock current; current.current=124; rejects(current,"current shader mismatch rejects before observing another program's lighting");
    Mock unlinked; unlinked.linked=false; rejects(unlinked,"unlinked source shader refuses before uniforms");
    Mock capacity; capacity.capacity=4097; rejects(capacity,"unbounded reflection name allocation refuses before ownership");
    Mock duplicate; duplicate.uniforms.push_back(duplicate.get("sun_dir")); rejects(duplicate,"duplicate reflected name refuses ambiguous source schema");
    for(unsigned stage=1;stage<=6;++stage) { Mock error; error.queryError=stage; rejects(error,"GL query failure cannot publish partially captured lighting"); }
    Mock fogError; fogError.errorUniform="waterFogDensity"; rejects(fogError,"late atmosphere GL error clears complete earlier light observations");
    Mock fogLocation; fogLocation.missingLocation="waterFogKS";
    rejects(fogLocation,"reflected active atmosphere uniform cannot masquerade as inactive after location failure");
    Mock noProgram; rejects(noProgram,"zero source program refuses before any GL query",baseline(),0);
    Mock badBaseline; auto wrongBaseline=baseline(); wrongBaseline.preExposure=2;
    rejects(badBaseline,"baseline cannot introduce pre-exposure to the unchanged source alpha program",wrongBaseline);
    Mock missingApi; missingApi.api.glGetActiveUniform={}; rejects(missingApi,"missing reflection entry point refuses before unsafe typed uniform reads");
}
static void modernSuccess()
{
    Mock modern; modern.get("classic_mode").integer=0;
    modern.get("sun_dir").value={{0,.6f,.8f,0}};
    auto classicBaseline=baseline(); classicBaseline.classicMode=1.f;
    const auto day=observedGeneric(modern,classicBaseline); validModernSeed=day;
    check(day.lighting.classicMode==0.f&&day.lighting.preExposure==1.f&&
        day.lighting.lightDirection==std::array<float,3>{{0,.6f,.8f}}&&
        day.lighting.lightDirection!=classicBaseline.lightDirection,
        "modern mode and source-eye direction come from the linked program even when the sky baseline says classic");
    check(day.lighting.sunlight==std::array<float,3>{{.8f,.6f,.4f}}&&day.lighting.ambient==std::array<float,3>{{.2f,.3f,.4f}}&&
        day.lighting.skySunlightScale==1.7f&&day.atmosphere.skyHdrScale==1.2f&&day.atmosphere.waterFogKS==1.5f,
        "modern sun, ambient, atmosphere and water inputs use the same typed actual observations");
    modern.get("sun_up_factor").integer=0; modern.get("moon_dir").value={{-.8f,0,.6f,0}};
    modern.get("moonlight_color").value={{.09f,.04f,.02f,0}};
    modern.get("blue_horizon").value[1]=.7f;
    const auto night=observedGeneric(modern,classicBaseline);
    check(night.lighting.classicMode==0.f&&night.lighting.lightDirection==std::array<float,3>{{-.8f,0,.6f}}&&
        night.lighting.sunlight==std::array<float,3>{{.09f,.04f,.02f}},
        "modern night consumes the actual selected moon rather than the baseline or unselected sun");
    check(day.lighting.sunlight[0]==.8f&&day.atmosphere.blueHorizon[1]==.2f&&night.atmosphere.blueHorizon[1]==.7f,
        "each modern post pass owns its actual light and atmosphere after later source mutations");
    Mock inactive; inactive.get("classic_mode").integer=0; inactive.erase("moon_dir"); inactive.erase("moonlight_color");
    inactive.erase("ambient_color"); inactive.erase("waterFogKS");
    const auto omitted=observedGeneric(inactive,classicBaseline);
    check(omitted.lighting.classicMode==0.f&&omitted.lighting.ambient==classicBaseline.ambient&&
        omitted.atmosphere.waterFogKS==1.f,"modern optimized-out optional fields retain bounded baseline defaults only");
    Mock classic; const auto genericClassic=observedGeneric(classic,day.lighting);
    check(genericClassic.lighting.classicMode==1.f&&genericClassic.valid(),
        "generic mode observation also preserves classic when its supplied baseline is modern");
    ImpostorClassicLightingObservation strictPacket;
    static_cast<ImpostorLightingObservation&>(strictPacket)=day;
    check(!strictPacket.valid()&&static_cast<const ImpostorLightingObservation&>(strictPacket).valid(),
        "classic packet validity remains strict even if a caller explicitly assigns generic modern data");
    Mock strict; strict.get("classic_mode").integer=0;
    rejects(strict,"classic compatibility entry point still refuses modern input and clears previous output");
}
static void modernNegatives()
{
    for(int value:{-1,2,std::numeric_limits<int>::min(),std::numeric_limits<int>::max()}) {
        Mock mode; mode.get("classic_mode").integer=value;
        rejectsGeneric(mode,"generic observation refuses every unsupported integer lighting mode atomically");
    }
    for(float value:{-.1f,.5f,2.f,std::numeric_limits<float>::quiet_NaN()}) {
        auto malformed=validModernSeed; malformed.lighting.classicMode=value;
        check(!malformed.valid(),"owned generic packet accepts exactly modern zero or classic one");
    }
    for(bool night:{false,true}) for(const char* name:night?std::array<const char*,4>{{"classic_mode","sun_up_factor","moon_dir","moonlight_color"}}:
        std::array<const char*,4>{{"classic_mode","sun_up_factor","sun_dir","sunlight_color"}}) {
        Mock missing; missing.get("classic_mode").integer=0; missing.get("sun_up_factor").integer=night?0:1; missing.erase(name);
        rejectsGeneric(missing,"modern selected sun/moon inputs cannot silently fall back to baseline data");
        Mock location; location.get("classic_mode").integer=0; location.get("sun_up_factor").integer=night?0:1;
        location.missingLocation=name; rejectsGeneric(location,"modern active required uniform must have a queryable linked location");
    }
    for(const char* name:{"classic_mode","sun_up_factor","sun_dir","moon_dir","sunlight_color","moonlight_color", "lightnorm", "ambient_color", "blue_density", "cloud_shadow", "haze_density", "density_multiplier", "max_y", "sky_sunlight_scale", "sky_ambient_scale", "blue_horizon", "haze_horizon", "distance_multiplier", "glow", "sun_moon_glow_factor", "sky_hdr_scale", "waterFogColor", "waterFogDensity", "waterFogKS"}) {
        Mock type; type.get("classic_mode").integer=0; auto& wrong=type.get(name); wrong.type=wrong.type==0x1404?0x1406:0x1404;
        rejectsGeneric(type,"modern mode cannot bypass active uniform type validation");
        Mock array; array.get("classic_mode").integer=0; array.get(name).size=2;
        rejectsGeneric(array,"modern mode cannot treat a reflected array as one owned field");
        Mock indexed; indexed.get("classic_mode").integer=0; indexed.get(name).reflectedName=std::string(name)+"[0]";
        rejectsGeneric(indexed,"modern indexed uniform aliases refuse before typed reads");
        check(indexed.floatReads==0,"modern indexed reflection fails before any float buffer can be overwritten");
    }
    for(const char* name:{"sun_dir","sunlight_color","lightnorm","ambient_color","blue_density","cloud_shadow","haze_density",
        "density_multiplier","max_y","sky_sunlight_scale","sky_ambient_scale","blue_horizon","haze_horizon","distance_multiplier",
        "glow","sun_moon_glow_factor","sky_hdr_scale","waterFogColor","waterFogDensity","waterFogKS"}) {
        Mock nonfinite; nonfinite.get("classic_mode").integer=0;
        nonfinite.get(name).value[0]=std::numeric_limits<float>::infinity();
        rejectsGeneric(nonfinite,"modern consumed nonfinite input never publishes a partial lighting observation");
    }
    Mock direction; direction.get("classic_mode").integer=0; direction.get("sun_dir").value={{2,0,0,0}};
    rejectsGeneric(direction,"modern nonunit direction refuses rather than normalizing source shader input");
    Mock sunDomain; sunDomain.get("classic_mode").integer=0; sunDomain.get("sun_up_factor").integer=-1;
    rejectsGeneric(sunDomain,"modern sun-up selection remains exact zero or one");
    for(unsigned stage=1;stage<=6;++stage) {
        Mock error; error.get("classic_mode").integer=0; error.queryError=stage;
        rejectsGeneric(error,"modern query errors atomically clear the previous captured packet");
    }
    Mock current; current.get("classic_mode").integer=0; current.current=124;
    rejectsGeneric(current,"modern observation cannot read a different current program");
    Mock late; late.get("classic_mode").integer=0; late.errorUniform="waterFogDensity";
    rejectsGeneric(late,"modern late fog failure clears all earlier selected light fields");
    Mock missingApi; missingApi.api.glGetUniformfv={};
    rejectsGeneric(missingApi,"generic observation refuses a missing typed read entry point");
    Mock baselineExposure; auto exposed=baseline(); exposed.preExposure=2.f;
    rejectsGeneric(baselineExposure,"generic source input cannot inherit main-frame pre-exposure",exposed);
    Mock noProgram; rejectsGeneric(noProgram,"generic observation requires a nonzero linked source program",baseline(),0);
}
}

int main()
{
    try {
        using namespace impostor_lighting_test; success(); negatives(); modernSuccess(); modernNegatives();
        std::cout<<"[PASS] Impostor actual source lighting CPU="<<checks<<" captured="<<captures
            <<" actualSunMoonSelection=1 offscreenDirection=1 typedActiveUniforms=1 immutablePassPackets=1"
            <<" linkedClassicModernModes=1 classicCompatibilityAdmission=1 modernProbeOwnershipClaim=0"
            <<" devices=0 GLContexts=0 probeImageReadbacks=0 GPUExecutionClaim=0"<<std::endl;
        return 0;
    }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
