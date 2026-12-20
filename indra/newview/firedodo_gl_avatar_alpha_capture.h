// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_alpha_blend_capture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
// Main-view gDeferredAvatarAlphaProgram links alphaV/alphaF with
// IS_AVATAR_SKIN and USE_DIFFUSE_TEX. The supplied weight is one FLOAT,
// despite the linked GLSL vec4 declaration. Its 45 raw eye-space rows are
// not an objectSkin palette. This shader has no tint/cloth/water clipping;
// its shadow varying is eye position plus the actual linked near_clip.
// The collector separately admits viewport/scissor/depth-range/clip state
// and merges captureAlphaBlendAtmosphere before publishing its generation.
template<class Api>
bool captureAvatarAlphaBlendDrawState(Api& api,std::uint32_t program,
    AlphaBlendDrawState& state,GrassDrawMatrices& matrices,
    std::array<float,16>& textureMatrix,std::vector<std::uint32_t>& textures,
    std::vector<std::uint32_t>& samplers,std::string& diagnostic)
{
    state={}; matrices={}; textureMatrix={}; textures.clear(); samplers.clear(); diagnostic.clear();
    if(!program || !api.glGetIntegerv || !api.glGetProgramiv || !api.glGetActiveUniform ||
       !api.glGetAttribLocation || !api.glGetVertexAttribiv || !api.glGetUniformLocation ||
       !api.glGetUniformfv || !api.glGetUniformiv || !api.glGetBooleani_v || !api.glGetError)
        { diagnostic="missing-avatar-alpha-reflection-entry-point"; return false; }
    int current=0; api.glGetIntegerv(0x8b8d,&current);
    if(api.glGetError()!=0 || current<0 || static_cast<std::uint32_t>(current)!=program)
        { diagnostic="avatar-alpha-current-program"; return false; }
    int linked=0,count=0,capacity=0;
    api.glGetProgramiv(program,0x8b82,&linked);
    api.glGetProgramiv(program,0x8b86,&count);
    api.glGetProgramiv(program,0x8b87,&capacity);
    if(api.glGetError()!=0 || !linked || count<=0 || count>16384 || capacity<=0 || capacity>4096)
        { diagnostic="invalid-avatar-alpha-linked-program"; return false; }
    struct RequiredUniform { const char* name; int size; std::uint32_t type; bool found=false; };
    std::array<RequiredUniform,5> required{{
        {"matrixPalette",45,0x8b52,false},{"projection_matrix",1,0x8b5c,false},
        {"texture_matrix0",1,0x8b5c,false},{"minimum_alpha",1,0x1406,false},
        {"diffuseMap",1,0x8b5e,false}}};
    std::vector<char> name(static_cast<std::size_t>(capacity),0);
    for(int at=0;at<count;++at) {
        int length=0,size=0; std::uint32_t type=0;
        api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),capacity,&length,&size,&type,name.data());
        if(api.glGetError()!=0 || length<=0 || length>=capacity)
            { diagnostic="avatar-alpha-active-uniform-query"; return false; }
        std::string observed(name.data(),static_cast<std::size_t>(length));
        if(observed=="matrixPalette[0]") observed="matrixPalette";
        for(auto& expected:required) if(observed==expected.name) {
            if(expected.found || size!=expected.size || type!=expected.type)
                { diagnostic="avatar-alpha-linked-uniform-type-or-size:"+observed; return false; }
            expected.found=true;
        }
    }
    for(const auto& expected:required) if(!expected.found)
        { diagnostic=std::string("missing-avatar-alpha-linked-uniform:")+expected.name; return false; }
    const auto weight=api.glGetAttribLocation(program,"weight");
    const auto clothing=api.glGetAttribLocation(program,"clothing");
    const auto tint=api.glGetAttribLocation(program,"diffuse_color");
    const auto objectWeights=api.glGetAttribLocation(program,"weight4");
    if(api.glGetError()!=0 || weight<0 || clothing>=0 || tint>=0 || objectWeights>=0)
        { diagnostic="avatar-alpha-active-source-attributes"; return false; }
    int enabled=0,size=0,type=0,integer=0,normalized=0;
    const auto weightIndex=static_cast<std::uint32_t>(weight);
    api.glGetVertexAttribiv(weightIndex,0x8622,&enabled);
    api.glGetVertexAttribiv(weightIndex,0x8623,&size);
    api.glGetVertexAttribiv(weightIndex,0x8625,&type);
    api.glGetVertexAttribiv(weightIndex,0x88fd,&integer);
    api.glGetVertexAttribiv(weightIndex,0x886a,&normalized);
    if(api.glGetError()!=0 || enabled!=1 || size!=1 || type!=0x1406 || integer || normalized)
        { diagnostic="avatar-alpha-scalar-float-weight-array"; return false; }
    std::array<unsigned char,4> indexedMask{};
    api.glGetBooleani_v(0x0c23,0,indexedMask.data());
    if(api.glGetError()!=0) { diagnostic="avatar-alpha-indexed-color-mask-query"; return false; }
    std::uint8_t observedMask=0;
    for(unsigned lane=0;lane<4;++lane) if(indexedMask[lane]) observedMask|=static_cast<std::uint8_t>(1u<<lane);

    AlphaBlendDrawState capturedState; GrassDrawMatrices capturedMatrices;
    std::array<float,16> capturedTextureMatrix{};
    std::vector<std::uint32_t> capturedTextures,capturedSamplers;
    std::array<std::array<float,4>,45> palette{};
    for(unsigned row=0;row<45;++row) {
        const auto rowName=std::string("matrixPalette[")+std::to_string(row)+"]";
        const auto location=api.glGetUniformLocation(program,rowName.c_str());
        if(api.glGetError()!=0 || location<0)
            { diagnostic="avatar-alpha-palette-location:"+rowName; return false; }
        // glGetUniformfv reads ONE vec4, not the complete array. Scratch room
        // also keeps mock and driver observations isolated from packet storage.
        std::array<float,16> values{}; api.glGetUniformfv(program,location,values.data());
        if(api.glGetError()!=0)
            { diagnostic="avatar-alpha-palette-query:"+rowName; return false; }
        for(unsigned lane=0;lane<4;++lane) {
            if(!std::isfinite(values[lane]))
                { diagnostic="nonfinite-avatar-alpha-palette:"+rowName; return false; }
            palette[row][lane]=values[lane];
        }
    }
    if(!captureSimpleAlphaBlendDrawState(api,program,false,capturedState,capturedMatrices,
        capturedTextureMatrix,1,capturedTextures,capturedSamplers,diagnostic,false,true)) return false;
    if(api.glGetError()!=0 || capturedState.colorWriteMask!=observedMask)
        { diagnostic="avatar-alpha-state-restore-or-indexed-mask"; return false; }
    if(capturedTextures.size()!=1 || capturedSamplers.size()!=1 || !capturedTextures.front())
        { diagnostic="avatar-alpha-effective-diffuse-image"; return false; }
    capturedState.avatarSkin.enabled=true; capturedState.avatarSkin.palette=std::move(palette);
    if(capturedState.fullbright || capturedState.particle || capturedState.useLitParticles ||
       !capturedMatrices.skin.joints.empty() || !capturedState.valid())
        { diagnostic="unsupported-avatar-alpha-source-policy"; return false; }
    state=std::move(capturedState); matrices=std::move(capturedMatrices);
    textureMatrix=std::move(capturedTextureMatrix);
    textures=std::move(capturedTextures); samplers=std::move(capturedSamplers); return true;
}
}
