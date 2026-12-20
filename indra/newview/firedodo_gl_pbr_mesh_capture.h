// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_mesh.h"
#include "firedodo_native_tree.h"
#include <array>
#include <string>

namespace firedodo_native
{
// Read the program state that actually drew an opaque or alpha-mask PBR batch.
// pushGLTFBatch's texture-matrix teardown changes the engine matrix, but the
// uploaded GL uniform still contains this draw's animation until the next draw.
// Texture names come from its sampler uniforms, including bindFast fallbacks.
template<class Api>
bool capturePbrMeshDrawState(Api& api, GLuint program, bool doubleSided,
    bool hasEmissive, PbrMeshMaterial& material, GrassDrawMatrices& matrices,
    std::array<float,16>& textureMatrix, std::array<GLuint,4>& textures,
    std::array<GLuint,4>& samplers, std::string& diagnostic, bool skinned=false)
{
    material={}; matrices={}; textures={}; samplers={}; diagnostic.clear();
    if(!program) { diagnostic="missing-program"; return false; }
    const auto uniform=[&](const char* name,float* output)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(location<0) { diagnostic=std::string("missing-uniform:")+name; return false; }
        api.glGetUniformfv(program,location,output);
        if(api.glGetError()!=GL_NO_ERROR)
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
    material.doubleSided=doubleSided;
    material.emissiveEnabled=hasEmissive;
    if(!uniform("metallicFactor",&material.metallicFactor) ||
       !uniform("roughnessFactor",&material.roughnessFactor) ||
       !uniform("minimum_alpha",&material.minimumAlpha)) return false;
    if(hasEmissive && !uniform("emissiveColor",material.emissiveColor.data())) return false;
    const std::array<const char*,4> transforms{{"texture_base_color_transform",
        "texture_normal_transform","texture_metallic_roughness_transform",
        "texture_emissive_transform"}};
    for(std::size_t role=0;role<(hasEmissive?4u:3u);++role)
        for(unsigned element=0;element<2;++element)
        {
            const auto name=std::string(transforms[role])+"["+std::to_string(element)+"]";
            // glGetUniformfv reads one array element; do not assume [0] writes
            // both packed vec4s (or that driver uniform locations are adjacent).
            if(!uniform(name.c_str(),material.textureTransforms[role].data()+element*4))
                return false;
        }
    GLint active=0,maxUnits=0;
    api.glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    api.glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maxUnits);
    if(api.glGetError()!=GL_NO_ERROR || maxUnits<=0)
        { diagnostic="texture-unit-query"; return false; }
    struct RestoreActive
    {
        Api& api; GLint active;
        ~RestoreActive() { api.glActiveTexture(static_cast<GLenum>(active)); }
    } restore{api,active};
    const std::array<const char*,4> samplerNames{{"diffuseMap","bumpMap","specularMap","emissiveMap"}};
    for(std::size_t role=0;role<(hasEmissive?4u:3u);++role)
    {
        const auto location=api.glGetUniformLocation(program,samplerNames[role]);
        GLint unit=-1;
        if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(location<0 || unit<0 || unit>=maxUnits || api.glGetError()!=GL_NO_ERROR)
            { diagnostic=std::string("sampler-unit:")+samplerNames[role]; return false; }
        api.glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
        GLint texture=0,sampler=0;
        api.glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
        api.glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
        if(api.glGetError()!=GL_NO_ERROR || !texture)
            { diagnostic=std::string("effective-binding:")+samplerNames[role]; return false; }
        textures[role]=static_cast<GLuint>(texture);
        samplers[role]=static_cast<GLuint>(sampler);
    }
    if(!hasEmissive)
    {
        // This compiled shader writes no emissive attachment. A finite owned
        // base image is an unused descriptor for the native zero-emissive draw.
        material.emissiveColor={{0,0,0}};
        textures[3]=textures[0]; samplers[3]=samplers[0];
    }
    if(!matrices.valid()) { diagnostic="nonfinite-draw-matrix"; return false; }
    return true;
}
}
