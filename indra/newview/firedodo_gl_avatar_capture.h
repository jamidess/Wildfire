// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar.h"
#include "firedodo_native_tree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
// Observe the completed rigid no-color or weighted system-avatar draw. Body
// palette rows already include the source model-view and skin pivots; preserve
// all 45 vec4 bank entries verbatim rather than converting objectSkin palettes.
// Generation transparency is supplied from its executed route/mesh family;
// lashes belong to renderTransparent despite isTransparent=false. The corrected
// deferred generation masks that branch and observes blending disabled.
// MRT blend factors operate on shader output alpha (diffuse/specular0, normal
// flag .34), rather than the material texture alpha used by the discard test.
template<class Api>
bool captureAvatarDrawState(Api& api,std::uint32_t program,AvatarDrawState& state,
    AvatarDrawMatrices& matrices,std::uint32_t& texture,std::uint32_t& sampler,
    std::string& diagnostic,bool body=false,bool cloth=false,bool hasClipControl=false,
    AvatarDrawScope scope=AvatarDrawScope::MainOpaque,bool transparentBody=false,
    std::array<float,16>* observedProjectionGL=nullptr)
{
    state={}; matrices={}; texture=0; sampler=0; diagnostic.clear();
    if(!program || (cloth && !body)) { diagnostic="invalid-avatar-program-or-cloth-mode"; return false; }
    if((scope!=AvatarDrawScope::MainOpaque && scope!=AvatarDrawScope::ImpostorGeneration) ||
       (transparentBody && (!body || scope!=AvatarDrawScope::ImpostorGeneration)))
        { diagnostic="invalid-avatar-generation-scope-or-transparent-route"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glGetIntegerv || !api.glGetDoublev || !api.glGetBooleanv || !api.glGetBooleani_v ||
       !api.glIsEnabled || !api.glIsEnabledi || !api.glActiveTexture || !api.glGetError)
        { diagnostic="missing-avatar-state-entry-point"; return false; }
    const auto integer=[&](std::uint32_t name)
        { int value=0; api.glGetIntegerv(name,&value); return value; };
    const auto current=integer(0x8b8d);
    if(api.glGetError()!=0 || current<0 || static_cast<std::uint32_t>(current)!=program)
        { diagnostic="avatar-current-program"; return false; }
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
    AvatarDrawMatrices transform; transform.body=body; transform.cloth=cloth;
    AvatarDrawState captured; captured.scope=scope; captured.transparentBody=transparentBody;
    float mirror=0,planar=0;
    std::array<float,16> clip{};
    if(!uniform(body?"projection_matrix":"modelview_projection_matrix",clip.data(),16) ||
       !uniform("minimum_alpha",&captured.minimumAlpha,1) ||
       !uniform("mirror_flag",&mirror,1,false) || !uniform("has_planar_mirror",&planar,1,false)) return false;
    if(mirror>0 || planar!=0) { diagnostic="unsupported-avatar-mirror-clip"; return false; }
    transform.modelViewProjection=treeClipFromOpenGL(clip);
    if(scope==AvatarDrawScope::ImpostorGeneration) {
        for(unsigned lane=0;lane<4;++lane) transform.sourceProjectionGLZ[lane]=clip[lane*4+2];
        transform.hasSourceProjectionGLZ=true;
        // Precision is optional raster metadata, never an admission condition
        // for the original rendering path. Main draws perform no new query.
        const auto subpixelBits=integer(0x0d50);
        const auto subpixelError=api.glGetError();
        if(!subpixelError && subpixelBits>0)
            transform.sourceRasterSubpixelBits=static_cast<std::uint32_t>(subpixelBits);
    }
    if(body) {
        if(!api.glGetProgramiv || !api.glGetActiveUniform || !api.glGetAttribLocation)
            { diagnostic="missing-avatar-palette-reflection-entry-point"; return false; }
        int linked=0,uniformCount=0,nameCapacity=0;
        api.glGetProgramiv(program,0x8b82,&linked);
        api.glGetProgramiv(program,0x8b86,&uniformCount);
        api.glGetProgramiv(program,0x8b87,&nameCapacity);
        if(api.glGetError()!=0 || !linked || uniformCount<=0 || uniformCount>16384 ||
           nameCapacity<=0 || nameCapacity>4096)
            { diagnostic="invalid-avatar-palette-reflection"; return false; }
        bool paletteFound=false; std::vector<char> name(static_cast<std::size_t>(nameCapacity),0);
        for(int at=0;at<uniformCount;++at) {
            int length=0,count=0; std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),nameCapacity,&length,&count,&type,name.data());
            if(api.glGetError()!=0 || length<0 || length>=nameCapacity)
                { diagnostic="avatar-active-uniform-query"; return false; }
            const std::string observed(name.data(),static_cast<std::size_t>(length));
            if(observed!="matrixPalette" && observed!="matrixPalette[0]") continue;
            if(paletteFound || count!=45 || type!=0x8b52)
                { diagnostic="unsupported-avatar-palette-type-or-count"; return false; }
            paletteFound=true;
        }
        if(!paletteFound) { diagnostic="missing-avatar-linked-palette"; return false; }
        const auto clothing=api.glGetAttribLocation(program,"clothing");
        if(api.glGetError()!=0 || (clothing>=0)!=cloth)
            { diagnostic="avatar-active-cloth-mode-mismatch"; return false; }
        for(unsigned row=0;row<45;++row) {
            const auto paletteEntryName=std::string("matrixPalette[")+std::to_string(row)+"]";
            if(!uniform(paletteEntryName.c_str(),transform.palette[row].data(),4)) return false;
        }
        if(cloth && (!uniform("gWindDir",transform.wind.data(),4) ||
           !uniform("gSinWaveParams",transform.sine.data(),4) ||
           !uniform("gGravity",transform.gravity.data(),4))) return false;
        // deferred/avatarV uses authored UV directly. Its skin rows already
        // map positions/normals to eye space; there is no second MV transform.
    } else {
        std::array<float,9> normal{}; std::array<float,16> animation{};
        if(!uniform("normal_matrix",normal.data(),9) ||
           !uniform("texture_matrix0",animation.data(),16)) return false;
        transform.normalTransform=treeNormalFromOpenGL(normal);
        transform.textureMatrix=treeMatrixFromOpenGL(animation);
    }
    if(!transform.valid()) { diagnostic="nonfinite-avatar-matrices-or-palette"; return false; }

    captured.depthTest=api.glIsEnabled(0xb71)!=0;
    unsigned char write=0; api.glGetBooleanv(0xb72,&write); captured.depthWrite=write!=0;
    captured.depthFunction=static_cast<std::uint32_t>(integer(0xb74));
    captured.cullEnabled=api.glIsEnabled(0xb44)!=0;
    captured.cullFace=static_cast<std::uint32_t>(integer(0xb45));
    captured.frontFace=static_cast<std::uint32_t>(integer(0xb46));
    bool anyBlend=false;
    for(unsigned target=0;target<4;++target) {
        const bool enabled=api.glIsEnabledi(0xbe2,target)!=0;
        anyBlend|=enabled;
        if(scope==AvatarDrawScope::ImpostorGeneration) {
            auto& blend=captured.blends[target]; blend.enabled=enabled;
            if(enabled) {
                if(!api.glGetIntegeri_v) { diagnostic="missing-avatar-indexed-blend-entry-point"; return false; }
                const auto indexed=[&](std::uint32_t name,std::uint32_t& value) {
                    int observed=0; api.glGetIntegeri_v(name,target,&observed);
                    if(api.glGetError()!=0 || observed<0) return false;
                    value=static_cast<std::uint32_t>(observed); return true;
                };
                if(!indexed(0x80c9,blend.sourceRgb) || !indexed(0x80c8,blend.destinationRgb) ||
                   !indexed(0x80cb,blend.sourceAlpha) || !indexed(0x80ca,blend.destinationAlpha) ||
                   !indexed(0x8009,blend.equationRgb) || !indexed(0x883d,blend.equationAlpha))
                    { diagnostic="avatar-indexed-blend-query"; return false; }
            }
        }
        std::array<unsigned char,4> mask{}; api.glGetBooleani_v(0xc23,target,mask.data());
        captured.colorWriteMasks[target]=0;
        for(unsigned lane=0;lane<4;++lane) if(mask[lane])
            captured.colorWriteMasks[target]|=static_cast<std::uint8_t>(1u<<lane);
    }
    captured.blendEnabled=anyBlend;
    if(scope==AvatarDrawScope::ImpostorGeneration && anyBlend) {
        if(!api.glGetFloatv) { diagnostic="missing-avatar-blend-color-entry-point"; return false; }
        api.glGetFloatv(0x8005,captured.blendConstant.data());
        if(api.glGetError()!=0) { diagnostic="avatar-blend-color-query"; return false; }
    }
    double range[2]={}; api.glGetDoublev(0xb70,range);
    if(range[0]!=0 || range[1]!=1 || (hasClipControl &&
       (integer(0x935c)!=0x8ca1 || integer(0x935d)!=0x935e)))
        { diagnostic="unsupported-avatar-depth-range-or-clip-control"; return false; }
    if(api.glIsEnabled(0x864f) || api.glIsEnabled(0x8c89))
        { diagnostic="unsupported-avatar-depth-clamp-or-rasterizer-discard"; return false; }
    for(unsigned plane=0;plane<8;++plane) if(api.glIsEnabled(0x3000+plane))
        { diagnostic="unsupported-avatar-user-clip-distance"; return false; }
    const bool stencil=api.glIsEnabled(0xb90)!=0,offset=api.glIsEnabled(0x8037)!=0;
    int polygon[2]={}; api.glGetIntegerv(0xb40,polygon); if(integer(0x9126)&1) polygon[1]=polygon[0];
    bool clipped=false;
    if(api.glIsEnabledi(0xc11,0)) {
        std::array<int,4> viewport{},box{};
        api.glGetIntegerv(0xba2,viewport.data()); api.glGetIntegerv(0xc10,box.data());
        clipped=viewport[2]<=0 || viewport[3]<=0 || box[2]<0 || box[3]<0 ||
            std::int64_t(box[0])>viewport[0] || std::int64_t(box[1])>viewport[1] ||
            std::int64_t(box[0])+box[2]<std::int64_t(viewport[0])+viewport[2] ||
            std::int64_t(box[1])+box[3]<std::int64_t(viewport[1])+viewport[3];
    }
    if(api.glGetError()!=0) { diagnostic="avatar-raster-query"; return false; }
    if(anyBlend && scope==AvatarDrawScope::MainOpaque)
        { diagnostic="unsupported-avatar-indexed-mrt-blend"; return false; }
    if(stencil) { diagnostic="unsupported-avatar-stencil"; return false; }
    if(offset) { diagnostic="unsupported-avatar-polygon-offset"; return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02) { diagnostic="unsupported-avatar-polygon-mode"; return false; }
    if(clipped) { diagnostic="unsupported-avatar-scissor"; return false; }
    if(!captured.valid()) { diagnostic="unsupported-avatar-draw-state"; return false; }

    constexpr std::uint32_t texture0=0x84c0;
    const auto original=integer(0x84e0),maxUnits=integer(0x8b4d);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
       static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
        { diagnostic="avatar-texture-unit-query"; return false; }
    struct RestoreActive { Api& api; std::uint32_t original; bool restored=false;
        ~RestoreActive() { if(!restored) api.glActiveTexture(original); }
        void restore() { api.glActiveTexture(original); restored=true; } } restore{api,static_cast<std::uint32_t>(original)};
    const auto location=api.glGetUniformLocation(program,"diffuseMap"); int unit=-1;
    if(location>=0) api.glGetUniformiv(program,location,&unit);
    if(api.glGetError()!=0 || location<0 || unit<0 || unit>=maxUnits)
        { diagnostic="avatar-diffuse-sampler-unit"; return false; }
    api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
    const auto image=integer(0x8069),selectedSampler=integer(0x8919);
    if(api.glGetError()!=0 || image<=0 || selectedSampler<0)
        { diagnostic="effective-avatar-texture-binding"; return false; }
    restore.restore(); if(api.glGetError()!=0) { diagnostic="avatar-active-unit-restore"; return false; }
    state=std::move(captured); matrices=std::move(transform);
    // Optional diagnostic evidence: exact glGetUniformfv column-major words,
    // before treeClipFromOpenGL. No additional query or rendering input.
    // A failed observation never publishes a partial diagnostic matrix.
    if(observedProjectionGL) *observedProjectionGL=clip;
    texture=static_cast<std::uint32_t>(image); sampler=static_cast<std::uint32_t>(selectedSampler); return true;
}
}
