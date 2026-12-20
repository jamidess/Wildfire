// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_legacy_material.h"
#include "firedodo_native_tree.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace firedodo_native
{
// Resolve the state of the draw that actually reached GL. All matrices and
// textures are queried before LLDrawPoolMaterials resets its texture matrix.
// Inactive normal/specular samplers are deliberately never queried.
template<class Api>
bool captureLegacyMaterialDrawState(Api& api, std::uint32_t program,
    bool skinned, bool hasNormalMap, bool hasSpecularMap,
    LegacyMaterialAlphaMode alphaMode, LegacyMaterialMaterial& material,
    GrassDrawMatrices& matrices, std::array<float,16>& textureMatrix,
    std::array<std::uint32_t,3>& textures, std::array<std::uint32_t,3>& samplers,
    std::string& diagnostic)
{
    material={}; matrices={}; textures={}; samplers={}; diagnostic.clear();
    if(!program) { diagnostic="missing-program"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glGetIntegerv || !api.glActiveTexture || !api.glGetError)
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
    std::array<float,9> normal{};
    if(!uniform(skinned?"projection_matrix":"modelview_projection_matrix",clip.data()) ||
       !uniform("modelview_matrix",modelView.data()) ||
       (!skinned && !uniform("normal_matrix",normal.data())) ||
       !uniform("texture_matrix0",animation.data())) return false;
    matrices.modelViewProjection=treeClipFromOpenGL(clip);
    matrices.modelView=treeMatrixFromOpenGL(modelView);
    if(!skinned) matrices.normalTransform=treeNormalFromOpenGL(normal);
    textureMatrix=treeMatrixFromOpenGL(animation);
    material.hasNormalMap=hasNormalMap; material.hasSpecularMap=hasSpecularMap;
    material.alphaMode=alphaMode;
    if(!uniform("specular_color",material.specularColor.data()) ||
       !uniform("env_intensity",&material.envIntensity) ||
       !uniform("emissive_brightness",&material.emissiveBrightness) ||
       (alphaMode==LegacyMaterialAlphaMode::AlphaMask &&
        !uniform("minimum_alpha",&material.minimumAlpha))) return false;
    float mirrorFlag=0;
    if(!uniform("mirror_flag",&mirrorFlag,false)) return false;
    if(!std::isfinite(mirrorFlag) || mirrorFlag>0)
        { diagnostic="unsupported-mirror-clip"; return false; }

    constexpr std::uint32_t activeTexture=0x84e0,texture0=0x84c0;
    constexpr std::uint32_t maxTextureUnits=0x8b4d,textureBinding2D=0x8069;
    constexpr std::uint32_t samplerBinding=0x8919;
    int active=0,maxUnits=0;
    api.glGetIntegerv(activeTexture,&active);
    api.glGetIntegerv(maxTextureUnits,&maxUnits);
    if(api.glGetError()!=0 || active<static_cast<int>(texture0) || maxUnits<=0)
        { diagnostic="texture-unit-query"; return false; }
    struct RestoreActive
    {
        Api& api; int active;
        ~RestoreActive() { api.glActiveTexture(static_cast<std::uint32_t>(active)); }
    } restore{api,active};
    const std::array<const char*,3> names{{"diffuseMap","bumpMap","specularMap"}};
    for(std::size_t role=0;role<3;++role)
    {
        if((role==1 && !hasNormalMap) || (role==2 && !hasSpecularMap)) continue;
        const auto location=api.glGetUniformLocation(program,names[role]);
        int unit=-1;
        if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(location<0 || unit<0 || unit>=maxUnits || api.glGetError()!=0)
            { diagnostic=std::string("sampler-unit:")+names[role]; return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        int texture=0,sampler=0;
        api.glGetIntegerv(textureBinding2D,&texture);
        api.glGetIntegerv(samplerBinding,&sampler);
        if(api.glGetError()!=0 || texture<=0)
            { diagnostic=std::string("effective-binding:")+names[role]; return false; }
        textures[role]=static_cast<std::uint32_t>(texture);
        samplers[role]=static_cast<std::uint32_t>(sampler);
    }
    if(!matrices.valid()) { diagnostic="nonfinite-draw-matrix"; return false; }
    return true;
}
}
