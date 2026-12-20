// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_directional_shadow_capture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
// The completed stock system-avatar shadow draw uses one scalar FLOAT weight
// and 45 raw vec4 banks, already mapping authored positions into light eye
// space. Neither objectSkin110 nor a CPU pose reconstruction is equivalent.
// Reflection bounds every uniform read before the effective raster/sampler
// observation. All published values belong to this one draw and map.
template<class Api>
bool captureAvatarShadowDrawState(Api& api,std::uint32_t program,
    DirectionalShadowMask mask,DirectionalShadowDrawState& state,
    GrassDrawMatrices& matrices,DirectionalShadowAvatarPose& pose,
    std::array<float,16>& animation,std::vector<std::uint32_t>& textures,
    std::vector<std::uint32_t>& samplers,std::string& diagnostic,float depthUnit=0,
    bool hasClipControl=false,bool hasOffsetClamp=false,Extent expectedExtent={})
{
    state={}; matrices={}; pose={};
    animation={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    textures.clear(); samplers.clear(); diagnostic.clear();
    if(mask!=DirectionalShadowMask::Opaque && mask!=DirectionalShadowMask::AvatarBlend &&
       mask!=DirectionalShadowMask::AvatarMask)
        { diagnostic="unsupported-avatar-shadow-permutation"; return false; }
    if(!program || !api.glGetIntegerv || !api.glGetProgramiv || !api.glGetActiveUniform ||
       !api.glGetAttribLocation || !api.glGetVertexAttribiv || !api.glGetUniformLocation ||
       !api.glGetUniformfv || !api.glGetError)
        { diagnostic="missing-avatar-shadow-reflection-entry-point"; return false; }
    try
    {
        int current=0; api.glGetIntegerv(0x8b8d,&current); // GL_CURRENT_PROGRAM
        if(api.glGetError()!=0 || current<0 || static_cast<std::uint32_t>(current)!=program)
            { diagnostic="avatar-shadow-current-program"; return false; }
        int linked=0,count=0,capacity=0;
        api.glGetProgramiv(program,0x8b82,&linked);
        api.glGetProgramiv(program,0x8b86,&count);
        api.glGetProgramiv(program,0x8b87,&capacity);
        if(api.glGetError()!=0 || !linked || count<=0 || count>16384 || capacity<=0 || capacity>4096)
            { diagnostic="invalid-avatar-shadow-linked-program"; return false; }
        const bool alpha=mask!=DirectionalShadowMask::Opaque;
        struct Uniform { const char* name; int size; std::uint32_t type; bool required,found=false; };
        std::array<Uniform,7> required{{
            {"matrixPalette",45,0x8b52,true,false}, {"projection_matrix",1,0x8b5c,true,false},
            {"texture_matrix0",1,0x8b5c,alpha,false}, {"minimum_alpha",1,0x1406,alpha,false},
            {"shadow_target_width",1,0x1406,alpha,false}, {"diffuseMap",1,0x8b5e,alpha,false},
            {"color",1,0x8b52,mask==DirectionalShadowMask::AvatarBlend,false}}};
        std::vector<char> name(static_cast<std::size_t>(capacity),0);
        for(int at=0;at<count;++at)
        {
            int length=0,size=0; std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),capacity,
                &length,&size,&type,name.data());
            if(api.glGetError()!=0 || length<=0 || length>=capacity)
                { diagnostic="avatar-shadow-active-uniform-query"; return false; }
            std::string observed(name.data(),static_cast<std::size_t>(length));
            if(observed=="matrixPalette[0]") observed="matrixPalette";
            for(auto& expected:required) if(observed==expected.name)
            {
                if(expected.found || size!=expected.size || type!=expected.type)
                    { diagnostic="avatar-shadow-linked-uniform-type-or-size:"+observed; return false; }
                expected.found=true;
            }
        }
        for(const auto& expected:required) if(expected.required && !expected.found)
            { diagnostic=std::string("missing-avatar-shadow-linked-uniform:")+expected.name; return false; }
        const auto weight=api.glGetAttribLocation(program,"weight");
        const auto clothing=api.glGetAttribLocation(program,"clothing");
        const auto objectWeights=api.glGetAttribLocation(program,"weight4");
        const auto tint=api.glGetAttribLocation(program,"diffuse_color");
        if(api.glGetError()!=0 || weight<0 || clothing>=0 || objectWeights>=0 || tint>=0)
            { diagnostic="avatar-shadow-active-source-attributes"; return false; }
        int enabled=0,size=0,type=0,integer=0,normalized=0;
        const auto index=static_cast<std::uint32_t>(weight);
        api.glGetVertexAttribiv(index,0x8622,&enabled);
        api.glGetVertexAttribiv(index,0x8623,&size);
        api.glGetVertexAttribiv(index,0x8625,&type);
        api.glGetVertexAttribiv(index,0x88fd,&integer);
        api.glGetVertexAttribiv(index,0x886a,&normalized);
        if(api.glGetError()!=0 || enabled!=1 || size!=1 || type!=0x1406 || integer || normalized)
            { diagnostic="avatar-shadow-scalar-float-weight-array"; return false; }
        DirectionalShadowAvatarPose capturedPose; capturedPose.enabled=true;
        for(unsigned row=0;row<45;++row)
        {
            const auto entry=std::string("matrixPalette[")+std::to_string(row)+"]";
            const auto location=api.glGetUniformLocation(program,entry.c_str());
            if(api.glGetError()!=0 || location<0)
                { diagnostic="avatar-shadow-palette-location:"+entry; return false; }
            // One query returns one vec4. Do not depend on contiguous uniform
            // locations or interpret the raw banks as mat3x4 object joints.
            std::array<float,16> observed{}; api.glGetUniformfv(program,location,observed.data());
            if(api.glGetError()!=0)
                { diagnostic="avatar-shadow-palette-query:"+entry; return false; }
            for(unsigned lane=0;lane<4;++lane)
            {
                if(!std::isfinite(observed[lane]))
                    { diagnostic="nonfinite-avatar-shadow-palette:"+entry; return false; }
                capturedPose.palette[row][lane]=observed[lane];
            }
        }
        DirectionalShadowDrawState capturedState; GrassDrawMatrices capturedMatrices;
        std::array<float,16> capturedAnimation{};
        std::vector<std::uint32_t> capturedTextures,capturedSamplers;
        if(!captureDirectionalShadowDrawState(api,program,mask,false,1,capturedState,capturedMatrices,
            capturedAnimation,capturedTextures,capturedSamplers,diagnostic,depthUnit,hasClipControl,
            hasOffsetClamp,expectedExtent,true)) return false;
        if(api.glGetError()!=0)
            { diagnostic="avatar-shadow-effective-state-or-texture-unit-restore"; return false; }
        if(!capturedPose.valid() || !capturedMatrices.skin.joints.empty() ||
           (alpha && (capturedTextures.size()!=1 || capturedSamplers.size()!=1 || !capturedTextures.front())))
            { diagnostic="unsupported-avatar-shadow-source-policy"; return false; }
        state=std::move(capturedState); matrices=std::move(capturedMatrices);
        pose=std::move(capturedPose); animation=std::move(capturedAnimation);
        textures=std::move(capturedTextures); samplers=std::move(capturedSamplers); return true;
    }
    catch(...)
        { diagnostic="avatar-shadow-capture-allocation"; return false; }
}
}
