// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_glow.h"
#include "firedodo_native_tree.h"

#include <string>

namespace firedodo_native
{
// Stock emissive and pbrglow link away normals, water clipping, lighting, and
// sometimes static modelview. Query only their effective linked inputs.
template<class Api>
bool captureGlowDrawState(Api& api,std::uint32_t program,bool pbr,GlowDrawState& state,
    GrassDrawMatrices& matrices,std::array<float,16>& textureMatrix,std::size_t paletteSize,
    std::vector<std::uint32_t>& textures,std::vector<std::uint32_t>& samplers,
    std::string& diagnostic,bool skinned=false,float calibratedDepthUnit=0)
{
    state={}; matrices={}; textureMatrix={}; textures.clear(); samplers.clear(); diagnostic.clear();
    if(!program || !paletteSize || paletteSize>GlowSnapshot::maxTextures || (pbr && paletteSize!=2))
        { diagnostic="program-or-glow-texture-palette"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
        !api.glGetIntegerv || !api.glGetBooleanv || !api.glIsEnabled || !api.glActiveTexture ||
        !api.glGetError || (pbr && !api.glGetTextureParameteriv))
        { diagnostic="missing-glow-state-entry-point"; return false; }
    GlowDrawState captured; captured.pbr=pbr; GrassDrawMatrices capturedMatrices;
    std::array<float,16> clip{},modelView{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}},animation{};
    const auto uniform=[&](const char* name,float* values,bool required=true)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-location-query:")+name; return false; }
        if(location<0) { if(required) diagnostic=std::string("missing-uniform:")+name; return !required; }
        api.glGetUniformfv(program,location,values);
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-query:")+name; return false; }
        return true;
    };
    if(!uniform(skinned?"projection_matrix":"modelview_projection_matrix",clip.data()) ||
        !uniform("modelview_matrix",modelView.data(),skinned) ||
        !uniform("texture_matrix0",animation.data())) return false;
    if(pbr)
    {
        if(!uniform("minimum_alpha",&captured.minimumAlpha) ||
            !uniform("emissiveColor",captured.emissiveColor.data())) return false;
        const std::array<const char*,2> names{{"texture_base_color_transform","texture_emissive_transform"}};
        for(unsigned role=0;role<2;++role) for(unsigned element=0;element<2;++element)
        {
            const auto name=std::string(names[role])+"["+std::to_string(element)+"]";
            if(!uniform(name.c_str(),captured.textureTransforms[role].data()+element*4)) return false;
        }
    }
    capturedMatrices.modelViewProjection=treeClipFromOpenGL(clip);
    capturedMatrices.modelView=treeMatrixFromOpenGL(modelView);
    capturedMatrices.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    const auto capturedAnimation=treeMatrixFromOpenGL(animation);
    if(!capturedMatrices.valid()) { diagnostic="nonfinite-glow-matrices"; return false; }
    for(float value:capturedAnimation) if(!std::isfinite(value))
        { diagnostic="nonfinite-glow-animation"; return false; }
    const auto integer=[&](std::uint32_t name)
        { int value=0; api.glGetIntegerv(name,&value); return static_cast<std::uint32_t>(value); };
    auto& raster=captured.raster;
    raster.depthTest=api.glIsEnabled(0xb71)!=0; raster.blendEnabled=api.glIsEnabled(0xbe2)!=0;
    raster.depthFunction=integer(0xb74);
    unsigned char depthWrite=0; api.glGetBooleanv(0xb72,&depthWrite); raster.depthWrite=depthWrite!=0;
    raster.blendSource=integer(0x80c9); raster.blendDestination=integer(0x80c8);
    raster.alphaBlendSource=integer(0x80cb); raster.alphaBlendDestination=integer(0x80ca);
    raster.blendEquationRgb=integer(0x8009); raster.blendEquationAlpha=integer(0x883d);
    raster.cullMode=AlphaBlendCullMode::None;
    if(api.glIsEnabled(0xb44))
    {
        const auto mode=integer(0xb45);
        if(mode!=0x404 && mode!=0x405) { diagnostic="unsupported-glow-cull-face"; return false; }
        raster.cullMode=mode==0x405?AlphaBlendCullMode::Back:AlphaBlendCullMode::Front;
    }
    int polygon[2]={}; api.glGetIntegerv(0xb40,polygon); const auto profile=integer(0x9126);
    if(profile&1u) polygon[1]=polygon[0];
    const auto frontFace=integer(0xb46); const bool stencil=api.glIsEnabled(0xb90)!=0;
    std::array<unsigned char,4> mask{}; api.glGetBooleanv(0xc23,mask.data());
    captured.colorWriteMask=0;
    for(unsigned channel=0;channel<4;++channel)
        if(mask[channel]) captured.colorWriteMask|=static_cast<std::uint8_t>(1u<<channel);
    captured.polygonOffsetFill=api.glIsEnabled(0x8037)!=0;
    if(captured.polygonOffsetFill)
    {
        if(!api.glGetFloatv || !api.glGetFramebufferAttachmentParameteriv)
            { diagnostic="missing-glow-polygon-offset-entry-point"; return false; }
        float units=0;
        api.glGetFloatv(0x8038,&captured.polygonOffsetFactor);
        api.glGetFloatv(0x2a00,&units);
        const auto drawFramebuffer=integer(0x8ca6);
        int depthBits=0;
        api.glGetFramebufferAttachmentParameteriv(0x8ca9,drawFramebuffer?0x8d00:0x1801,0x8216,&depthBits);
        captured.polygonOffsetDepthBits=static_cast<std::uint32_t>(depthBits);
        captured.polygonOffsetDepthUnit=calibratedDepthUnit;
        if(!std::isfinite(calibratedDepthUnit) || calibratedDepthUnit<=0)
            { diagnostic="uncalibrated-glow-depth-bias"; return false; }
        if(!std::isfinite(units) || static_cast<double>(units)<-2147483648. ||
            static_cast<double>(units)>2147483647. || std::trunc(units)!=units)
            { diagnostic="unsupported-glow-polygon-offset-units"; return false; }
        captured.polygonOffsetUnits=static_cast<std::int32_t>(units);
    }
    if(api.glGetError()!=0) { diagnostic="glow-raster-state-query"; return false; }
    if(frontFace!=0x901) { diagnostic="unsupported-glow-front-face"; return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02) { diagnostic="unsupported-glow-polygon-mode"; return false; }
    if(stencil) { diagnostic="unsupported-glow-stencil-test"; return false; }
    if(!mask[3]) { diagnostic="disabled-glow-alpha-write"; return false; }
    if(!captured.valid()) { diagnostic="unsupported-glow-draw-state"; return false; }

    constexpr std::uint32_t texture0=0x84c0;
    int original=-1,maxUnits=0; api.glGetIntegerv(0x84e0,&original); api.glGetIntegerv(0x8b4d,&maxUnits);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
        static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
        { diagnostic="glow-texture-unit-query"; return false; }
    struct RestoreActive { Api& api; std::uint32_t original;
        ~RestoreActive() { api.glActiveTexture(original); } } restore{api,static_cast<std::uint32_t>(original)};
    const auto diffuse=api.glGetUniformLocation(program,"diffuseMap");
    if(api.glGetError()!=0) { diagnostic="glow-diffuse-sampler-location"; return false; }
    if(!pbr && diffuse>=0 && paletteSize!=1) { diagnostic="nonindexed-glow-texture-palette"; return false; }
    std::vector<std::uint32_t> capturedTextures(paletteSize),capturedSamplers(paletteSize);
    for(std::size_t index=0;index<paletteSize;++index)
    {
        const auto name=pbr?std::string(index==0?"diffuseMap":"emissiveMap"):
            diffuse>=0?std::string("diffuseMap"):std::string("tex")+std::to_string(index);
        const auto location=!pbr && diffuse>=0?diffuse:api.glGetUniformLocation(program,name.c_str());
        int unit=-1; if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(location<0 || unit<0 || unit>=maxUnits || api.glGetError()!=0)
            { diagnostic="glow-sampler-unit:"+name; return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        int texture=0,sampler=0; api.glGetIntegerv(0x8069,&texture); api.glGetIntegerv(0x8919,&sampler);
        if(api.glGetError()!=0 || texture<0 || (pbr && !texture) || sampler<0)
            { diagnostic="effective-glow-texture-binding:"+name; return false; }
        capturedTextures[index]=static_cast<std::uint32_t>(texture);
        capturedSamplers[index]=static_cast<std::uint32_t>(sampler);
        if(pbr)
        {
            std::array<int,4> swizzle{};
            api.glGetTextureParameteriv(static_cast<std::uint32_t>(texture),0x8e46,swizzle.data());
            if(api.glGetError()!=0) { diagnostic="glow-swizzle-query:"+name; return false; }
            for(unsigned channel=0;channel<4;++channel)
                captured.textureSwizzles[index][channel]=static_cast<std::uint32_t>(swizzle[channel]);
        }
    }
    if(!captured.valid()) { diagnostic="invalid-glow-texture-swizzle"; return false; }
    state=std::move(captured); matrices=std::move(capturedMatrices); textureMatrix=capturedAnimation;
    textures=std::move(capturedTextures); samplers=std::move(capturedSamplers); return true;
}
}
