// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_alpha_blend.h"
#include "firedodo_gl_alpha_lights_capture.h"
#include "firedodo_native_tree.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
// Size the actual mip readback before allocating its pixels. The format and
// sampler are still validated by captureSkyTexture2D; this is its memory gate.
template<class Api>
bool alphaBlendTextureFitsBudget(Api& api,std::uint32_t texture,std::uint64_t remainingBytes,
    std::uint64_t& readbackBytes,std::string& diagnostic)
{
    readbackBytes=0;
    if(!texture || !api.glGetTextureParameteriv || !api.glGetTextureLevelParameteriv || !api.glGetError)
        { diagnostic="missing-texture-size-entry-point"; return false; }
    const auto parameter=[&](std::uint32_t name)
        { int value=0; api.glGetTextureParameteriv(texture,name,&value); return value; };
    const auto base=parameter(0x813c),last=parameter(0x813d),filter=parameter(0x2801);
    if(api.glGetError()!=0 || base<0 || base>13 || last<base)
        { diagnostic="invalid-texture-size-state"; return false; }
    const bool mipmapped=filter==0x2703; // GL_LINEAR_MIPMAP_LINEAR, the captured mip filter.
    for(int level=base;level<=last && level<base+14;++level)
    {
        const auto levelParameter=[&](std::uint32_t name)
            { int value=0; api.glGetTextureLevelParameteriv(texture,level,name,&value); return value; };
        const int width=levelParameter(0x1000),height=levelParameter(0x1001),format=levelParameter(0x1003);
        if(api.glGetError()!=0 || width<=0 || height<=0 || width>8192 || height>8192)
            { diagnostic="invalid-texture-size-level"; return false; }
        const bool floating=format==0x881a || format==0x8814 || format==0x822f || format==0x8230;
        const std::uint64_t bytes=std::uint64_t(width)*std::uint64_t(height)*(floating?16u:4u);
        if(bytes>remainingBytes-readbackBytes)
            { diagnostic="aggregate-texture-byte-limit"; return false; }
        readbackBytes+=bytes;
        if(!mipmapped || (width==1 && height==1)) break;
    }
    return true;
}

