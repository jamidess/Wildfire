// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <GL/gl.h>
#include <GL/glext.h>
#include "../firedodo_gl_pbr_mesh_capture.h"
#include <map>
#include <string>

namespace firedodo_native_test
{
struct MeshUniformMock
{
    struct Uniform { GLint location=0; std::vector<float> floats; GLint integer=0; };
    std::map<std::string,Uniform> uniforms;
    std::map<GLint,std::string> locations;
    GLint active=GL_TEXTURE0+7,maxUnits=16;
    std::array<GLint,16> textures{},samplers{};
    GLenum error=GL_NO_ERROR;
    unsigned reads=0,activations=0,emissiveQueries=0;
    const char* errorUniform=nullptr;
    MeshUniformMock()
    {
        const auto add=[&](std::string name,GLint location,std::vector<float> values,GLint integer=0)
        {
            locations[location]=name; uniforms[name]={location,std::move(values),integer};
        };
        const std::vector<float> matrix{1,2,3,4, 5,6,7,8, 9,10,11,12, 13,14,15,16};
        add("modelview_projection_matrix",1,matrix); add("modelview_matrix",3,matrix);
        add("projection_matrix",9,{2,0,0,0, 0,3,0,0, 0,0,4,0, 0,0,5,1});
        add("normal_matrix",5,{1,2,3,4,5,6,7,8,9}); add("texture_matrix0",7,matrix);
        add("metallicFactor",11,{.37f}); add("roughnessFactor",13,{.61f});
        add("minimum_alpha",17,{-1}); add("emissiveColor",19,{2,.5f,.75f});
        const std::array<const char*,4> roles{{"texture_base_color_transform","texture_normal_transform",
            "texture_metallic_roughness_transform","texture_emissive_transform"}};
        const std::array<const char*,4> maps{{"diffuseMap","bumpMap","specularMap","emissiveMap"}};
        const std::array<GLint,4> units{{3,11,1,8}};
        for(unsigned role=0;role<4;++role)
        {
            add(std::string(roles[role])+"[0]",31+static_cast<GLint>(role)*40,
                {1.f+role*.1f,-.5f-role*.05f,.13f+role*.09f,.21f});
            add(std::string(roles[role])+"[1]",48+static_cast<GLint>(role)*40,
                {.2f+role*.07f,-.3f+role*.04f,.32f,.43f});
            add(maps[role],211+static_cast<GLint>(role)*7,{},units[role]);
            textures[units[role]]=503+static_cast<GLint>(role)*13;
            samplers[units[role]]=role==2?29:0;
        }
    }
    GLint glGetUniformLocation(GLuint program,const char* name)
    {
        require(program==97,"PBR capture reads the program that issued the draw");
        if(std::string(name).find("emissive")!=std::string::npos) ++emissiveQueries;
        const auto found=uniforms.find(name); return found==uniforms.end()?-1:found->second.location;
    }
    void glGetUniformfv(GLuint program,GLint location,float* out)
    {
        require(program==97 && locations.count(location)==1,"PBR capture valid float uniform location");
        const auto& name=locations[location]; const auto& uniform=uniforms.at(name);
        require(!uniform.floats.empty(),"PBR capture float uniform uses exact type");
        // Exactly one array element is written, regardless of nonadjacent locations.
        std::copy(uniform.floats.begin(),uniform.floats.end(),out); ++reads;
        if(errorUniform && name==errorUniform) error=GL_INVALID_OPERATION;
    }
    void glGetUniformiv(GLuint program,GLint location,GLint* out)
    {
        require(program==97 && locations.count(location)==1,"PBR capture valid integer sampler location");
        const auto& uniform=uniforms.at(locations[location]); require(uniform.floats.empty(),"PBR capture sampler uses exact type");
        *out=uniform.integer;
    }
    void glGetIntegerv(GLenum name,GLint* out)
    {
        if(name==GL_ACTIVE_TEXTURE) *out=active;
        else if(name==GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS) *out=maxUnits;
        else
        {
            const auto unit=static_cast<unsigned>(active-GL_TEXTURE0); require(unit<textures.size(),"PBR capture active unit valid");
            if(name==GL_TEXTURE_BINDING_2D) *out=textures[unit];
            else { require(name==GL_SAMPLER_BINDING,"PBR capture known texture query"); *out=samplers[unit]; }
        }
    }
    void glActiveTexture(GLenum unit) { active=static_cast<GLint>(unit); ++activations; }
    GLenum glGetError() { const auto old=error; error=GL_NO_ERROR; return old; }
};
inline void runPbrMeshDrawCapture()
{
    MeshUniformMock api; PbrMeshMaterial material; GrassDrawMatrices matrices;
    std::array<float,16> animation{}; std::array<GLuint,4> textures{},samplers{}; std::string diagnostic;
    const auto capture=[&](bool emissive=true,bool skinned=false)
        { return capturePbrMeshDrawState(api,97,true,emissive,material,matrices,animation,textures,samplers,diagnostic,skinned); };
    const auto active=api.active;
    require(capture() && api.active==active && diagnostic.empty(),"actual PBR draw capture restores original active unit");
    require(textures==std::array<GLuint,4>{{503,516,529,542}} && samplers==std::array<GLuint,4>{{0,0,29,0}},
        "PBR capture uses effective shuffled sampler units including default texture names and sampler objects");
    require(material.doubleSided && material.emissiveEnabled && material.minimumAlpha==-1 && material.metallicFactor==.37f &&
        material.roughnessFactor==.61f && material.emissiveColor==MeshV3{{2,.5f,.75f}},"PBR capture retains actual signed alpha/material uniforms");
    require(animation==std::array<float,16>{{1,5,9,13,2,6,10,14,3,7,11,15,4,8,12,16}} &&
        matrices.modelView==animation && matrices.normalTransform==std::array<float,12>{{1,4,7,0,2,5,8,0,3,6,9,0}} &&
        matrices.modelViewProjection[8]==3.5f && matrices.modelViewProjection[11]==15.5f,
        "PBR capture transposes actual GL columns and converts clip depth independently");
    for(unsigned role=0;role<4;++role)
    {
        const auto& transform=material.textureTransforms[role];
        require(transform[0]==1.f+role*.1f && transform[1]==-.5f-role*.05f && transform[2]==.13f+role*.09f &&
            transform[4]==.2f+role*.07f && transform[5]==-.3f+role*.04f && transform[7]==.43f,
            "PBR capture reads both packed vec4 uniform elements at noncontiguous locations");
    }
    api=MeshUniformMock(); api.uniforms.erase("normal_matrix");
    api.uniforms.erase("modelview_projection_matrix");
    api.uniforms["minimum_alpha"].floats[0]=.45f;
    require(capture(true,true) && api.active==active && material.minimumAlpha==.45f &&
        matrices.modelViewProjection==std::array<float,16>{{2,0,0,0,0,3,0,0,0,0,2,3,0,0,0,1}} &&
        matrices.modelView==animation && matrices.normalTransform==std::array<float,12>{} &&
        matrices.skin.joints.empty(),
        "rigged alpha-mask capture uses converted projection and modelView without static normal/MVP uniforms; caller owns actual palette");
    api.uniforms.erase("projection_matrix");
    require(!capture(true,true) && diagnostic=="missing-uniform:projection_matrix" && api.active==active,
        "rigged PBR capture never guesses static clip transform when projection is unavailable");
    api=MeshUniformMock(); api.uniforms["projection_matrix"].floats[0]=std::numeric_limits<float>::quiet_NaN();
    require(!capture(true,true) && diagnostic=="nonfinite-draw-matrix" && api.active==active,
        "rigged PBR capture rejects nonfinite actual projection and restores texture unit");
    api=MeshUniformMock();
    api.uniforms.erase("emissiveColor"); api.uniforms.erase("emissiveMap");
    api.uniforms.erase("texture_emissive_transform[0]"); api.uniforms.erase("texture_emissive_transform[1]");
    api.emissiveQueries=0;
    require(capture(false) && !material.emissiveEnabled && material.emissiveColor==MeshV3{{0,0,0}} &&
        api.emissiveQueries==0 && textures[3]==textures[0] && samplers[3]==samplers[0] && api.active==active,
        "optimized no-emissive permutation ignores unavailable uniforms and retains unused owned descriptor");
    api=MeshUniformMock(); api.textures[1]=0;
    require(!capture() && diagnostic=="effective-binding:specularMap" && api.active==active,
        "PBR capture missing effective texture restores active unit on failure");
    api=MeshUniformMock(); api.uniforms["bumpMap"].integer=16;
    require(!capture() && diagnostic=="sampler-unit:bumpMap" && api.active==active,
        "PBR capture out-of-range sampler unit fails and restores state after previous unit");
    api=MeshUniformMock(); api.uniforms["normal_matrix"].floats[0]=std::numeric_limits<float>::quiet_NaN();
    require(!capture() && diagnostic=="nonfinite-draw-matrix" && api.active==active,
        "PBR capture nonfinite uniform matrix fails after restoring touched texture state");
    api=MeshUniformMock(); api.errorUniform="texture_normal_transform[1]";
    require(!capture() && diagnostic=="uniform-query:texture_normal_transform[1]" && api.active==active,
        "PBR capture float uniform query error fails before changing texture state");
    api=MeshUniformMock(); api.uniforms.erase("texture_normal_transform[1]");
    require(!capture() && diagnostic=="missing-uniform:texture_normal_transform[1]" && api.active==active,
        "PBR capture missing second transform uniform never guesses adjacent driver locations");
    require(!capturePbrMeshDrawState(api,0,false,true,material,matrices,animation,textures,samplers,diagnostic) &&
        diagnostic=="missing-program","PBR capture missing bound program rejects");
    std::cout<<"[PASS] Static/rigged PBR GL capture: actual per-draw uniforms, rigged projection/modelView, noncontiguous packed arrays, effective texture/sampler units, matrix transpose/depth, signed mask alpha, active-unit restoration and optimized emissive permutations"<<std::endl;
}
}
