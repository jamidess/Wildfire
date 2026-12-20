// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_alpha.h"
#include "firedodo_native_tree.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace firedodo_native
{
// Capture the linked forward pbralpha draw, including its actual four KHR
// transforms and SL animation. Base-color factors are already in the vertex
// stream: pbralphaF has no baseColorFactor or normal-scale uniform.
// The caller supplies HAS_SKIN/HAS_ALPHA_MASK from the bound shader's defines.
template<class Api>
bool capturePbrAlphaBlendDrawState(Api& api,std::uint32_t program,bool skinned,bool alphaMask,
    PbrAlphaMaterial& material,AlphaBlendDrawState& state,GrassDrawMatrices& matrices,
    std::array<float,16>& textureMatrix,std::array<std::uint32_t,4>& textures,
    std::array<std::uint32_t,4>& samplers,std::string& diagnostic,bool allowRGBOnly=false)
{
    material={}; state={}; matrices={}; textureMatrix={}; textures={}; samplers={}; diagnostic.clear();
    if(!program) { diagnostic="missing-program"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
        !api.glGetIntegerv || !api.glGetBooleanv || !api.glIsEnabled ||
        !api.glActiveTexture || !api.glGetTextureParameteriv || !api.glGetError)
        { diagnostic="missing-state-entry-point"; return false; }
    PbrAlphaMaterial capturedMaterial; AlphaBlendDrawState capturedState;
    GrassDrawMatrices capturedMatrices; std::array<float,16> capturedAnimation{};
    std::array<std::uint32_t,4> capturedTextures{},capturedSamplers{};
    const auto uniform=[&](const char* name,float* output,bool required=true)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-location-query:")+name; return false; }
        if(location<0)
        {
            if(required) diagnostic=std::string("missing-uniform:")+name;
            return !required;
        }
        api.glGetUniformfv(program,location,output);
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-query:")+name; return false; }
        return true;
    };
    std::array<float,16> clip{},modelView{},animation{}; std::array<float,9> normal{};
    if(!uniform(skinned?"projection_matrix":"modelview_projection_matrix",clip.data()) ||
        !uniform("modelview_matrix",modelView.data()) ||
        (!skinned && !uniform("normal_matrix",normal.data())) ||
        !uniform("texture_matrix0",animation.data()) ||
        !uniform("metallicFactor",&capturedMaterial.metallicFactor) ||
        !uniform("roughnessFactor",&capturedMaterial.roughnessFactor) ||
        !uniform("emissiveColor",capturedMaterial.emissiveColor.data()) ||
        !uniform("waterPlane",capturedState.waterPlane.data()) ||
        !uniform("waterSign",&capturedState.waterSign)) return false;
    capturedMatrices.modelViewProjection=treeClipFromOpenGL(clip);
    capturedMatrices.modelView=treeMatrixFromOpenGL(modelView);
    if(!skinned) capturedMatrices.normalTransform=treeNormalFromOpenGL(normal);
    capturedAnimation=treeMatrixFromOpenGL(animation);
    capturedMaterial.alphaMask=alphaMask;
    if(alphaMask && !uniform("minimum_alpha",&capturedMaterial.minimumAlpha)) return false;
    // pbralphaF tests texture alpha before vertex alpha; the material owns its
    // cutoff. AlphaBlendDrawState's simple/fullbright cutoff is not used here.
    capturedState.minimumAlpha=0;
    const std::array<const char*,4> transformNames{{"texture_base_color_transform",
        "texture_normal_transform","texture_metallic_roughness_transform","texture_emissive_transform"}};
    for(unsigned role=0;role<4;++role) for(unsigned element=0;element<2;++element)
    {
        const auto name=std::string(transformNames[role])+"["+std::to_string(element)+"]";
        // A GL array read retrieves one element, with no location-stride guarantee.
        if(!uniform(name.c_str(),capturedMaterial.textureTransforms[role].data()+element*4)) return false;
    }
    float mirror=0;
    if(!uniform("mirror_flag",&mirror,false)) return false;
    if(!std::isfinite(mirror) || mirror>0) { diagnostic="unsupported-mirror-clip"; return false; }
    if(!capturedMatrices.valid()) { diagnostic="nonfinite-draw-matrix"; return false; }
    for(float value:capturedAnimation) if(!std::isfinite(value))
        { diagnostic="nonfinite-texture-matrix"; return false; }
    for(const auto& transform:capturedMaterial.textureTransforms) for(float value:transform)
        if(!std::isfinite(value)) { diagnostic="nonfinite-texture-transform"; return false; }
    for(float value:capturedMaterial.emissiveColor) if(!std::isfinite(value))
        { diagnostic="nonfinite-emissive-color"; return false; }
    if(!std::isfinite(capturedMaterial.metallicFactor) || !std::isfinite(capturedMaterial.roughnessFactor) ||
        !std::isfinite(capturedMaterial.minimumAlpha))
        { diagnostic="nonfinite-material-factor"; return false; }

    const auto integer=[&](std::uint32_t name)
        { int value=0; api.glGetIntegerv(name,&value); return static_cast<std::uint32_t>(value); };
    capturedState.depthTest=api.glIsEnabled(0xb71)!=0;
    capturedState.blendEnabled=api.glIsEnabled(0xbe2)!=0;
    capturedState.depthFunction=integer(0xb74);
    unsigned char depthWrite=0; api.glGetBooleanv(0xb72,&depthWrite); capturedState.depthWrite=depthWrite!=0;
    capturedState.blendSource=integer(0x80c9); capturedState.blendDestination=integer(0x80c8);
    capturedState.alphaBlendSource=integer(0x80cb); capturedState.alphaBlendDestination=integer(0x80ca);
    capturedState.blendEquationRgb=integer(0x8009); capturedState.blendEquationAlpha=integer(0x883d);
    capturedState.cullMode=AlphaBlendCullMode::None;
    if(api.glIsEnabled(0xb44))
    {
        const auto mode=integer(0xb45);
        if(mode!=0x404 && mode!=0x405) { diagnostic="unsupported-cull-face"; return false; }
        capturedState.cullMode=mode==0x405?AlphaBlendCullMode::Back:AlphaBlendCullMode::Front;
    }
    capturedMaterial.doubleSided=capturedState.cullMode==AlphaBlendCullMode::None;
    int polygon[2]={}; api.glGetIntegerv(0xb40,polygon); const auto profile=integer(0x9126);
    if(profile&1u) polygon[1]=polygon[0]; // Core returns one shared face enum.
    const auto frontFace=integer(0xb46); const bool stencil=api.glIsEnabled(0xb90)!=0;
    std::array<unsigned char,4> colorMask{}; api.glGetBooleanv(0xc23,colorMask.data());
    if(api.glGetError()!=0) { diagnostic="raster-state-query"; return false; }
    if(frontFace!=0x901) { diagnostic="unsupported-front-face:"+std::to_string(frontFace); return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02)
    {
        diagnostic="unsupported-polygon-mode:front="+std::to_string(polygon[0])+",back="+
            std::to_string(polygon[1])+",profile="+std::to_string(profile); return false;
    }
    if(stencil) { diagnostic="unsupported-stencil-test"; return false; }
    capturedState.colorWriteMask=static_cast<std::uint8_t>((colorMask[0]?1u:0u)|
        (colorMask[1]?2u:0u)|(colorMask[2]?4u:0u)|(colorMask[3]?8u:0u));
    if(capturedState.colorWriteMask!=15 && !(allowRGBOnly && capturedState.colorWriteMask==7))
    {
        diagnostic="unsupported-color-mask:";
        for(auto channel:colorMask) diagnostic+=channel?'1':'0'; return false;
    }
    if(!capturedState.valid()) { diagnostic="unsupported-alpha-blend-state"; return false; }

    constexpr std::uint32_t texture0=0x84c0;
    int original=-1,maxUnits=0; api.glGetIntegerv(0x84e0,&original); api.glGetIntegerv(0x8b4d,&maxUnits);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
        static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
        { diagnostic="texture-unit-query"; return false; }
    struct RestoreActive
    {
        Api& api; std::uint32_t original;
        ~RestoreActive() { api.glActiveTexture(original); }
    } restore{api,static_cast<std::uint32_t>(original)};
    const std::array<const char*,4> samplerNames{{"diffuseMap","bumpMap","specularMap","emissiveMap"}};
    for(unsigned role=0;role<4;++role)
    {
        const auto location=api.glGetUniformLocation(program,samplerNames[role]); int unit=-1;
        if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(location<0 || unit<0 || unit>=maxUnits || api.glGetError()!=0)
            { diagnostic=std::string("sampler-unit:")+samplerNames[role]; return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        int texture=0,sampler=0; api.glGetIntegerv(0x8069,&texture); api.glGetIntegerv(0x8919,&sampler);
        if(api.glGetError()!=0 || texture<=0 || sampler<0)
            { diagnostic=std::string("effective-binding:")+samplerNames[role]; return false; }
        std::array<int,4> swizzle{}; api.glGetTextureParameteriv(static_cast<std::uint32_t>(texture),0x8e46,swizzle.data());
        if(api.glGetError()!=0) { diagnostic=std::string("texture-swizzle-query:")+samplerNames[role]; return false; }
        for(unsigned channel=0;channel<4;++channel)
        {
            const auto selector=swizzle[channel];
            if(selector!=0 && selector!=1 && (selector<6403 || selector>6406))
                { diagnostic=std::string("unsupported-texture-swizzle:")+samplerNames[role]; return false; }
            capturedMaterial.textureSwizzles[role][channel]=static_cast<std::uint32_t>(selector);
        }
        capturedTextures[role]=static_cast<std::uint32_t>(texture);
        capturedSamplers[role]=static_cast<std::uint32_t>(sampler);
    }
    material=capturedMaterial; state=capturedState; matrices=std::move(capturedMatrices);
    textureMatrix=capturedAnimation; textures=capturedTextures; samplers=capturedSamplers; return true;
}

// PBR forward lights use actual deferred size/falloff, in addition to the
// position/direction/color and point-vs-spot packet. Own indices one to seven.
template<class Api>
bool capturePbrAlphaBlendLights(Api& api,std::uint32_t program,PbrAlphaLights& lights,std::string& diagnostic)
{
    lights={}; diagnostic.clear();
    if(!program) { diagnostic="missing-program"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetError)
        { diagnostic="missing-light-state-entry-point"; return false; }
    PbrAlphaLights captured;
    const auto field=[&](const char* base,unsigned index,float* value,unsigned count)
    {
        const auto name=std::string(base)+"["+std::to_string(index)+"]";
        const auto location=api.glGetUniformLocation(program,name.c_str());
        if(api.glGetError()!=0) { diagnostic="light-location-query:"+name; return false; }
        if(location<0) return true;
        std::array<float,4> queried{}; api.glGetUniformfv(program,location,queried.data());
        if(api.glGetError()!=0) { diagnostic="light-query:"+name; return false; }
        for(unsigned component=0;component<count;++component)
        {
            if(!std::isfinite(queried[component])) { diagnostic="nonfinite-light:"+name; return false; }
            value[component]=queried[component];
        }
        return true;
    };
    for(unsigned i=1;i<8;++i)
        if(!field("light_position",i,captured.position[i].data(),4) ||
            !field("light_direction",i,captured.direction[i].data(),3) ||
            !field("light_attenuation",i,captured.attenuation[i].data(),4) ||
            !field("light_diffuse",i,captured.diffuse[i].data(),3) ||
            !field("light_deferred_attenuation",i,captured.deferredAttenuation[i].data(),2)) return false;
    if(!captured.valid()) { diagnostic="nonfinite-light-packet"; return false; }
    lights=captured; return true;
}
}
