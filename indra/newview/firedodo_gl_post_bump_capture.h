// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_post_bump.h"
#include "firedodo_native_tree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace firedodo_native
{
// Observe the actual nonindexed objects/bumpV/F draw before its UV matrix is
// reset. The caller owns both selected images and the linked skin palette.
// Fixed-depth polygon-offset units must be measured from an isolated D24 probe;
// never infer a D32 integer bias from GL's implementation-dependent units.
template<class Api>
bool capturePostBumpDrawState(Api& api,std::uint32_t program,PostBumpDrawState& state,
    GrassDrawMatrices& matrices,std::array<float,16>& textureMatrix,
    std::array<std::uint32_t,2>& textures,std::array<std::uint32_t,2>& samplers,
    std::string& diagnostic,bool skinned=false,float depthUnit=0,
    bool hasClipControl=false,bool hasOffsetClamp=false)
{
    state={}; matrices={}; textureMatrix={}; textures={}; samplers={}; diagnostic.clear();
    if(!program) { diagnostic="missing-post-bump-program"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glGetIntegerv || !api.glGetIntegeri_v || !api.glGetFloatv || !api.glGetDoublev ||
       !api.glGetBooleanv || !api.glGetBooleani_v || !api.glGetFramebufferAttachmentParameteriv ||
       !api.glIsEnabled || !api.glIsEnabledi || !api.glActiveTexture || !api.glGetError)
        { diagnostic="missing-post-bump-state-entry-point"; return false; }
    const auto integer=[&](std::uint32_t name)
        { int value=0; api.glGetIntegerv(name,&value); return value; };
    const auto indexed=[&](std::uint32_t name)
        { int value=0; api.glGetIntegeri_v(name,0,&value); return value; };
    const auto current=integer(0x8b8d);
    if(api.glGetError()!=0 || current<0 || static_cast<std::uint32_t>(current)!=program)
        { diagnostic="post-bump-current-program"; return false; }
    const auto uniform=[&](const char* name,float* values,std::size_t count,bool required=true)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-location-query:")+name; return false; }
        if(location<0) { if(required) diagnostic=std::string("missing-uniform:")+name; return !required; }
        std::array<float,16> observed{}; api.glGetUniformfv(program,location,observed.data());
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-query:")+name; return false; }
        for(std::size_t at=0;at<count;++at) if(!std::isfinite(observed[at]))
            { diagnostic=std::string("nonfinite-uniform:")+name; return false; }
        std::copy_n(observed.begin(),count,values); return true;
    };
    std::array<float,16> clip{},modelView{},animation{};
    float mirror=0;
    if(!uniform(skinned?"projection_matrix":"modelview_projection_matrix",clip.data(),16) ||
       !uniform("modelview_matrix",modelView.data(),16) ||
       !uniform("texture_matrix0",animation.data(),16) ||
       !uniform("mirror_flag",&mirror,1,false)) return false;
    if(mirror>0) { diagnostic="unsupported-post-bump-mirror-clip"; return false; }
    GrassDrawMatrices transform;
    transform.modelViewProjection=treeClipFromOpenGL(clip);
    transform.modelView=treeMatrixFromOpenGL(modelView);
    transform.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    const auto capturedAnimation=treeMatrixFromOpenGL(animation);
    if(!transform.valid()) { diagnostic="nonfinite-post-bump-matrices"; return false; }
    for(float value:capturedAnimation) if(!std::isfinite(value))
        { diagnostic="nonfinite-post-bump-animation"; return false; }

    PostBumpDrawState captured;
    captured.depthTest=api.glIsEnabled(0xb71)!=0;
    unsigned char write=0; api.glGetBooleanv(0xb72,&write); captured.depthWrite=write!=0;
    captured.depthFunction=static_cast<std::uint32_t>(integer(0xb74));
    captured.cullEnabled=api.glIsEnabled(0xb44)!=0;
    captured.cullFace=static_cast<std::uint32_t>(integer(0xb45));
    captured.frontFace=static_cast<std::uint32_t>(integer(0xb46));
    // The source fragment shader emits only output zero. Observe indexed
    // state for that output, including alpha factors even when alpha is masked.
    captured.blendEnabled=api.glIsEnabledi(0xbe2,0)!=0;
    captured.blendSource=static_cast<std::uint32_t>(indexed(0x80c9));
    captured.blendDestination=static_cast<std::uint32_t>(indexed(0x80c8));
    captured.alphaBlendSource=static_cast<std::uint32_t>(indexed(0x80cb));
    captured.alphaBlendDestination=static_cast<std::uint32_t>(indexed(0x80ca));
    captured.blendEquationRgb=static_cast<std::uint32_t>(indexed(0x8009));
    captured.blendEquationAlpha=static_cast<std::uint32_t>(indexed(0x883d));
    std::array<unsigned char,4> mask{}; api.glGetBooleani_v(0xc23,0,mask.data()); captured.colorWriteMask=0;
    for(unsigned at=0;at<4;++at) if(mask[at]) captured.colorWriteMask|=static_cast<std::uint8_t>(1u<<at);
    double range[2]={}; api.glGetDoublev(0xb70,range);
    if(range[0]!=0 || range[1]!=1 || (hasClipControl &&
       (integer(0x935c)!=0x8ca1 || integer(0x935d)!=0x935e)))
        { diagnostic="unsupported-post-bump-depth-range-or-clip-control"; return false; }
    if(api.glIsEnabled(0x864f) || api.glIsEnabled(0x8c89))
        { diagnostic="unsupported-post-bump-depth-clamp-or-rasterizer-discard"; return false; }
    for(unsigned plane=0;plane<8;++plane) if(api.glIsEnabled(0x3000+plane))
        { diagnostic="unsupported-post-bump-user-clip-distance"; return false; }
    captured.polygonOffsetFill=api.glIsEnabled(0x8037)!=0;
    if(captured.polygonOffsetFill)
    {
        float units=0; api.glGetFloatv(0x8038,&captured.polygonOffsetFactor);
        api.glGetFloatv(0x2a00,&units);
        if(!std::isfinite(units) || std::abs(units)>65536 || std::floor(units)!=units)
            { diagnostic="unsupported-post-bump-polygon-offset-units"; return false; }
        captured.polygonOffsetUnits=static_cast<std::int32_t>(units);
        const auto framebuffer=integer(0x8ca6);
        int bits=0,type=0;
        const std::uint32_t attachment=framebuffer?0x8d00:0x1801;
        api.glGetFramebufferAttachmentParameteriv(0x8ca9,attachment,0x8216,&bits);
        api.glGetFramebufferAttachmentParameteriv(0x8ca9,attachment,0x8211,&type);
        if(bits!=24 || type!=0x8c17)
            { diagnostic="unsupported-post-bump-bias-depth-format"; return false; }
        captured.polygonOffsetDepthBits=static_cast<std::uint32_t>(bits);
        captured.polygonOffsetDepthUnit=depthUnit;
        if(hasOffsetClamp) { float clamp=0; api.glGetFloatv(0x8e1b,&clamp);
            if(clamp!=0) { diagnostic="unsupported-post-bump-polygon-offset-clamp"; return false; } }
    }
    const bool stencil=api.glIsEnabled(0xb90)!=0;
    int polygon[2]={}; api.glGetIntegerv(0xb40,polygon); if(integer(0x9126)&1) polygon[1]=polygon[0];
    bool clipped=false;
    if(api.glIsEnabledi(0xc11,0))
    {
        std::array<int,4> viewport{},box{};
        api.glGetIntegerv(0xba2,viewport.data()); api.glGetIntegerv(0xc10,box.data());
        clipped=viewport[2]<=0 || viewport[3]<=0 || box[2]<0 || box[3]<0 ||
            std::int64_t(box[0])>viewport[0] || std::int64_t(box[1])>viewport[1] ||
            std::int64_t(box[0])+box[2]<std::int64_t(viewport[0])+viewport[2] ||
            std::int64_t(box[1])+box[3]<std::int64_t(viewport[1])+viewport[3];
    }
    if(api.glGetError()!=0) { diagnostic="post-bump-raster-query"; return false; }
    if(stencil) { diagnostic="unsupported-post-bump-stencil"; return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02) { diagnostic="unsupported-post-bump-polygon-mode"; return false; }
    if(clipped) { diagnostic="unsupported-post-bump-scissor"; return false; }
    if(!captured.depthTest || captured.depthWrite || captured.depthFunction!=0x203 || !captured.valid())
        { diagnostic="unsupported-post-bump-draw-state"; return false; }

    constexpr std::uint32_t texture0=0x84c0;
    const auto original=integer(0x84e0),maxUnits=integer(0x8b4d);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
       static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
        { diagnostic="post-bump-texture-unit-query"; return false; }
    struct RestoreActive { Api& api; std::uint32_t original; bool restored=false;
        ~RestoreActive() { if(!restored) api.glActiveTexture(original); }
        void restore() { api.glActiveTexture(original); restored=true; } } restore{api,static_cast<std::uint32_t>(original)};
    std::array<std::uint32_t,2> capturedTextures{},capturedSamplers{};
    const std::array<const char*,2> names{{"texture0","texture1"}};
    for(unsigned role=0;role<2;++role)
    {
        const auto location=api.glGetUniformLocation(program,names[role]);
        int unit=-1; if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(api.glGetError()!=0 || location<0 || unit<0 || unit>=maxUnits)
            { diagnostic=std::string("post-bump-sampler-unit:")+names[role]; return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        const auto image=integer(0x8069),sampler=integer(0x8919);
        if(api.glGetError()!=0 || image<=0 || sampler<0)
            { diagnostic=std::string("effective-post-bump-texture-binding:")+names[role]; return false; }
        capturedTextures[role]=static_cast<std::uint32_t>(image); capturedSamplers[role]=static_cast<std::uint32_t>(sampler);
    }
    restore.restore(); if(api.glGetError()!=0) { diagnostic="post-bump-active-unit-restore"; return false; }
    state=std::move(captured); matrices=std::move(transform); textureMatrix=capturedAnimation;
    textures=capturedTextures; samplers=capturedSamplers; return true;
}
}
