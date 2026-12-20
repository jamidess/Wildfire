// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_directional_shadow_capture.h"
#include "firedodo_native_avatar.h"

namespace firedodo_native
{
// Generation-only diffuse state. The common source raster and the effective
// objectSkin uniform bank use the existing shadow observers. No CPU palette is
// refreshed here: short uploads can leave live entries in the linked program.
struct ImpostorMeshDrawObservation
{
    AvatarDrawState state;
    GrassDrawMatrices pose;
    std::array<float,16> animation{};
    std::vector<std::uint32_t> textures,samplers;
};

template<class Api>
bool captureImpostorMeshDrawState(Api& api,std::uint32_t program,bool rigged,bool alphaMask,
    std::size_t paletteSize,Extent extent,ImpostorMeshDrawObservation& output,
    std::string& diagnostic,bool hasClipControl=false)
{
    output={}; diagnostic.clear();
    const auto reject=[&](const char* reason) { diagnostic=reason; return false; };
    if(!program || !paletteSize || paletteSize>32 || !extent.width || !extent.height ||
       extent.width>512 || extent.height>512 || !api.glGetIntegerv || !api.glGetUniformLocation ||
       !api.glGetUniformfv || !api.glGetUniformiv || !api.glGetBooleanv || !api.glGetBooleani_v ||
       !api.glGetFloatv || !api.glGetDoublev || !api.glIsEnabled || !api.glIsEnabledi ||
       !api.glActiveTexture || !api.glGetError)
        return reject("mesh-source-state-arguments-or-entry-point");
    int current=0; api.glGetIntegerv(0x8b8d,&current);
    if(api.glGetError()!=0 || current<=0 || static_cast<std::uint32_t>(current)!=program)
        return reject("mesh-source-current-program");
    ImpostorMeshDrawObservation candidate;
    DirectionalShadowDrawState raster;
    std::vector<std::uint32_t> unusedNames,unusedSamplers;
    if(!captureDirectionalShadowDrawState(api,program,DirectionalShadowMask::Opaque,rigged,0,
        raster,candidate.pose,candidate.animation,unusedNames,unusedSamplers,diagnostic,
        0,hasClipControl,false,extent)) return false;
    if(!raster.depthTest || !raster.depthWrite || raster.depthFunction!=0x0203 ||
       raster.depthClamp || raster.polygonOffsetFill || !raster.cullEnabled ||
       raster.cullFace!=0x0405 || raster.frontFace!=0x0901 ||
       api.glIsEnabled(0x0bf2) || api.glIsEnabled(0x8db9))
        return reject("mesh-source-depth-cull-logic-or-framebuffer-srgb");
    const auto uniform=[&](const char* name,float* values,std::size_t count,bool required=true) {
        const int location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) return false;
        if(location<0) return !required;
        std::array<float,16> observed{}; api.glGetUniformfv(program,location,observed.data());
        if(api.glGetError()!=0 || !std::all_of(observed.begin(),observed.begin()+count,
            [](float value) { return std::isfinite(value); })) return false;
        std::copy_n(observed.begin(),count,values); return true;
    };
    std::array<float,16> modelView{},animation{}; std::array<float,9> normal{};
    float mirror=0,planar=0;
    if(!uniform("modelview_matrix",modelView.data(),16) ||
       !uniform("texture_matrix0",animation.data(),16) ||
       (!rigged && !uniform("normal_matrix",normal.data(),9)) ||
       !uniform("mirror_flag",&mirror,1,false) || !uniform("has_planar_mirror",&planar,1,false) ||
       mirror>0 || planar!=0) return reject("mesh-source-effective-matrices");
    candidate.pose.modelView=treeMatrixFromOpenGL(modelView);
    if(!rigged) candidate.pose.normalTransform=treeNormalFromOpenGL(normal);
    candidate.animation=treeMatrixFromOpenGL(animation);
    candidate.state.scope=AvatarDrawScope::ImpostorGeneration;
    candidate.state.minimumAlpha=0;
    if(alphaMask && !uniform("minimum_alpha",&candidate.state.minimumAlpha,1))
        return reject("mesh-source-effective-cutoff");
    for(unsigned plane=0;plane<4;++plane) {
        if(api.glIsEnabledi(0x0be2,plane)) return reject("mesh-source-indexed-blend");
        unsigned char mask[4]={}; api.glGetBooleani_v(0x0c23,plane,mask);
        candidate.state.colorWriteMasks[plane]=0;
        for(unsigned channel=0;channel<4;++channel)
            if(mask[channel]) candidate.state.colorWriteMasks[plane]|=static_cast<std::uint8_t>(1u<<channel);
        if(plane<3 && candidate.state.colorWriteMasks[plane]!=15)
            return reject("mesh-source-material-write-mask");
    }
    if(rigged && !captureDirectionalShadowSkinPalette(api,program,candidate.pose.skin,diagnostic)) return false;
    if(!candidate.state.valid() || !candidate.pose.valid() || api.glGetError()!=0)
        return reject("mesh-source-invalid-effective-state");
    // Read linked scalar sampler assignments, rather than assuming texN uses
    // unit N. Sparse, optimized-away slots remain absent until a referenced
    // geometry run demands an actual material image.
    int original=0,limit=0;
    api.glGetIntegerv(0x84e0,&original); api.glGetIntegerv(0x8b4d,&limit);
    if(api.glGetError()!=0 || original<0x84c0 || limit<=0 || original-0x84c0>=limit)
        return reject("mesh-source-active-texture-unit");
    struct Restore {
        Api& api; std::uint32_t unit; bool done=false;
        ~Restore() { if(!done) api.glActiveTexture(unit); }
    } restore{api,static_cast<std::uint32_t>(original)};
    candidate.textures.resize(paletteSize); candidate.samplers.resize(paletteSize);
    for(std::size_t slot=0;slot<paletteSize;++slot) {
        const auto name=std::string("tex")+std::to_string(slot);
        const int location=api.glGetUniformLocation(program,name.c_str());
        if(api.glGetError()!=0) return reject("mesh-source-linked-sampler-location");
        if(location<0) continue;
        int unit=-1; api.glGetUniformiv(program,location,&unit);
        if(api.glGetError()!=0 || unit<0 || unit>=limit) return reject("mesh-source-linked-sampler-unit");
        api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
        int image=0,sampler=0; api.glGetIntegerv(0x8069,&image); api.glGetIntegerv(0x8919,&sampler);
        if(api.glGetError()!=0 || image<0 || sampler<0) return reject("mesh-source-material-binding");
        candidate.textures[slot]=static_cast<std::uint32_t>(image);
        candidate.samplers[slot]=static_cast<std::uint32_t>(sampler);
    }
    api.glActiveTexture(static_cast<std::uint32_t>(original)); restore.done=true;
    if(api.glGetError()!=0) return reject("mesh-source-active-unit-restoration");
    output=std::move(candidate); return true;
}
}