// Read the actual sorted forward-alpha draw before its minimum-alpha and
// animation-matrix teardown. No framebuffer color crosses this boundary.
template<class Api>
bool captureAlphaBlendDrawState(Api& api,std::uint32_t program,bool fullbright,
    AlphaBlendDrawState& state,GrassDrawMatrices& matrices,
    std::array<float,16>& textureMatrix,std::size_t paletteSize,
    std::vector<std::uint32_t>& textures,std::vector<std::uint32_t>& samplers,
    std::string& diagnostic,bool skinned=false,bool avatarSkin=false,bool allowRGBOnly=false)
{
    state={}; matrices={}; textures.clear(); samplers.clear(); diagnostic.clear();
    if(!program || !paletteSize || paletteSize>GrassSnapshot::maxTextures)
        { diagnostic="program-or-texture-palette"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glGetIntegerv || !api.glGetBooleanv || !api.glIsEnabled ||
       !api.glActiveTexture || !api.glGetError)
        { diagnostic="missing-state-entry-point"; return false; }
    const auto uniform=[&](const char* name,float* output,bool required=true)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(location<0)
        {
            if(required) diagnostic=std::string("missing-uniform:")+name;
            return !required;
        }
        api.glGetUniformfv(program,location,output);
        if(api.glGetError()!=0)
            { diagnostic=std::string("uniform-query:")+name; return false; }
        return true;
    };
    std::array<float,16> clip{},modelView{},animation{};
    std::array<float,9> normal{{1,0,0,0,1,0,0,0,1}};
    if(avatarSkin && (skinned || fullbright))
        { diagnostic="avatar-alpha-source-policy"; return false; }
    modelView={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    if(!uniform(skinned || avatarSkin?"projection_matrix":"modelview_projection_matrix",clip.data()) ||
       !uniform("modelview_matrix",modelView.data(),!avatarSkin) ||
       !uniform("texture_matrix0",animation.data()) ||
       (!fullbright && !skinned && !avatarSkin && !uniform("normal_matrix",normal.data())) ||
       !uniform("minimum_alpha",&state.minimumAlpha) ||
       !uniform("waterPlane",state.waterPlane.data()) ||
       !uniform("waterSign",&state.waterSign,!avatarSkin)) return false;
    // Shadow-disabled and fullbright variants can optimize this away. Active
    // alphaV variants use the literal linked clip-z offset, not a camera guess.
    if(!uniform("near_clip",&state.nearClip,false)) return false;
    matrices.modelViewProjection=treeClipFromOpenGL(clip);
    matrices.modelView=treeMatrixFromOpenGL(modelView);
    matrices.normalTransform=treeNormalFromOpenGL(normal);
    textureMatrix=treeMatrixFromOpenGL(animation); state.fullbright=fullbright;
    float mirror=0;
    if(!uniform("mirror_flag",&mirror,false)) return false;
    if(!std::isfinite(mirror) || mirror>0)
        { diagnostic="unsupported-mirror-clip"; return false; }
    if(!matrices.valid()) { diagnostic="nonfinite-draw-matrix"; return false; }
    for(float value:textureMatrix) if(!std::isfinite(value))
        { diagnostic="nonfinite-texture-matrix"; return false; }

    constexpr std::uint32_t depthTest=0xb71,blend=0xbe2,cullFace=0xb44,stencilTest=0xb90;
    constexpr std::uint32_t depthFunction=0xb74,depthWriteMask=0xb72;
    constexpr std::uint32_t blendSourceRgb=0x80c9,blendDestinationRgb=0x80c8;
    constexpr std::uint32_t blendSourceAlpha=0x80cb,blendDestinationAlpha=0x80ca;
    constexpr std::uint32_t blendEquationRgb=0x8009,blendEquationAlpha=0x883d;
    const auto integer=[&](std::uint32_t name)
        { int value=0; api.glGetIntegerv(name,&value); return static_cast<std::uint32_t>(value); };
    state.depthTest=api.glIsEnabled(depthTest)!=0;
    state.blendEnabled=api.glIsEnabled(blend)!=0;
    state.depthFunction=integer(depthFunction);
    unsigned char writeDepth=0; api.glGetBooleanv(depthWriteMask,&writeDepth);
    state.depthWrite=writeDepth!=0;
    state.blendSource=integer(blendSourceRgb); state.blendDestination=integer(blendDestinationRgb);
    state.alphaBlendSource=integer(blendSourceAlpha); state.alphaBlendDestination=integer(blendDestinationAlpha);
    state.blendEquationRgb=integer(blendEquationRgb); state.blendEquationAlpha=integer(blendEquationAlpha);
    state.cullMode=AlphaBlendCullMode::None;
    if(api.glIsEnabled(cullFace))
    {
        const auto mode=integer(0xb45);
        if(mode!=0x404 && mode!=0x405)
            { diagnostic="unsupported-cull-face"; return false; }
        state.cullMode=mode==0x405?AlphaBlendCullMode::Back:AlphaBlendCullMode::Front;
    }
    int polygon[2]={}; api.glGetIntegerv(0xb40,polygon);
    // Core profiles return one polygon mode shared by both faces. Only
    // compatibility profiles can return independently selected face modes.
    const auto profile=integer(0x9126); // GL_CONTEXT_PROFILE_MASK
    if(profile&1u) polygon[1]=polygon[0]; // GL_CONTEXT_CORE_PROFILE_BIT
    const auto frontFace=integer(0xb46);
    const bool stencilEnabled=api.glIsEnabled(stencilTest)!=0;
    std::array<unsigned char,4> colorMask{}; api.glGetBooleanv(0xc23,colorMask.data());
    if(api.glGetError()!=0) { diagnostic="raster-state-query"; return false; }
    if(frontFace!=0x901)
        { diagnostic="unsupported-front-face:"+std::to_string(frontFace); return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02)
    {
        diagnostic="unsupported-polygon-mode:front="+std::to_string(polygon[0])+
            ",back="+std::to_string(polygon[1])+",profile="+std::to_string(profile);
        return false;
    }
    if(stencilEnabled) { diagnostic="unsupported-stencil-test"; return false; }
    state.colorWriteMask=static_cast<std::uint8_t>((colorMask[0]?1u:0u)|
        (colorMask[1]?2u:0u)|(colorMask[2]?4u:0u)|(colorMask[3]?8u:0u));
    // Avatar alpha retains its separate indexed-mask contract. Only world
    // callers opt ordinary alpha into RGB7; source defaults remain RGBA15.
    if(!avatarSkin && state.colorWriteMask!=15 && !(allowRGBOnly && state.colorWriteMask==7))
    {
        diagnostic="unsupported-color-mask:";
        for(auto channel:colorMask) diagnostic+=channel?'1':'0';
        return false;
    }
    if(!state.valid()) { diagnostic="unsupported-alpha-blend-state"; return false; }

    constexpr std::uint32_t texture0=0x84c0,activeTexture=0x84e0;
    int original=-1,maxUnits=0;
    api.glGetIntegerv(activeTexture,&original);
    api.glGetIntegerv(0x8b4d,&maxUnits);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0)
        { diagnostic="texture-unit-query"; return false; }
    struct RestoreActive
    {
        Api& api; std::uint32_t original;
        ~RestoreActive() { api.glActiveTexture(original); }
    } restore{api,static_cast<std::uint32_t>(original)};
    std::vector<std::uint32_t> capturedTextures(paletteSize),capturedSamplers(paletteSize);
    const auto diffuse=api.glGetUniformLocation(program,"diffuseMap");
    if(diffuse>=0 && paletteSize!=1)
        { diagnostic="nonindexed-shader-texture-palette"; return false; }
    for(std::size_t index=0;index<paletteSize;++index)
    {
        const auto name=std::string("tex")+std::to_string(index);
        const auto location=diffuse>=0?diffuse:api.glGetUniformLocation(program,name.c_str());
        int unit=-1;
        if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(location<0 || unit<0 || unit>=maxUnits || api.glGetError()!=0)
            { diagnostic=std::string("sampler-unit:")+(diffuse>=0?"diffuseMap":name); return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        int texture=0,sampler=0;
        api.glGetIntegerv(0x8069,&texture); api.glGetIntegerv(0x8919,&sampler);
        if(api.glGetError()!=0 || texture<0 || sampler<0)
            { diagnostic="effective-texture-binding"; return false; }
        // An unused sparse indexed-palette entry can be zero. Its triangles
        // are checked separately before readback, without inventing pixels.
        capturedTextures[index]=static_cast<std::uint32_t>(texture);
        capturedSamplers[index]=static_cast<std::uint32_t>(sampler);
    }
    textures=std::move(capturedTextures); samplers=std::move(capturedSamplers);
    return true;
}

