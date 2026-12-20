// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include "firedodo_native_tree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace firedodo_native
{
// Observe the effective, nonindexed deferred bumpV/F draw before the UV matrix
// is reset. The ordinary source PSO is fixed BACK/CCW, depth LEQUAL with writes,
// blending off and RGBA MRT writes. The caller owns ordered source geometry,
// the actual linked skin palette and selected texture/swizzle/sampler readback.
// No GL program, texture, sampler or source buffer is bound or modified here.
template<class Api>
bool captureBumpDrawState(Api& api,std::uint32_t program,GrassDrawMatrices& matrices,
    std::array<float,16>& textureMatrix,float& minimumAlpha,
    std::array<std::uint32_t,2>& textures,std::array<std::uint32_t,2>& samplers,
    std::string& diagnostic,bool skinned=false)
{
    matrices={}; textureMatrix={}; minimumAlpha=0; textures={}; samplers={}; diagnostic.clear();
    if(!program) { diagnostic="missing-bump-program"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glGetIntegerv || !api.glGetBooleanv || !api.glGetBooleani_v ||
       !api.glIsEnabled || !api.glIsEnabledi ||
       !api.glActiveTexture || !api.glGetError)
        { diagnostic="missing-bump-state-entry-point"; return false; }
    const auto integer=[&](std::uint32_t name)
        { int value=0; api.glGetIntegerv(name,&value); return value; };
    const auto current=integer(0x8b8d); // GL_CURRENT_PROGRAM
    if(api.glGetError()!=0 || current<0 || static_cast<std::uint32_t>(current)!=program)
        { diagnostic="bump-current-program"; return false; }
    const auto uniform=[&](const char* name,float* values,std::size_t count,bool required=true)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-location-query:")+name; return false; }
        if(location<0) { if(required) diagnostic=std::string("missing-uniform:")+name; return !required; }
        std::array<float,16> observed{};
        api.glGetUniformfv(program,location,observed.data());
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-query:")+name; return false; }
        for(std::size_t at=0;at<count;++at) if(!std::isfinite(observed[at]))
            { diagnostic=std::string("nonfinite-uniform:")+name; return false; }
        std::copy_n(observed.begin(),count,values); return true;
    };
    std::array<float,16> clip{},modelView{},animation{};
    std::array<float,9> normal{{1,0,0,0,1,0,0,0,1}};
    float alpha=0,mirror=0;
    if(!uniform(skinned?"projection_matrix":"modelview_projection_matrix",clip.data(),16) ||
       !uniform("modelview_matrix",modelView.data(),16) ||
       !uniform("texture_matrix0",animation.data(),16) ||
       (!skinned && !uniform("normal_matrix",normal.data(),9)) ||
       !uniform("minimum_alpha",&alpha,1) || !uniform("mirror_flag",&mirror,1,false)) return false;
    if(alpha<0 || alpha>1) { diagnostic="unsupported-bump-minimum-alpha"; return false; }
    if(mirror>0) { diagnostic="unsupported-bump-mirror-clip"; return false; }
    GrassDrawMatrices candidate;
    candidate.modelViewProjection=treeClipFromOpenGL(clip);
    candidate.modelView=treeMatrixFromOpenGL(modelView);
    candidate.normalTransform=treeNormalFromOpenGL(normal);
    const auto capturedAnimation=treeMatrixFromOpenGL(animation);
    if(!candidate.valid()) { diagnostic="nonfinite-bump-matrices"; return false; }
    for(float value:capturedAnimation) if(!std::isfinite(value))
        { diagnostic="nonfinite-bump-animation"; return false; }

    const bool depth=api.glIsEnabled(0xb71)!=0,blend=api.glIsEnabled(0xbe2)!=0;
    const bool cull=api.glIsEnabled(0xb44)!=0,stencil=api.glIsEnabled(0xb90)!=0;
    const bool offset=api.glIsEnabled(0x8037)!=0,scissor=api.glIsEnabled(0xc11)!=0;
    const auto depthFunction=integer(0xb74),cullFace=integer(0xb45),frontFace=integer(0xb46);
    unsigned char depthWrite=0; api.glGetBooleanv(0xb72,&depthWrite);
    std::array<unsigned char,4> mask{}; api.glGetBooleanv(0xc23,mask.data());
    bool indexedMrt=false;
    for(unsigned target=0;target<4;++target)
    {
        std::array<unsigned char,4> targetMask{};
        api.glGetBooleani_v(0xc23,target,targetMask.data());
        indexedMrt=indexedMrt || api.glIsEnabledi(0xbe2,target)!=0 ||
            std::any_of(targetMask.begin(),targetMask.end(),[](unsigned char value) { return !value; });
    }
    int polygon[2]={}; api.glGetIntegerv(0xb40,polygon); const auto profile=integer(0x9126);
    if(profile&1) polygon[1]=polygon[0]; // A core GL context returns one shared mode.
    bool clipped=false;
    if(scissor)
    {
        std::array<int,4> viewport{},box{};
        api.glGetIntegerv(0xba2,viewport.data()); api.glGetIntegerv(0xc10,box.data());
        clipped=viewport[2]<=0 || viewport[3]<=0 || box[2]<0 || box[3]<0 ||
            std::int64_t(box[0])>viewport[0] || std::int64_t(box[1])>viewport[1] ||
            std::int64_t(box[0])+box[2]<std::int64_t(viewport[0])+viewport[2] ||
            std::int64_t(box[1])+box[3]<std::int64_t(viewport[1])+viewport[3];
    }
    if(api.glGetError()!=0) { diagnostic="bump-raster-query"; return false; }
    if(indexedMrt) { diagnostic="unsupported-bump-indexed-mrt-state"; return false; }
    if(!depth || !depthWrite || depthFunction!=0x0203 || blend || !cull || cullFace!=0x0405 || frontFace!=0x0901 ||
       std::any_of(mask.begin(),mask.end(),[](unsigned char value) { return !value; }))
        { diagnostic="unsupported-bump-fixed-raster"; return false; }
    if(stencil) { diagnostic="unsupported-bump-stencil"; return false; }
    if(offset) { diagnostic="unsupported-bump-polygon-offset"; return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02) { diagnostic="unsupported-bump-polygon-mode"; return false; }
    if(clipped) { diagnostic="unsupported-bump-scissor"; return false; }

    constexpr std::uint32_t texture0=0x84c0;
    const auto original=integer(0x84e0),maxUnits=integer(0x8b4d);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
       static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
        { diagnostic="bump-texture-unit-query"; return false; }
    struct RestoreActive
    {
        Api& api; std::uint32_t original; bool restored=false;
        ~RestoreActive() { if(!restored) api.glActiveTexture(original); }
        void restore() { api.glActiveTexture(original); restored=true; }
    } restore{api,static_cast<std::uint32_t>(original)};
    std::array<std::uint32_t,2> capturedTextures{},capturedSamplers{};
    const std::array<const char*,2> names{{"diffuseMap","bumpMap"}};
    for(unsigned role=0;role<2;++role)
    {
        const auto location=api.glGetUniformLocation(program,names[role]);
        int unit=-1; if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(api.glGetError()!=0 || location<0 || unit<0 || unit>=maxUnits)
            { diagnostic=std::string("bump-sampler-unit:")+names[role]; return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        const auto texture=integer(0x8069),sampler=integer(0x8919);
        // Both nonindexed samplers are selected by every source fragment.
        // An unbound image needs a separate incomplete-texture semantic stage;
        // never invent a flat normal or skip a draw based on its bump code.
        if(api.glGetError()!=0 || texture<=0 || sampler<0)
            { diagnostic=std::string("effective-bump-texture-binding:")+names[role]; return false; }
        capturedTextures[role]=static_cast<std::uint32_t>(texture);
        capturedSamplers[role]=static_cast<std::uint32_t>(sampler);
    }
    restore.restore();
    if(api.glGetError()!=0) { diagnostic="bump-active-unit-restore"; return false; }
    matrices=std::move(candidate); textureMatrix=capturedAnimation; minimumAlpha=alpha;
    textures=capturedTextures; samplers=capturedSamplers; return true;
}
}
