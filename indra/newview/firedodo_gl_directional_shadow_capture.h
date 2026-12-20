// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_shadow.h"
#include "firedodo_native_tree.h"
#include <string>

namespace firedodo_native
{
// Stock objectSkinV clamps each influence into the linked global array, not
// the current avatar's short CPU palette. A short uniform upload leaves its
// remaining program entries intact, so every effective entry must be owned.
template<class Api>
bool captureDirectionalShadowSkinPalette(Api& api,std::uint32_t program,
    SkinPalette& palette,std::string& diagnostic)
{
    palette.joints.clear(); diagnostic.clear();
    if(!program || !api.glGetProgramiv || !api.glGetActiveUniform ||
       !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetError)
        { diagnostic="missing-shadow-skin-palette-entry-point"; return false; }
    int linked=0,uniformCount=0,nameCapacity=0;
    api.glGetProgramiv(program,0x8b82,&linked); // GL_LINK_STATUS
    api.glGetProgramiv(program,0x8b86,&uniformCount); // GL_ACTIVE_UNIFORMS
    api.glGetProgramiv(program,0x8b87,&nameCapacity); // GL_ACTIVE_UNIFORM_MAX_LENGTH
    if(api.glGetError()!=0 || !linked || uniformCount<=0 || uniformCount>4096 ||
       nameCapacity<=0 || nameCapacity>4096)
        { diagnostic="shadow-skin-palette-program-metadata"; return false; }
    try
    {
        std::vector<char> name(static_cast<std::size_t>(nameCapacity));
        bool found=false;
        for(int index=0;index<uniformCount;++index)
        {
            int length=0,size=0; std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(index),nameCapacity,
                &length,&size,&type,name.data());
            if(api.glGetError()!=0 || length<0 || length>=nameCapacity)
                { diagnostic="shadow-skin-palette-uniform-metadata"; return false; }
            const std::string uniformName(name.data(),static_cast<std::size_t>(length));
            if(uniformName!="matrixPalette" && uniformName!="matrixPalette[0]") continue;
            // Verify the twelve-float query size before reading any matrix.
            if(found || type!=0x8b68 || size!=static_cast<int>(SkinPalette::maxJoints)) // GL_FLOAT_MAT3x4
                { diagnostic="shadow-skin-palette-type-or-extent"; return false; }
            found=true;
        }
        if(!found) { diagnostic="missing-shadow-skin-palette-uniform"; return false; }
        SkinPalette candidate; candidate.joints.reserve(SkinPalette::maxJoints);
        for(std::size_t joint=0;joint<SkinPalette::maxJoints;++joint)
        {
            const auto element=std::string("matrixPalette[")+std::to_string(joint)+"]";
            const int location=api.glGetUniformLocation(program,element.c_str());
            if(api.glGetError()!=0 || location<0)
                { diagnostic="missing-shadow-skin-palette-element:"+std::to_string(joint); return false; }
            std::array<float,12> value{};
            api.glGetUniformfv(program,location,value.data());
            if(api.glGetError()!=0)
                { diagnostic="shadow-skin-palette-query:"+std::to_string(joint); return false; }
            for(float component:value) if(!std::isfinite(component))
                { diagnostic="nonfinite-shadow-skin-palette-element:"+std::to_string(joint); return false; }
            candidate.joints.push_back(skinJointFromOpenGL(value));
        }
        palette=std::move(candidate); return true;
    }
    catch(...)
        { diagnostic="shadow-skin-palette-allocation"; return false; }
}

