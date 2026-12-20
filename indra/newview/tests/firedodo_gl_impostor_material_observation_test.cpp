// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable CPU mocks only. The helper intentionally needs no GL/Windows API.
#include "../firedodo_gl_impostor_material_observation.h"
#include <array>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
#include <vector>

namespace observation_test
{
using namespace firedodo_native;
namespace detail=impostor_material_observation_detail;
static unsigned checks=0;
static void check(bool value,const char* label)
{ ++checks; if(!value) throw std::runtime_error(label); }
struct Observation { std::uint32_t dither=0,framebufferSrgb=0; };
struct State
{
    std::uint32_t program=41,framebuffer=51,textureUnit=0x84c3,texture=61,sampler=71;
    std::array<std::uint32_t,4> viewport{{3,4,512,512}};
    std::array<bool,4> mask{{true,false,true,false}};
    std::map<std::uint32_t,std::uint32_t> capabilities{{detail::ditherCapability,1},
        {detail::framebufferSrgbCapability,0},{0x0b71,1},{0x0be2,0}};
    bool operator==(const State& other) const {
        return program==other.program&&framebuffer==other.framebuffer&&textureUnit==other.textureUnit&&
            texture==other.texture&&sampler==other.sampler&&viewport==other.viewport&&mask==other.mask&&
            capabilities==other.capabilities;
    }
};
struct Mock
{
    State state;
    std::uint32_t error=0,failCapability=0,throwCapability=0;
    bool throwError=false;
    unsigned errorReads=0;
    std::vector<std::uint32_t> queries;
    std::function<std::uint32_t(std::uint32_t)> glIsEnabled;
    std::function<std::uint32_t()> glGetError;
    Mock() {
        glIsEnabled=[this](std::uint32_t capability) {
            queries.push_back(capability);
            const auto found=state.capabilities.find(capability);
            if(found==state.capabilities.end()) { error=0x500; return std::uint32_t(0); }
            if(capability==failCapability) error=0x502;
            if(capability==throwCapability) throw std::runtime_error("injected optional adapter failure");
            return found->second;
        };
        glGetError=[this] {
            ++errorReads;
            if(throwError) throw std::runtime_error("injected optional error adapter failure");
            const auto result=error; error=0; return result;
        };
    }
};
static Observation capture(Mock& api,AvatarDrawScope scope=AvatarDrawScope::ImpostorGeneration,
    std::uint64_t source=81,std::uint64_t current=81,bool clean=true)
{ return captureImpostorMaterialRasterObservation<Mock,Observation>(api,scope,source,current,clean); }
static bool unknown(const Observation& result) { return !result.dither&&!result.framebufferSrgb; }
static void cpu()
{
    for(std::uint32_t dither=0;dither<2;++dither) for(std::uint32_t srgb=0;srgb<2;++srgb) {
        Mock api; api.state.capabilities[detail::ditherCapability]=dither;
        api.state.capabilities[detail::framebufferSrgbCapability]=srgb; const auto original=api.state;
        const auto result=capture(api);
        check(result.dither==dither+1&&result.framebufferSrgb==srgb+1,
            "enabled/disabled states remain distinct from unknown for both independent queries");
        check(api.queries==std::vector<std::uint32_t>({detail::ditherCapability,detail::framebufferSrgbCapability})&&
            api.errorReads==2&&!api.error,"only two known optional capabilities and their own errors are queried");
        check(api.state==original,"all enabled, material, binding, program, viewport and mask state remains unchanged");
    }
    for(unsigned gate=0;gate<8;++gate) {
        Mock api; api.error=0x501; const auto original=api.state;
        AvatarDrawScope scope=AvatarDrawScope::ImpostorGeneration;
        std::uint64_t source=81,current=81; bool clean=true;
        if(gate==0) scope=AvatarDrawScope::MainOpaque;
        else if(gate==1) scope=static_cast<AvatarDrawScope>(42);
        else if(gate==2) source=0;
        else if(gate==3) current=0;
        else if(gate==4) current=80;
        else if(gate==5) current=82;
        else if(gate==6) clean=false;
        else source=current=0;
        check(unknown(capture(api,scope,source,current,clean))&&api.queries.empty()&&!api.errorReads&&api.error==0x501,
            "main, invalid scope, missing/stale/future frame and unknown cleanliness preserve unrelated error without queries");
        check(api.state==original,"out-of-scope optional observations never mutate any API state");
    }
    for(unsigned missing=0;missing<3;++missing) {
        Mock api; api.error=0x501; const auto original=api.state;
        if(missing!=1) api.glIsEnabled={}; if(missing!=0) api.glGetError={};
        check(unknown(capture(api))&&api.queries.empty()&&!api.errorReads&&api.error==0x501&&api.state==original,
            "missing optional entry points keep both states unknown without consuming another error");
    }
    for(std::uint32_t capability:{detail::ditherCapability,detail::framebufferSrgbCapability}) {
        Mock api; api.failCapability=capability; const auto original=api.state;
        const auto result=capture(api);
        check(capability==detail::ditherCapability?(result.dither==0&&result.framebufferSrgb==1):
            (result.dither==2&&result.framebufferSrgb==0),"one failed optional query retains the independently successful other observation");
        check(api.queries.size()==2&&api.errorReads==2&&!api.error&&api.state==original,
            "each optional query consumes its own error once, never changes rendering state or rejects the source");
        for(std::uint32_t value:{2u,255u,0xffffffffu}) {
            Mock invalid; invalid.state.capabilities[capability]=value; const auto before=invalid.state;
            const auto observed=capture(invalid);
            check((capability==detail::ditherCapability?!observed.dither:!observed.framebufferSrgb)&&
                invalid.state==before&&!invalid.error,"invalid GLboolean cannot be silently promoted to enabled or repaired");
        }
    }
    for(std::uint32_t capability:{detail::ditherCapability,detail::framebufferSrgbCapability}) {
        Mock api; api.throwCapability=capability; const auto original=api.state;
        const auto result=capture(api);
        check((capability==detail::ditherCapability?unknown(result):(result.dither==2&&!result.framebufferSrgb))&&
            api.errorReads==(capability==detail::ditherCapability?1u:2u)&&api.state==original,
            "optional adapter exception stops later reads without escaping or mutating admitted source state");
    }
    Mock errorAdapter; errorAdapter.throwError=true; const auto errorState=errorAdapter.state;
    check(unknown(capture(errorAdapter))&&errorAdapter.queries.size()==1&&errorAdapter.errorReads==1&&
        errorAdapter.state==errorState,"failure to establish postquery cleanliness prevents a second optional query");
    Mock fresh;
    const auto first=capture(fresh); fresh.state.capabilities[detail::ditherCapability]=0;
    const auto second=capture(fresh,AvatarDrawScope::ImpostorGeneration,82,82);
    check(first.dither==2&&second.dither==1&&fresh.queries.size()==4&&fresh.errorReads==4,
        "each current-frame draw receives a fresh independent observation rather than a cached prior-frame value");
    const auto calls=fresh.queries.size();
    check(unknown(capture(fresh,AvatarDrawScope::ImpostorGeneration,81,82))&&fresh.queries.size()==calls,
        "a subsequent stale frame returns a new unknown row without reusing previous states");
    std::cout<<"[PASS] GL impostor material observation CPU="<<checks<<" GLContexts=0 devices=0 stateMutations=0\n";
}
}
int main()
{
    try { observation_test::cpu(); return 0; }
    catch(const std::exception& error) { std::cerr<<"[FAIL] "<<error.what()<<'\n'; return 1; }
}
