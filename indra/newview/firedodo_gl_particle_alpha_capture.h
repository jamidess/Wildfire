// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_alpha_blend_capture.h"

namespace firedodo_native
{
// Capture the stock forward-alpha particle draw while its effective cutoff,
// custom blend, texture animation and hardware light uniforms remain bound.
// Fullbright uses a different linked program with particle/light uniforms
// optimized out; its particle classification comes from the caller's partition.
template<class Api>
bool captureParticleAlphaBlendDrawState(Api& api,std::uint32_t program,bool fullbright,
    AlphaBlendDrawState& state,GrassDrawMatrices& matrices,
    std::array<float,16>& textureMatrix,std::size_t paletteSize,
    std::vector<std::uint32_t>& textures,std::vector<std::uint32_t>& samplers,
    std::string& diagnostic,bool allowRGBOnly=false)
{
    state={}; matrices={}; textureMatrix={}; textures.clear(); samplers.clear(); diagnostic.clear();
    AlphaBlendDrawState capturedState; GrassDrawMatrices capturedMatrices;
    std::array<float,16> capturedAnimation{};
    std::vector<std::uint32_t> capturedTextures,capturedSamplers;
    if(!captureAlphaBlendDrawState(api,program,fullbright,capturedState,capturedMatrices,
        capturedAnimation,paletteSize,capturedTextures,capturedSamplers,diagnostic,false,false,allowRGBOnly)) return false;
    capturedState.particle=true;
    if(!fullbright)
    {
        const auto integerUniform=[&](const char* name,int& value)
        {
            const auto location=api.glGetUniformLocation(program,name);
            if(api.glGetError()!=0)
                { diagnostic=std::string("particle-uniform-location:")+name; return false; }
            if(location<0)
                { diagnostic=std::string("missing-particle-uniform:")+name; return false; }
            api.glGetUniformiv(program,location,&value);
            if(api.glGetError()!=0)
                { diagnostic=std::string("particle-uniform-query:")+name; return false; }
            return true;
        };
        int isParticle=0,useLitParticles=0;
        if(!integerUniform("is_particle",isParticle) ||
            !integerUniform("use_lit_particles",useLitParticles)) return false;
        if(!isParticle) { diagnostic="nonparticle-shader-state"; return false; }
        // The actual GLSL predicates are != 0, rather than equality with one.
        capturedState.useLitParticles=useLitParticles!=0;
        if(!captureAlphaBlendLights(api,program,capturedState.localLights,diagnostic,"particle")) return false;
        // Ordinary local lights still contribute when use_lit_particles is zero.
        capturedState.hasLocalLights=true;
    }
    if(!capturedState.valid()) { diagnostic="unsupported-particle-alpha-state"; return false; }
    state=std::move(capturedState); matrices=std::move(capturedMatrices);
    textureMatrix=std::move(capturedAnimation);
    textures=std::move(capturedTextures); samplers=std::move(capturedSamplers);
    return true;
}
}