// Observe the linked stock shader and effective draw state. The only changed
// state is the active texture unit while resolving samplers; RAII restores it.
template<class Api>
bool captureDirectionalShadowDrawState(Api& api,std::uint32_t program,
    DirectionalShadowMask mask,bool rigged,std::size_t paletteSize,
    DirectionalShadowDrawState& state,GrassDrawMatrices& matrices,
    std::array<float,16>& animation,std::vector<std::uint32_t>& textures,
    std::vector<std::uint32_t>& samplers,std::string& diagnostic,float depthUnit=0,
    bool hasClipControl=false,bool hasOffsetClamp=false,Extent expectedExtent={},bool avatar=false)
{
    state={}; matrices={}; animation={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    textures.clear(); samplers.clear(); diagnostic.clear();
    if(!program || !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
        !api.glGetIntegerv || !api.glGetFloatv || !api.glGetDoublev || !api.glGetBooleanv || !api.glIsEnabled ||
        !api.glActiveTexture || !api.glGetError)
        { diagnostic="missing-shadow-state-entry-point"; return false; }
    DirectionalShadowDrawState captured; captured.mask=mask;
    GrassDrawMatrices transform;
    std::array<float,16> clip{},modelView{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}},texture=animation;
    const auto uniform=[&](const char* name,float* values,bool required=true)
    {
        const int location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) { diagnostic=std::string("shadow-uniform-location:")+name; return false; }
        if(location<0) { if(required) diagnostic=std::string("missing-shadow-uniform:")+name; return !required; }
        api.glGetUniformfv(program,location,values);
        if(api.glGetError()!=0) { diagnostic=std::string("shadow-uniform-query:")+name; return false; }
        return true;
    };
    if(!uniform((rigged || avatar)?"projection_matrix":"modelview_projection_matrix",clip.data()) ||
        (!avatar && !uniform("modelview_matrix",modelView.data(),rigged))) return false;
    if(mask!=DirectionalShadowMask::Opaque &&
        (!uniform("minimum_alpha",&captured.minimumAlpha) || !uniform("texture_matrix0",texture.data()))) return false;
    if(avatar && mask!=DirectionalShadowMask::Opaque)
    {
        if(!uniform("shadow_target_width",&captured.shadowTargetWidth)) return false;
        if(mask==DirectionalShadowMask::AvatarBlend)
        {
            std::array<float,4> color{};
            if(!uniform("color",color.data())) return false;
            captured.avatarAlpha=color[3];
        }
    }
    if(mask==DirectionalShadowMask::PbrMask) for(unsigned element=0;element<2;++element)
    {
        const auto name=std::string("texture_base_color_transform[")+std::to_string(element)+"]";
        if(!uniform(name.c_str(),captured.baseColorTransform.data()+element*4)) return false;
    }
    transform.modelViewProjection=treeClipFromOpenGL(clip);
    transform.modelView=treeMatrixFromOpenGL(modelView);
    transform.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    texture=treeMatrixFromOpenGL(texture);
    if(!transform.valid()) { diagnostic="nonfinite-shadow-matrices"; return false; }
    for(float value:texture) if(!std::isfinite(value)) { diagnostic="nonfinite-shadow-animation"; return false; }
    const auto integer=[&](std::uint32_t name) { int value=0; api.glGetIntegerv(name,&value); return value; };
    if(api.glIsEnabled(0x8c89)) { diagnostic="unsupported-shadow-rasterizer-discard"; return false; }
    for(unsigned plane=0;plane<8;++plane) if(api.glIsEnabled(0x3000+plane))
        { diagnostic="unsupported-shadow-user-clip-distance"; return false; }
    if(expectedExtent.width || expectedExtent.height)
    {
        int viewport[4]={}; api.glGetIntegerv(0x0ba2,viewport);
        if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]<=0 || viewport[3]<=0 ||
            static_cast<std::uint32_t>(viewport[2])!=expectedExtent.width ||
            static_cast<std::uint32_t>(viewport[3])!=expectedExtent.height)
            { diagnostic="unsupported-shadow-cropped-viewport"; return false; }
        if(api.glIsEnabled(0x0c11))
        {
            int box[4]={}; api.glGetIntegerv(0x0c10,box);
            if(box[0]>0 || box[1]>0 || static_cast<std::int64_t>(box[0])+box[2]<viewport[2] ||
                static_cast<std::int64_t>(box[1])+box[3]<viewport[3])
                { diagnostic="unsupported-shadow-cropped-scissor"; return false; }
        }
    }
    double range[2]={}; api.glGetDoublev(0x0b70,range);
    if(range[0]!=0 || range[1]!=1 || (hasClipControl &&
        (integer(0x935c)!=0x8ca1 || integer(0x935d)!=0x935e)))
        { diagnostic="unsupported-shadow-depth-range-or-clip-control"; return false; }
    captured.depthTest=api.glIsEnabled(0x0b71)!=0;
    captured.depthClamp=api.glIsEnabled(0x864f)!=0;
    captured.depthFunction=static_cast<std::uint32_t>(integer(0x0b74));
    unsigned char write=0; api.glGetBooleanv(0x0b72,&write); captured.depthWrite=write!=0;
    captured.cullEnabled=api.glIsEnabled(0x0b44)!=0;
    captured.cullFace=static_cast<std::uint32_t>(integer(0x0b45));
    captured.frontFace=static_cast<std::uint32_t>(integer(0x0b46));
    captured.polygonOffsetFill=api.glIsEnabled(0x8037)!=0;
    if(captured.polygonOffsetFill)
    {
        api.glGetFloatv(0x8038,&captured.polygonOffsetFactor);
        api.glGetFloatv(0x2a00,&captured.polygonOffsetUnits);
        captured.polygonOffsetDepthUnit=depthUnit;
        if(hasOffsetClamp)
        {
            float clamp=0; api.glGetFloatv(0x8e1b,&clamp);
            if(clamp!=0) { diagnostic="unsupported-shadow-polygon-offset-clamp"; return false; }
        }
    }
    int polygon[2]={}; api.glGetIntegerv(0x0b40,polygon);
    if(integer(0x9126)&1) polygon[1]=polygon[0];
    if(api.glGetError()!=0) { diagnostic="shadow-raster-query"; return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02 || api.glIsEnabled(0x0b90))
        { diagnostic="unsupported-shadow-polygon-or-stencil"; return false; }
    if(!captured.valid()) { diagnostic="unsupported-shadow-raster-state"; return false; }
    if(mask==DirectionalShadowMask::Opaque)
    {
        state=captured; matrices=std::move(transform); animation=texture; return true;
    }
    if(!paletteSize || paletteSize>DirectionalShadowSnapshot::maxTextures)
        { diagnostic="shadow-texture-palette-limit"; return false; }
    constexpr std::uint32_t texture0=0x84c0;
    const int original=integer(0x84e0),maxUnits=integer(0x8b4d);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
        static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
        { diagnostic="shadow-texture-unit-query"; return false; }
    struct Restore { Api& api; std::uint32_t original; ~Restore(){ api.glActiveTexture(original); } }
        restore{api,static_cast<std::uint32_t>(original)};
    const auto diffuse=api.glGetUniformLocation(program,"diffuseMap");
    if(api.glGetError()!=0) { diagnostic="shadow-sampler-location"; return false; }
    // Tree and nonindexed mask programs use one effective sampler regardless
    // of stale texture-list metadata on their draw info.
    if(diffuse>=0) paletteSize=1;
    if(mask==DirectionalShadowMask::PbrMask && diffuse<0)
        { diagnostic="missing-pbr-shadow-sampler"; return false; }
    std::vector<std::uint32_t> names(paletteSize),objects(paletteSize);
    for(std::size_t index=0;index<paletteSize;++index)
    {
        const auto name=diffuse>=0?std::string("diffuseMap"):std::string("tex")+std::to_string(index);
        const int location=diffuse>=0?diffuse:api.glGetUniformLocation(program,name.c_str());
        if(api.glGetError()!=0) { diagnostic="shadow-sampler-location:"+name; return false; }
        // An indexed metadata slot can be unused by every actual triangle.
        // Preserve its absent binding; the owned geometry split admits only
        // referenced slots and requires a genuine image for each of them.
        if(location<0 && diffuse<0) continue;
        int unit=-1; if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(location<0 || unit<0 || unit>=maxUnits || api.glGetError()!=0)
            { diagnostic="shadow-sampler-unit:"+name; return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        const int image=integer(0x8069),sampler=integer(0x8919);
        if(api.glGetError()!=0 || image<0 || (diffuse>=0 && !image) || sampler<0)
            { diagnostic="shadow-texture-binding:"+name; return false; }
        names[index]=static_cast<std::uint32_t>(image); objects[index]=static_cast<std::uint32_t>(sampler);
    }
    state=captured; matrices=std::move(transform); animation=texture;
    textures=std::move(names); samplers=std::move(objects); return true;
}
}
