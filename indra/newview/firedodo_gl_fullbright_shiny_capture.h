// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_fullbright_shiny.h"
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
// Observe one actual post-deferred draw while its program, indexed textures,
// texture matrix and uploaded skin palette are still effective. This helper
// does not capture a scene image or bind any shader/texture/sampler object.
// The caller partitions indexed triangles and captures each selected image's
// swizzle and effective sampler into its independently owned source packet.
template<class Api>
bool captureFullbrightShinyDrawState(Api& api,std::uint32_t program,
    FullbrightShinyDrawState& state,GrassDrawMatrices& matrices,
    std::array<float,16>& textureMatrix,std::size_t paletteSize,
    std::vector<std::uint32_t>& textures,std::vector<std::uint32_t>& samplers,
    std::string& diagnostic,bool skinned=false)
{
    state={}; matrices={}; textureMatrix={}; textures.clear(); samplers.clear(); diagnostic.clear();
    if(!program || !paletteSize || paletteSize>FullbrightShinySnapshot::maxTextures)
        { diagnostic="program-or-fullbright-shiny-texture-palette"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glGetIntegerv || !api.glGetBooleanv || !api.glIsEnabled ||
       !api.glActiveTexture || !api.glGetError)
        { diagnostic="missing-fullbright-shiny-state-entry-point"; return false; }
    const auto integer=[&](std::uint32_t name)
        { int value=0; api.glGetIntegerv(name,&value); return value; };
    const int current=integer(0x8b8d); // GL_CURRENT_PROGRAM
    if(api.glGetError()!=0 || current<0 || static_cast<std::uint32_t>(current)!=program)
        { diagnostic="fullbright-shiny-current-program"; return false; }
    const auto uniform=[&](const char* name,float* values,std::size_t count,bool required=true)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-location-query:")+name; return false; }
        if(location<0) { if(required) diagnostic=std::string("missing-uniform:")+name; return !required; }
        // A linked scalar/vector/matrix read returns one element. Use mat4
        // sized scratch storage even for the optional scalar and static mat3.
        std::array<float,16> observed{}; api.glGetUniformfv(program,location,observed.data());
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-query:")+name; return false; }
        for(std::size_t at=0;at<count;++at) if(!std::isfinite(observed[at]))
            { diagnostic=std::string("nonfinite-uniform:")+name; return false; }
        std::copy_n(observed.begin(),count,values); return true;
    };
    std::array<float,16> clip{},modelView{},animation{};
    std::array<float,9> normal{{1,0,0,0,1,0,0,0,1}};
    float mirror=0,planar=0;
    if(!uniform(skinned?"projection_matrix":"modelview_projection_matrix",clip.data(),16) ||
       !uniform("modelview_matrix",modelView.data(),16) ||
       !uniform("texture_matrix0",animation.data(),16) ||
       (!skinned && !uniform("normal_matrix",normal.data(),9)) ||
       !uniform("mirror_flag",&mirror,1,false) ||
       !uniform("has_planar_mirror",&planar,1,false)) return false;
    if(mirror>0 || planar!=0)
        { diagnostic="unsupported-fullbright-shiny-mirror"; return false; }
    GrassDrawMatrices capturedMatrices;
    capturedMatrices.modelViewProjection=treeClipFromOpenGL(clip);
    capturedMatrices.modelView=treeMatrixFromOpenGL(modelView);
    capturedMatrices.normalTransform=treeNormalFromOpenGL(normal);
    const auto capturedAnimation=treeMatrixFromOpenGL(animation);
    if(!capturedMatrices.valid()) { diagnostic="nonfinite-fullbright-shiny-matrices"; return false; }
    for(float value:capturedAnimation) if(!std::isfinite(value))
        { diagnostic="nonfinite-fullbright-shiny-animation"; return false; }

    FullbrightShinyDrawState captured;
    captured.depthTest=api.glIsEnabled(0xb71)!=0; captured.blendEnabled=api.glIsEnabled(0xbe2)!=0;
    captured.cullEnabled=api.glIsEnabled(0xb44)!=0;
    captured.depthFunction=static_cast<std::uint32_t>(integer(0xb74));
    captured.cullFace=static_cast<std::uint32_t>(integer(0xb45));
    captured.frontFace=static_cast<std::uint32_t>(integer(0xb46));
    unsigned char write=0; api.glGetBooleanv(0xb72,&write); captured.depthWrite=write!=0;
    captured.blendSource=static_cast<std::uint32_t>(integer(0x80c9));
    captured.blendDestination=static_cast<std::uint32_t>(integer(0x80c8));
    captured.alphaBlendSource=static_cast<std::uint32_t>(integer(0x80cb));
    captured.alphaBlendDestination=static_cast<std::uint32_t>(integer(0x80ca));
    captured.blendEquationRgb=static_cast<std::uint32_t>(integer(0x8009));
    captured.blendEquationAlpha=static_cast<std::uint32_t>(integer(0x883d));
    std::array<unsigned char,4> mask{}; api.glGetBooleanv(0xc23,mask.data()); captured.colorWriteMask=0;
    for(unsigned at=0;at<4;++at) if(mask[at]) captured.colorWriteMask|=static_cast<std::uint8_t>(1u<<at);
    const bool stencil=api.glIsEnabled(0xb90)!=0,offset=api.glIsEnabled(0x8037)!=0;
    int polygon[2]={}; api.glGetIntegerv(0xb40,polygon); const auto profile=integer(0x9126);
    if(profile&1) polygon[1]=polygon[0]; // Core GL returns a single shared polygon mode.
    const bool scissor=api.glIsEnabled(0xc11)!=0;
    bool clipped=false;
    if(scissor)
    {
        std::array<int,4> viewport{},box{}; api.glGetIntegerv(0xba2,viewport.data()); api.glGetIntegerv(0xc10,box.data());
        // A containing scissor does not clip any viewport fragment, including
        // a nonzero viewport origin. Widen arithmetic before computing edges.
        clipped=viewport[2]<=0 || viewport[3]<=0 || box[2]<0 || box[3]<0 ||
            std::int64_t(box[0])>viewport[0] || std::int64_t(box[1])>viewport[1] ||
            std::int64_t(box[0])+box[2]<std::int64_t(viewport[0])+viewport[2] ||
            std::int64_t(box[1])+box[3]<std::int64_t(viewport[1])+viewport[3];
    }
    if(api.glGetError()!=0) { diagnostic="fullbright-shiny-raster-query"; return false; }
    if(stencil) { diagnostic="unsupported-fullbright-shiny-stencil"; return false; }
    if(offset) { diagnostic="unsupported-fullbright-shiny-polygon-offset"; return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02)
        { diagnostic="unsupported-fullbright-shiny-polygon-mode"; return false; }
    if(clipped) { diagnostic="unsupported-fullbright-shiny-scissor"; return false; }
    if(!captured.valid()) { diagnostic="unsupported-fullbright-shiny-draw-state"; return false; }

    constexpr std::uint32_t texture0=0x84c0;
    const int original=integer(0x84e0),maxUnits=integer(0x8b4d);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
       static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
        { diagnostic="fullbright-shiny-texture-unit-query"; return false; }
    struct RestoreActive
    {
        Api& api; std::uint32_t original; bool restored=false;
        ~RestoreActive() { if(!restored) api.glActiveTexture(original); }
        void restore() { api.glActiveTexture(original); restored=true; }
    } restore{api,static_cast<std::uint32_t>(original)};
    const auto diffuse=api.glGetUniformLocation(program,"diffuseMap");
    if(api.glGetError()!=0) { diagnostic="fullbright-shiny-diffuse-sampler-location"; return false; }
    if(diffuse>=0 && paletteSize!=1) { diagnostic="nonindexed-fullbright-shiny-texture-palette"; return false; }
    std::vector<std::uint32_t> capturedTextures(paletteSize),capturedSamplers(paletteSize);
    for(std::size_t at=0;at<paletteSize;++at)
    {
        const auto name=diffuse>=0?std::string("diffuseMap"):std::string("tex")+std::to_string(at);
        const auto location=diffuse>=0?diffuse:api.glGetUniformLocation(program,name.c_str());
        int unit=-1; if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(api.glGetError()!=0 || location<0 || unit<0 || unit>=maxUnits)
            { diagnostic="fullbright-shiny-sampler-unit:"+name; return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        const int texture=integer(0x8069),sampler=integer(0x8919);
        if(api.glGetError()!=0 || texture<0 || sampler<0)
            { diagnostic="effective-fullbright-shiny-texture-binding:"+name; return false; }
        // Sparse indexed entries may be unbound. The caller rejects any
        // triangle selecting such an entry before attempting image readback.
        capturedTextures[at]=static_cast<std::uint32_t>(texture);
        capturedSamplers[at]=static_cast<std::uint32_t>(sampler);
    }
    restore.restore();
    if(api.glGetError()!=0) { diagnostic="fullbright-shiny-active-unit-restore"; return false; }
    state=std::move(captured); matrices=std::move(capturedMatrices); textureMatrix=capturedAnimation;
    textures=std::move(capturedTextures); samplers=std::move(capturedSamplers); return true;
}
}
