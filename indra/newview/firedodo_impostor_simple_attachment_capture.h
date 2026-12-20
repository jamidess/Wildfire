// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_simple_attachment_proof.h"
#include "firedodo_gl_impostor_indexed_bindings.h"
#include "firedodo_native_avatar.h"
#include "firedodo_native_tree.h"
#include "lldrawpool.h"
#include "llface.h"
#include "llglslshader.h"
#include "llspatialpartition.h"
#include "llviewershadermgr.h"
#include "llviewertexture.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_impostor_viewer_detail
{
struct FiredodoIndexedAttachmentPalette
{
    std::array<LLViewerTexture*,2> expected{};
    std::array<GLuint,2> images{},samplers{};
    std::array<GLint,2> units{{-1,-1}};
};

// Observe the completed static diffuseIndexedV/F invocation. Indexed ownership
// is opt-in and supplied by the separately frozen face/selector proof. COLOR4U
// alpha retains the stock specular/env meaning. Only the active texture unit is
// temporarily changed, then restored before pixel ownership begins.
inline bool captureSimpleAttachmentState(LLDrawInfo& draw,firedodo_native::AvatarDrawState& state,
    firedodo_native::GrassDrawMatrices& pose,std::array<float,16>& animation,
    GLuint& texture,GLuint& sampler,std::string& diagnostic,bool alphaMask=false,
    FiredodoIndexedAttachmentPalette* indexed=nullptr)
{
    using namespace firedodo_native;
    state={}; state.scope=AvatarDrawScope::ImpostorGeneration; state.minimumAlpha=0.f;
    pose={}; animation={}; texture=0; sampler=0;
    if(indexed) {indexed->images={}; indexed->samplers={}; indexed->units={{-1,-1}};}
    const auto reject=[&](const char* reason){diagnostic=reason; return false;};
    auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    if(shader!=(alphaMask?&gDeferredDiffuseAlphaMaskProgram:&gDeferredDiffuseProgram) || !shader->mProgramObject ||
       shader->mDefines.find("HAS_SKIN")!=shader->mDefines.end() || !glGetActiveUniform || !glGetVertexAttribPointerv)
        return reject("simple-attachment-static-program");
    if(indexed) {
        if(shader->mFeatures.mIndexedTextureChannels<2 || draw.mTextureList.size()!=2 ||
           !indexed->expected[0] || !indexed->expected[1] || indexed->expected[0]==indexed->expected[1] ||
           draw.mTextureList[0].get()!=indexed->expected[0] || draw.mTextureList[1].get()!=indexed->expected[1])
            return reject("simple-attachment-indexed-palette-proof");
    }
    GLint current=0,linked=0,uniforms=0,capacity=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    glGetProgramiv(shader->mProgramObject,GL_LINK_STATUS,&linked);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORMS,&uniforms);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORM_MAX_LENGTH,&capacity);
    if(glGetError()!=GL_NO_ERROR || current!=static_cast<GLint>(shader->mProgramObject) || !linked ||
       uniforms<=0 || uniforms>16384 || capacity<=0 || capacity>4096) return reject("simple-attachment-linked-program");
    const std::array<const char*,6> names{{"modelview_projection_matrix","modelview_matrix","normal_matrix","texture_matrix0","tex0","minimum_alpha"}};
    const std::array<GLenum,6> types{{GL_FLOAT_MAT4,GL_FLOAT_MAT4,GL_FLOAT_MAT3,GL_FLOAT_MAT4,GL_SAMPLER_2D,GL_FLOAT}};
    const std::size_t required=alphaMask?6u:5u;
    std::array<bool,6> found{}; std::vector<char> name(static_cast<std::size_t>(capacity));
    for(GLint at=0;at<uniforms;++at) {
        GLsizei length=0; GLint count=0; GLenum type=0;
        glGetActiveUniform(shader->mProgramObject,at,capacity,&length,&count,&type,name.data());
        if(glGetError()!=GL_NO_ERROR || length<0 || length>=capacity) return reject("simple-attachment-uniform-reflection");
        for(std::size_t role=0;role<required;++role) if(std::string(name.data(),length)==names[role]) {
            if(found[role] || count!=1 || type!=types[role]) return reject("simple-attachment-uniform-layout");
            found[role]=true;
        }
    }
    if(std::find(found.begin(),found.begin()+required,false)!=found.begin()+required) return reject("simple-attachment-required-uniform");
    const auto uniform=[&](const char* name,float* out,std::size_t count,bool required=true) {
        const GLint location=glGetUniformLocation(shader->mProgramObject,name);
        if(glGetError()!=GL_NO_ERROR) return false;
        if(location<0) return !required;
        std::array<float,16> values{}; glGetUniformfv(shader->mProgramObject,location,values.data());
        if(glGetError()!=GL_NO_ERROR || !std::all_of(values.begin(),values.begin()+count,[](float v){return std::isfinite(v);})) return false;
        std::copy_n(values.begin(),count,out); return true;
    };
    std::array<float,16> mvp{},mv{},uv{}; std::array<float,9> normal{}; float mirror=0,planar=0;
    if(!uniform(names[0],mvp.data(),16) || !uniform(names[1],mv.data(),16) || !uniform(names[2],normal.data(),9) ||
       !uniform(names[3],uv.data(),16) || !uniform("mirror_flag",&mirror,1,false) ||
       !uniform("has_planar_mirror",&planar,1,false) || mirror>0 || planar!=0) return reject("simple-attachment-effective-matrices");
    pose.modelViewProjection=treeClipFromOpenGL(mvp); pose.modelView=treeMatrixFromOpenGL(mv);
    pose.normalTransform=treeNormalFromOpenGL(normal); animation=treeMatrixFromOpenGL(uv);
    if(alphaMask) {
        float minimum=0.f;
        if(!uniform("minimum_alpha",&minimum,1) || !firedodoImpostorAlphaMaskCutoffMatches(minimum,draw.mAlphaMaskCutoff))
            return reject("alpha-mask-attachment-effective-cutoff-mismatch");
        state.minimumAlpha=minimum;
    }

    auto* buffer=draw.mVertexBuffer.get(); GLint vertexBuffer=0,indexBuffer=0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&vertexBuffer); glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&indexBuffer);
    if(!buffer || vertexBuffer<=0 || indexBuffer<=0 || static_cast<U32>(vertexBuffer)!=LLVertexBuffer::sGLRenderBuffer ||
       static_cast<U32>(indexBuffer)!=LLVertexBuffer::sGLRenderIndices) return reject("simple-attachment-effective-buffer");
    struct Attribute { const char* name; LLVertexBuffer::AttributeType kind; GLint size; GLenum type; bool normalized,integer; };
    const std::array<Attribute,5> attributes{{
        {"position",LLVertexBuffer::TYPE_VERTEX,3,GL_FLOAT,false,false},
        {"normal",LLVertexBuffer::TYPE_NORMAL,3,GL_FLOAT,false,false},
        {"texcoord0",LLVertexBuffer::TYPE_TEXCOORD0,2,GL_FLOAT,false,false},
        {"diffuse_color",LLVertexBuffer::TYPE_COLOR,4,GL_UNSIGNED_BYTE,true,false},
        {"texture_index",LLVertexBuffer::TYPE_TEXTURE_INDEX,1,GL_UNSIGNED_INT,false,true}}};
    for(const auto& attribute:attributes) {
        // The explicit indexed helper below observes this exact integer layout
        // together with its linked sampler palette; it cannot use the legacy
        // single-channel optimized-away selector exception.
        if(indexed && attribute.integer) continue;
        const GLint location=glGetAttribLocation(shader->mProgramObject,attribute.name);
        if(location<0 && attribute.integer && shader->mFeatures.mIndexedTextureChannels==1) continue;
        GLint enabled=0,bound=0,size=0,type=0,stride=0,normalized=0,integer=0,divisor=0; void* pointer=nullptr;
        if(location<0) return reject("simple-attachment-active-attribute");
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_ENABLED,&enabled);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING,&bound);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_SIZE,&size);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_TYPE,&type);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_STRIDE,&stride);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_NORMALIZED,&normalized);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_INTEGER,&integer);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_DIVISOR,&divisor);
        glGetVertexAttribPointerv(location,GL_VERTEX_ATTRIB_ARRAY_POINTER,&pointer);
        if(glGetError()!=GL_NO_ERROR || !enabled || bound!=vertexBuffer || size!=attribute.size ||
           type!=static_cast<GLint>(attribute.type) || stride!=static_cast<GLint>(LLVertexBuffer::sTypeSize[attribute.kind]) ||
           (normalized!=0)!=attribute.normalized || (integer!=0)!=attribute.integer || divisor ||
           reinterpret_cast<std::uintptr_t>(pointer)!=buffer->getOffset(attribute.kind)) return reject("simple-attachment-attribute-layout");
    }
    GLboolean write=GL_FALSE; glGetBooleanv(GL_DEPTH_WRITEMASK,&write);
    state.depthTest=glIsEnabled(GL_DEPTH_TEST)!=0; state.depthWrite=write!=0;
    GLint depth=0,cull=0,front=0,polygon[2]={},profile=0;
    glGetIntegerv(GL_DEPTH_FUNC,&depth); glGetIntegerv(GL_CULL_FACE_MODE,&cull); glGetIntegerv(GL_FRONT_FACE,&front);
    state.depthFunction=depth; state.cullEnabled=glIsEnabled(GL_CULL_FACE)!=0; state.cullFace=cull; state.frontFace=front;
    glGetIntegerv(GL_POLYGON_MODE,polygon); glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
    if(profile&GL_CONTEXT_CORE_PROFILE_BIT) polygon[1]=polygon[0];
    for(unsigned plane=0;plane<4;++plane) {
        state.blends[plane].enabled=glIsEnabledi(GL_BLEND,plane)!=0;
        state.blendEnabled|=state.blends[plane].enabled;
        GLboolean mask[4]={}; glGetBooleani_v(GL_COLOR_WRITEMASK,plane,mask); state.colorWriteMasks[plane]=0;
        for(unsigned channel=0;channel<4;++channel) if(mask[channel]) state.colorWriteMasks[plane]|=1u<<channel;
    }
    if(glGetError()!=GL_NO_ERROR || !state.valid() || !state.depthTest || !state.depthWrite || depth!=GL_LEQUAL ||
       state.blendEnabled || glIsEnabled(GL_STENCIL_TEST) || polygon[0]!=GL_FILL || polygon[1]!=GL_FILL ||
       state.colorWriteMasks[0]!=15 || state.colorWriteMasks[1]!=15 || state.colorWriteMasks[2]!=15)
        return reject("simple-attachment-effective-raster");
    if(indexed) {
        struct Api {
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
            decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
            decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
            decltype(::glGetAttribLocation) glGetAttribLocation=::glGetAttribLocation;
            decltype(::glGetVertexAttribiv) glGetVertexAttribiv=::glGetVertexAttribiv;
            decltype(::glGetVertexAttribPointerv) glGetVertexAttribPointerv=::glGetVertexAttribPointerv;
            decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
            decltype(&::glGetError) glGetError=&::glGetError;
        } api;
        const ImpostorIndexedSelectorLayout layout{static_cast<std::uint32_t>(vertexBuffer),
            static_cast<int>(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXTURE_INDEX]),
            buffer->getOffset(LLVertexBuffer::TYPE_TEXTURE_INDEX)};
        const std::array<std::uint32_t,2> expected{{indexed->expected[0]->getTexName(),indexed->expected[1]->getTexName()}};
        ImpostorIndexedBindings observed;
        if(!captureImpostorIndexedBindings(api,shader->mProgramObject,layout,expected,observed,diagnostic)) return false;
        if(!pose.valid()) return reject("simple-attachment-indexed-effective-pose");
        indexed->images=observed.images; indexed->samplers=observed.samplers; indexed->units=observed.units;
        texture=indexed->images[0]; sampler=indexed->samplers[0]; return true;
    }
    GLint original=0,maxUnits=0,unit=-1; glGetIntegerv(GL_ACTIVE_TEXTURE,&original); glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maxUnits);
    const GLint location=glGetUniformLocation(shader->mProgramObject,"tex0");
    if(location>=0) glGetUniformiv(shader->mProgramObject,location,&unit);
    if(glGetError()!=GL_NO_ERROR || original<GL_TEXTURE0 || original-GL_TEXTURE0>=maxUnits || unit<0 || unit>=maxUnits)
        return reject("simple-attachment-sampler-selector");
    struct Restore { GLint original; bool done=false; ~Restore(){if(!done) glActiveTexture(original);} } restore{original};
    glActiveTexture(GL_TEXTURE0+unit);
    GLint image=0,selectedSampler=0; glGetIntegerv(GL_TEXTURE_BINDING_2D,&image); glGetIntegerv(GL_SAMPLER_BINDING,&selectedSampler);
    if(glGetError()!=GL_NO_ERROR || image<=0 || selectedSampler<0 || !draw.mTexture ||
       draw.mTexture->getTexName()!=static_cast<GLuint>(image)) return reject("simple-attachment-effective-material");
    texture=image; sampler=selectedSampler;
    glActiveTexture(original); restore.done=true;
    return glGetError()==GL_NO_ERROR && pose.valid();
}
}