// Ordinary static/rigged alpha uses the same stock point/cone light loop as
// particles, without their volume-normal wrapping. Keep the common state-only
// capture unchanged for shader families which capture their own light packets.
template<class Api>
bool captureSimpleAlphaBlendDrawState(Api& api,std::uint32_t program,bool fullbright,
    AlphaBlendDrawState& state,GrassDrawMatrices& matrices,
    std::array<float,16>& textureMatrix,std::size_t paletteSize,
    std::vector<std::uint32_t>& textures,std::vector<std::uint32_t>& samplers,
    std::string& diagnostic,bool skinned=false,bool avatarSkin=false,bool allowRGBOnly=false)
{
    state={}; matrices={}; textureMatrix={}; textures.clear(); samplers.clear(); diagnostic.clear();
    AlphaBlendDrawState capturedState; GrassDrawMatrices capturedMatrices;
    std::array<float,16> capturedAnimation{};
    std::vector<std::uint32_t> capturedTextures,capturedSamplers;
    if(!captureAlphaBlendDrawState(api,program,fullbright,capturedState,capturedMatrices,
        capturedAnimation,paletteSize,capturedTextures,capturedSamplers,diagnostic,skinned,avatarSkin,allowRGBOnly)) return false;
    if(!fullbright)
    {
        if(!captureAlphaBlendLights(api,program,capturedState.localLights,diagnostic)) return false;
        capturedState.hasLocalLights=true;
    }
    if(!capturedState.valid()) { diagnostic="unsupported-simple-alpha-state"; return false; }
    state=std::move(capturedState); matrices=std::move(capturedMatrices);
    textureMatrix=std::move(capturedAnimation);
    textures=std::move(capturedTextures); samplers=std::move(capturedSamplers);
    return true;
}

// Fullbright and lit shader variants optimize different fog uniforms away.
// Merge only active fields and reject a change within this immutable pass.
template<class Api>
bool captureAlphaBlendAtmosphere(Api& api,std::uint32_t program,
    AlphaBlendAtmosphereParameters& atmosphere,std::uint32_t& activeFields,
    std::string& diagnostic)
{
    if(!program || !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetError)
        { diagnostic="missing-atmosphere-entry-point"; return false; }
    auto candidate=atmosphere; auto fields=activeFields;
    const auto read=[&](const char* name,float* value,unsigned count,unsigned field)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(location<0) return true;
        std::array<float,4> captured{};
        api.glGetUniformfv(program,location,captured.data());
        if(api.glGetError()!=0)
            { diagnostic=std::string("atmosphere-query:")+name; return false; }
        for(unsigned component=0;component<count;++component)
        {
            if(!std::isfinite(captured[component]))
                { diagnostic=std::string("nonfinite-atmosphere:")+name; return false; }
            if((fields&(1u<<field)) && value[component]!=captured[component])
                { diagnostic=std::string("changed-atmosphere:")+name; return false; }
            value[component]=captured[component];
        }
        fields|=1u<<field; return true;
    };
    if(!read("blue_horizon",candidate.blueHorizon.data(),3,0) ||
       !read("haze_horizon",&candidate.hazeHorizon,1,1) ||
       !read("distance_multiplier",&candidate.distanceMultiplier,1,2) ||
       !read("glow",candidate.glow.data(),3,3) ||
       !read("sun_moon_glow_factor",&candidate.sunMoonGlowFactor,1,4) ||
       !read("sky_hdr_scale",&candidate.skyHdrScale,1,5) ||
       !read("waterFogColor",candidate.waterFogColor.data(),4,6) ||
       !read("waterFogDensity",&candidate.waterFogDensity,1,7) ||
       !read("waterFogKS",&candidate.waterFogKS,1,8)) return false;
    if(!candidate.valid()) { diagnostic="invalid-atmosphere-state"; return false; }
    atmosphere=std::move(candidate); activeFields=fields; return true;
}
}
