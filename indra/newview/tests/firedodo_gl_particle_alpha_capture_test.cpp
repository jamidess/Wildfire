// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

static void require(bool ok,const std::string& message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_alpha_blend_capture_test.h"
#include "../firedodo_gl_particle_alpha_capture.h"

int main()
{
    using namespace firedodo_native;
    using firedodo_alpha_capture_test::State;
    using firedodo_alpha_capture_test::Api;
    State source; Api api(source); AlphaBlendDrawState state; GrassDrawMatrices pose;
    std::array<float,16> animation{}; std::vector<std::uint32_t> textures,samplers;
    std::string diagnostic,failedLocation,failedIntegerUniform;
    unsigned particleQueries=0,lightQueries=0,slotZeroQueries=0;
    const auto originalLocation=api.glGetUniformLocation;
    api.glGetUniformLocation=[&](std::uint32_t program,const char* name)
    {
        const std::string field(name);
        if(field=="is_particle" || field=="use_lit_particles") ++particleQueries;
        if(field.rfind("light_",0)==0) { ++lightQueries; if(field.find("[0]")!=std::string::npos) ++slotZeroQueries; }
        const auto location=originalLocation(program,name);
        if(field==failedLocation) source.error=0x502;
        return location;
    };
    const auto originalInteger=api.glGetUniformiv;
    api.glGetUniformiv=[&](std::uint32_t program,int location,int* value)
    {
        originalInteger(program,location,value);
        if(source.locations.at(location)==failedIntegerUniform) source.error=0x502;
    };
    AlphaBlendLights expected;
    const auto reset=[&](int isParticle=1,int useLit=1)
    {
        source=State(); source.enabled[0xb44]=false;
        source.add("is_particle",{},isParticle); source.add("use_lit_particles",{},useLit);
        expected={}; failedLocation.clear(); failedIntegerUniform.clear();
        particleQueries=0; lightQueries=0; slotZeroQueries=0;
        for(unsigned i=1;i<8;++i)
        {
            expected.position[i]={{float(i),float(i)+.1f,float(i)+.2f,1}};
            expected.direction[i]={{.1f,float(i)*.02f,-.3f,0}};
            expected.attenuation[i]={{float(i)+.3f,.8f,1,0}};
            expected.diffuse[i]={{.2f,float(i)*.03f,.4f,0}};
            const auto name=[&](const char* field){return std::string(field)+"["+std::to_string(i)+"]";};
            source.add(name("light_position"),{expected.position[i].begin(),expected.position[i].end()});
            source.add(name("light_direction"),{expected.direction[i].begin(),expected.direction[i].begin()+3});
            source.add(name("light_attenuation"),{expected.attenuation[i].begin(),expected.attenuation[i].end()});
            source.add(name("light_diffuse"),{expected.diffuse[i].begin(),expected.diffuse[i].begin()+3});
        }
    };
    const int active=source.active;
    const auto capture=[&](bool fullbright=false,std::size_t count=2,bool allowRGBOnly=false)
    {
        return captureParticleAlphaBlendDrawState(api,97,fullbright,state,pose,animation,
            count,textures,samplers,diagnostic,allowRGBOnly);
    };
    const auto empty=[&]()
    {
        return !state.particle && !state.hasLocalLights && !state.useLitParticles &&
            textures.empty() && samplers.empty() && animation==std::array<float,16>{} && source.active==active;
    };
    reset(); source.poisonCorePolygonTail=true;
    require(capture() && state.particle && state.useLitParticles && state.hasLocalLights &&
        state.localLights.position==expected.position && state.localLights.direction==expected.direction &&
        state.localLights.attenuation==expected.attenuation && state.localLights.diffuse==expected.diffuse &&
        particleQueries==2 && lightQueries==28 && slotZeroQueries==0,
        "lit particle captures actual integer flags and all seven vec3/vec4 light fields with zero padding");
    require(textures==std::vector<std::uint32_t>{301,911} && samplers==std::vector<std::uint32_t>{17,29} &&
        source.active==active && state.cullMode==AlphaBlendCullMode::None && !state.depthWrite &&
        state.minimumAlpha==.004f && state.waterSign==-1 &&
        animation==std::array<float,16>{{1,0,0,.75f,0,1,0,-.25f,0,0,1,0,0,0,0,1}},
        "particle keeps actual core sampler bindings, animation, cutoff and double-sided post-water state");
    const auto capturedLights=state.localLights;
    source.uniforms["light_position[7]"].values[0]=99;
    require(state.localLights.position==capturedLights.position,"captured particle lights own caller values");
    reset(-7,-3);
    require(capture() && state.particle && state.useLitParticles,
        "particle integer predicates match stock GLSL nonzero semantics including negative integers");
    reset(1,0); source.depthWrite=true; source.uniforms["minimum_alpha"].values[0]=0;
    source.integers[0x80c9]=1; source.integers[0x80c8]=1; source.integers[0x80ca]=1;
    source.uniforms["waterSign"].values[0]=1;
    require(capture() && !state.useLitParticles && state.hasLocalLights && state.depthWrite &&
        state.minimumAlpha==0 && state.blendSource==1 && state.blendDestination==1 &&
        state.alphaBlendSource==0 && state.alphaBlendDestination==1 && state.waterSign==1 &&
        state.localLights.diffuse==expected.diffuse,
        "unlit particle retains ordinary local lights and actual custom additive blend/cutoff-zero pre-water state");
    reset(); source.uniforms.erase("light_direction[4]"); source.uniforms.erase("light_position[5]");
    require(capture() && state.localLights.direction[4]==std::array<float,4>{} &&
        state.localLights.position[5]==std::array<float,4>{} && state.localLights.diffuse==expected.diffuse,
        "inactive linked light fields remain zero without fabricating uniforms");
    reset(); source.uniforms.erase("normal_matrix"); source.uniforms.erase("is_particle");
    source.uniforms.erase("use_lit_particles");
    require(capture(true) && state.particle && state.fullbright && !state.useLitParticles &&
        !state.hasLocalLights && source.normalQueries==0 && particleQueries==0 && lightQueries==0,
        "fullbright particle never queries optimized-out normal, particle flags or local lights");
    reset(); source.add("diffuseMap",{},11);
    require(capture(true,1) && textures==std::vector<std::uint32_t>{911} && source.active==active,
        "nonindexed fullbright particle captures actual diffuseMap unit");
    reset(); source.uniforms.erase("normal_matrix");
    require(!capture() && diagnostic=="missing-uniform:normal_matrix" && empty(),
        "static SIMPLE particles still require actual normal matrix");
    reset(0,1);
    require(!capture() && diagnostic=="nonparticle-shader-state" && empty(),
        "SIMPLE partition classification cannot replace actual is_particle shader state");
    reset(); source.uniforms.erase("is_particle");
    require(!capture() && diagnostic=="missing-particle-uniform:is_particle" && empty(),
        "missing SIMPLE particle integer flag rejects atomic candidate");
    reset(); source.uniforms.erase("use_lit_particles");
    require(!capture() && diagnostic=="missing-particle-uniform:use_lit_particles" && empty(),
        "missing SIMPLE lit-particle flag rejects atomic candidate");
    reset(); failedLocation="use_lit_particles";
    require(!capture() && diagnostic=="particle-uniform-location:use_lit_particles" && empty(),
        "particle uniform location query GL error rejects atomic candidate");
    reset(); failedIntegerUniform="is_particle";
    require(!capture() && diagnostic=="particle-uniform-query:is_particle" && empty(),
        "particle integer query GL error rejects atomic candidate");
    reset(); failedIntegerUniform="use_lit_particles";
    require(!capture() && diagnostic=="particle-uniform-query:use_lit_particles" && empty(),
        "late lit-particle integer query GL error preserves active texture and empties outputs");
    reset(); failedLocation="light_diffuse[7]";
    require(!capture() && diagnostic=="particle-light-location:light_diffuse[7]" && empty(),
        "late particle light location error rejects entire candidate");
    reset(); source.failedUniform="light_diffuse[7]";
    require(!capture() && diagnostic=="particle-light-query:light_diffuse[7]" && empty(),
        "late particle light read error rejects entire candidate");
    reset(); source.uniforms["light_diffuse[7]"].values[2]=std::numeric_limits<float>::infinity();
    require(!capture() && diagnostic=="nonfinite-particle-light:light_diffuse[7]" && empty(),
        "nonfinite last particle light component cannot partly publish state");
    reset(); source.uniforms["tex1"].unit=source.maxUnits;
    require(!capture() && diagnostic=="sampler-unit:tex1" && empty() && particleQueries==0,
        "late base texture capture failure restores active texture before particle fields are read");
    reset(); source.uniforms["minimum_alpha"].values[0]=std::numeric_limits<float>::quiet_NaN();
    require(!capture() && diagnostic=="unsupported-alpha-blend-state" && empty(),
        "nonfinite effective particle cutoff is rejected without fallback value");
    reset(); source.colorMaskAlpha=false;
    require(!captureParticleAlphaBlendDrawState(api,97,false,state,pose,animation,2,textures,samplers,diagnostic) &&
        diagnostic=="unsupported-color-mask:1110" && empty(),
        "particle default source API still rejects RGB7 without explicit world opt-in");
    const auto originalBoolean=api.glGetBooleanv; unsigned observedMask=15;
    api.glGetBooleanv=[&](std::uint32_t name,unsigned char* output) {
        if(name==0xc23) for(unsigned channel=0;channel<4;++channel)
            output[channel]=static_cast<unsigned char>((observedMask>>channel)&1u);
        else originalBoolean(name,output);
    };
    for(bool fullbright:{false,true}) for(bool allowRGBOnly:{false,true}) for(unsigned mask=0;mask<16;++mask)
    {
        reset(); observedMask=mask;
        const bool expectedMask=mask==15 || (allowRGBOnly && mask==7);
        const bool captured=capture(fullbright,2,allowRGBOnly);
        require(captured==expectedMask && source.active==active,
            "particle and fullbright-particle world opt-in admits exactly RGB7 or RGBA15");
        if(captured) require(static_cast<unsigned>(state.colorWriteMask)==mask && diagnostic.empty() &&
            state.particle && state.fullbright==fullbright,
            "particle capture owns the actual mask without changing family classification");
        else require(diagnostic.find("unsupported-color-mask:")==0 && empty(),
            "particle opt-in does not admit any missing RGB channel and failures stay atomic");
    }
    api.glGetBooleanv=originalBoolean;
    std::cout<<"[PASS] Particle capture: actual integer flags, seven owned local lights, vec3 padding, inactive fields, animated indexed/nonindexed units, fullbright optimization, core polygon mode, custom cutoff/blend/depth, atomic GL/nonfinite failures and active-unit restoration"<<std::endl;
}
