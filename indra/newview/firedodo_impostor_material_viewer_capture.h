// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_mesh_viewer_capture.h"
#include "firedodo_impostor_material_source_capture.h"
#include "firedodo_impostor_material_source_stream.h"
#include "firedodo_gl_pbr_mesh_capture.h"
#include "llfetchedgltfmaterial.h"

namespace firedodo_impostor_viewer_detail
{
// The PBR program has no diffuse palette selector. Require its original
// COLOR4U and tangent/weight streams, including the actual bound VBO layout.
inline bool impostorMaterialVertexLayout(LLDrawInfo& draw,bool rigged,std::string& diagnostic)
{
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
    auto* buffer=draw.mVertexBuffer.get();auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    if(!buffer || !shader || !glGetAttribLocation || !glGetVertexAttribiv || !glGetVertexAttribPointerv)
        return reject("material-source-attribute-api");
    GLint vertex=0,element=0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&vertex);glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&element);
    if(glGetError()!=GL_NO_ERROR || vertex<=0 || element<=0 || U32(vertex)!=LLVertexBuffer::sGLRenderBuffer ||
       U32(element)!=LLVertexBuffer::sGLRenderIndices)return reject("material-source-effective-buffer");
    struct Attribute {const char* name;LLVertexBuffer::AttributeType kind;GLint size;GLenum type;bool normalized;};
    const std::array<Attribute,6> attributes{{
        {"position",LLVertexBuffer::TYPE_VERTEX,3,GL_FLOAT,false},
        {"normal",LLVertexBuffer::TYPE_NORMAL,3,GL_FLOAT,false},
        {"texcoord0",LLVertexBuffer::TYPE_TEXCOORD0,2,GL_FLOAT,false},
        {"diffuse_color",LLVertexBuffer::TYPE_COLOR,4,GL_UNSIGNED_BYTE,true},
        {"tangent",LLVertexBuffer::TYPE_TANGENT,4,GL_FLOAT,false},
        {"weight4",LLVertexBuffer::TYPE_WEIGHT4,4,GL_FLOAT,false}}};
    for(const auto& attribute:attributes) {
        if(attribute.kind==LLVertexBuffer::TYPE_WEIGHT4 && !rigged)continue;
        const auto location=glGetAttribLocation(shader->mProgramObject,attribute.name);
        if(location<0 || !buffer->hasDataType(attribute.kind))return reject("material-source-active-attribute");
        GLint enabled=0,bound=0,size=0,type=0,stride=0,normalized=0,integer=0,divisor=0;void* pointer=nullptr;
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_ENABLED,&enabled);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING,&bound);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_SIZE,&size);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_TYPE,&type);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_STRIDE,&stride);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_NORMALIZED,&normalized);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_INTEGER,&integer);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_DIVISOR,&divisor);
        glGetVertexAttribPointerv(location,GL_VERTEX_ATTRIB_ARRAY_POINTER,&pointer);
        if(glGetError()!=GL_NO_ERROR || enabled!=1 || bound!=vertex || size!=attribute.size || type!=GLint(attribute.type) ||
           stride!=GLint(LLVertexBuffer::sTypeSize[attribute.kind]) || (normalized!=0)!=attribute.normalized || integer || divisor ||
           reinterpret_cast<std::uintptr_t>(pointer)!=buffer->getOffset(attribute.kind))return reject("material-source-attribute-layout");
    }
    return true;
}
inline bool impostorMaterialImageOwner(LLViewerTexture* owner,GLuint image,std::string& diagnostic)
{
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
    if(!owner || !image || !owner->hasGLTexture() || !owner->getGLTexture() ||
       owner->getGLTexture()->getTexName()!=image || owner->getTexName()!=image)
        return reject("material-source-effective-role-owner");
    for(auto* character:LLCharacter::sInstances)if(auto* avatar=dynamic_cast<LLVOAvatar*>(character)) {
        if(image==avatar->mImpostor.getDepth())return reject("material-source-role-is-impostor-depth");
        for(unsigned plane=0;plane<avatar->mImpostor.getNumTextures();++plane)
            if(image==avatar->mImpostor.getTexture(plane))return reject("material-source-role-is-impostor-color");
    }
    return true;
}
template<class Budget>
bool captureImpostorMaterialPbrViewerDraw(LLDrawInfo& draw,LLVOAvatar* expectedAvatar,bool rigged,bool masked,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,const std::array<LLViewerTexture*,4>& owners,
    firedodo_native::Id serial,firedodo_native::ImpostorMaterialSourceCapture& collector,Budget& budget,std::string& diagnostic)
{
    using namespace firedodo_native;
    const auto reject=[&](const char* reason){diagnostic=reason;collector.cancel(reason);return false;};
    if(!collector.valid() || !expectedAvatar || !serial || !draw.mGLTFMaterial || !draw.mVertexBuffer ||
       !LLPipeline::sImpostorRender || !LLPipeline::sShadowRender || LLPipeline::sReflectionRender || LLPipeline::sRenderingHUDs ||
       ranges.empty() || !draw.mCount || draw.mEnd<draw.mStart || (rigged && (draw.mAvatar!=expectedAvatar || !draw.mSkinInfo)))
        return reject("material-source-scope-or-owner");
    auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    if(!shader || shader!=(rigged?gDeferredPBROpaqueProgram.mRiggedVariant:&gDeferredPBROpaqueProgram) ||
       !shader->mProgramObject || bool(shader->mDefines.count("HAS_SKIN"))!=rigged)
        return reject("material-source-linked-program");
    const bool hasEmissive=shader->mDefines.count("HAS_EMISSIVE")!=0 || LLGLSLShader::sGlobalDefines.count("HAS_EMISSIVE")!=0;
    // This profile certifies four material planes. A linked three-plane
    // permutation cannot silently substitute a zero emissive source.
    if(!hasEmissive)return reject("material-source-requires-emissive-permutation");
    auto* buffer=draw.mVertexBuffer.get();
    if(buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=sizeof(U16) ||
       !buffer->getMappedData() || !buffer->getMappedIndices() || draw.mEnd>=buffer->getNumVerts() ||
       draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset)
        return reject("material-source-cpu-mirror-range");
    if(!impostorMaterialVertexLayout(draw,rigged,diagnostic)){collector.cancel(diagnostic.c_str());return false;}
    struct Api {
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    PbrMeshMaterial material;GrassDrawMatrices pose;std::array<float,16> animation{};
    std::array<GLuint,4> images{},samplers{};
    if(!capturePbrMeshDrawState(api,shader->mProgramObject,draw.mGLTFMaterial->mDoubleSided,hasEmissive,
        material,pose,animation,images,samplers,diagnostic,rigged) ||
       (rigged && !captureDirectionalShadowSkinPalette(api,shader->mProgramObject,pose.skin,diagnostic))) {
        collector.cancel(diagnostic.empty()?"material-source-linked-state":diagnostic.c_str());return false;
    }
    // Outer mirror flags do not prove the linked program's discard branch.
    // A previous draw may have left an effective mirror clip uniform behind.
    const std::array<const char*,2> clipNames{{"mirror_flag","has_planar_mirror"}};
    std::array<GLint,2> clipLocations{};std::array<bool,2> clipScalar{};
    GLint linked=0,uniformCount=0,nameCapacity=0;
    glGetProgramiv(shader->mProgramObject,GL_LINK_STATUS,&linked);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORMS,&uniformCount);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORM_MAX_LENGTH,&nameCapacity);
    if(glGetError()!=GL_NO_ERROR || !linked || uniformCount<=0 || uniformCount>4096 || nameCapacity<=0 || nameCapacity>4096)
        return reject("material-source-mirror-uniform-metadata");
    for(std::size_t at=0;at<clipNames.size();++at)clipLocations[at]=glGetUniformLocation(shader->mProgramObject,clipNames[at]);
    std::vector<GLchar> uniformName(static_cast<std::size_t>(nameCapacity));
    for(GLint at=0;at<uniformCount;++at) {
        GLsizei length=0;GLint size=0;GLenum type=0;
        glGetActiveUniform(shader->mProgramObject,static_cast<GLuint>(at),nameCapacity,&length,&size,&type,uniformName.data());
        if(glGetError()!=GL_NO_ERROR || length<0 || length>=nameCapacity)return reject("material-source-mirror-uniform-metadata");
        for(std::size_t slot=0;slot<clipNames.size();++slot)if(std::string(uniformName.data(),std::size_t(length))==clipNames[slot]) {
            if(clipScalar[slot] || size!=1 || type!=(slot==0?GL_FLOAT:GL_INT))
                return reject("material-source-mirror-uniform-type-or-extent");
            clipScalar[slot]=true;
        }
    }
    for(std::size_t slot=0;slot<clipNames.size();++slot) {
        float mirror=0;GLint planar=0;
        if(clipLocations[slot]>=0) {
            if(!clipScalar[slot])return reject("material-source-mirror-uniform-type-or-extent");
            if(slot==0)glGetUniformfv(shader->mProgramObject,clipLocations[slot],&mirror);
            else glGetUniformiv(shader->mProgramObject,clipLocations[slot],&planar);
        }
        if(glGetError()!=GL_NO_ERROR || !std::isfinite(mirror) || mirror>0 || planar!=0)
            return reject("material-source-linked-mirror-clip");
    }
    const float cutoff=masked?draw.mGLTFMaterial->mAlphaCutoff:-1.f;
    if(std::memcmp(&cutoff,&material.minimumAlpha,sizeof(float))!=0 ||
       draw.mGLTFMaterial->mAlphaMode!=(masked?LLGLTFMaterial::ALPHA_MODE_MASK:LLGLTFMaterial::ALPHA_MODE_OPAQUE))
        return reject("material-source-linked-cutoff-mode");
    ImpostorMaterialRasterState state;GLboolean depthWrite=GL_FALSE;GLint function=0,cull=0,front=0,current=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);glGetBooleanv(GL_DEPTH_WRITEMASK,&depthWrite);
    glGetIntegerv(GL_DEPTH_FUNC,&function);glGetIntegerv(GL_CULL_FACE_MODE,&cull);glGetIntegerv(GL_FRONT_FACE,&front);
    state.depthTest=glIsEnabled(GL_DEPTH_TEST)!=0;state.depthWrite=depthWrite!=0;state.depthFunction=function;
    state.cullEnabled=glIsEnabled(GL_CULL_FACE)!=0;state.cullFace=cull;state.frontFace=front;
    if(!glGetBooleani_v || !glIsEnabledi)return reject("material-source-indexed-raster-api");
    for(unsigned plane=0;plane<4;++plane) {
        GLboolean mask[4]={};glGetBooleani_v(GL_COLOR_WRITEMASK,plane,mask);state.colorWriteMasks[plane]=0;
        for(unsigned lane=0;lane<4;++lane)if(mask[lane])state.colorWriteMasks[plane]|=std::uint8_t(1u<<lane);
        state.blendEnabled|=glIsEnabledi(GL_BLEND,plane)!=0;
    }
    if(glGetError()!=GL_NO_ERROR || GLuint(current)!=shader->mProgramObject || !state.valid() ||
       state.cullEnabled==material.doubleSided)return reject("material-source-raster-state");
    ImpostorMaterialPbrStreamInput input;
    const auto field=[&](LLVertexBuffer::AttributeType kind)->ImpostorMeshSourceStreamField {
        if(!buffer->hasDataType(kind))return {};const auto offset=std::uint64_t(buffer->getOffset(kind));
        if(offset>buffer->getSize())return {};
        return {buffer->getMappedData()+std::size_t(offset),std::size_t(buffer->getSize()-offset),LLVertexBuffer::sTypeSize[kind]};
    };
    input.positions=field(LLVertexBuffer::TYPE_VERTEX);input.normals=field(LLVertexBuffer::TYPE_NORMAL);
    input.uvs=field(LLVertexBuffer::TYPE_TEXCOORD0);input.colors=field(LLVertexBuffer::TYPE_COLOR);
    input.tangents=field(LLVertexBuffer::TYPE_TANGENT);if(rigged)input.weights=field(LLVertexBuffer::TYPE_WEIGHT4);
    input.indices=buffer->getMappedIndices();input.indexBytes=buffer->getIndicesSize();input.first=draw.mStart;
    input.last=draw.mEnd;input.offset=draw.mOffset;input.count=draw.mCount;input.paletteSize=1;input.rigged=rigged;
    struct TextureApi {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
        decltype(::glGetSamplerParameteriv) glGetSamplerParameteriv=::glGetSamplerParameteriv;
        decltype(::glGetSamplerParameterfv) glGetSamplerParameterfv=::glGetSamplerParameterfv;
        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
        decltype(&::glGetError) glGetError=&::glGetError;
    } textureApi;
    std::array<ImpostorIndexedTextureSampling,4> sampling{};std::array<bool,4> uncached{};
    std::uint64_t bytes=0,source=sizeof(ImpostorMaterialSourcePhysical);
    for(const auto& range:ranges) {
        if(range.last<range.first)return reject("material-source-range");
        source+=(std::uint64_t(range.last)-range.first+1)*sizeof(PbrMeshVertex)+std::uint64_t(range.count)*sizeof(std::uint32_t)+
            sizeof(PbrMeshDraw)+sizeof(GrassDrawMatrices)+sizeof(ImpostorMaterialPbrDraw)+sizeof(ImpostorMaterialSourceEvent)+
            pose.skin.joints.size()*sizeof(std::array<float,12>);
    }
    for(std::size_t role=0;role<4;++role) {
        if(!impostorMaterialImageOwner(owners[role],images[role],diagnostic) ||
           !queryImpostorIndexedTextureSampling(textureApi,images[role],samplers[role],gGLManager.mHasAnisotropic,sampling[role],&diagnostic)) {
            collector.cancel(diagnostic.c_str());return false;
        }
        for(unsigned lane=0;lane<4;++lane)material.textureSwizzles[role][lane]=sampling[role].swizzle[lane];
        const auto* cached=collector.cachedPbrTexture(images[role],samplers[role]);
        if(cached) {if(!impostor_indexed_sampler_detail::matches(sampling[role],*cached))return reject("material-source-role-changed");}
        else {
            bool prior=false;for(std::size_t before=0;before<role;++before)
                prior|=images[before]==images[role] && samplers[before]==samplers[role];
            if(!prior){uncached[role]=true;bytes+=sampling[role].totalBytes;source+=sampling[role].totalBytes+
                sizeof(SkyTextureSnapshot)+sampling[role].mips.size()*sizeof(SkyTextureMip);}
        }
    }
    if(bytes>ImpostorMaterialSourceCapture::maxTextureBytes-collector.textureBytes() || !budget.reserveReadback(bytes,source))
        return reject("material-source-readback-budget");
    std::vector<ImpostorMaterialPbrStreamRun> runs;
    if(!captureImpostorMaterialPbrStream(input,ranges,runs) || runs.size()>ImpostorMaterialSourcePacket::maxDraws-collector.nativeRuns())
        return reject("material-source-exact-geometry");
    for(std::size_t role=0;role<4;++role)if(uncached[role]) {
        if(!impostorMaterialImageOwner(owners[role],images[role],diagnostic)){collector.cancel(diagnostic.c_str());return false;}
        SkyTextureSnapshot pixels;std::array<GLint,4> swizzle{};
        const Id local=0x1000000+collector.globalPhysicalDraws()*4+role+1;
        if(captureImpostorDiffuseAttachmentTexture2D(textureApi,images[role],samplers[role],gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,local,pixels,&diagnostic,&swizzle,sampling[role].totalBytes)!=SkyTextureCheck::Ready ||
           swizzle!=sampling[role].swizzle || !impostor_indexed_sampler_detail::matches(sampling[role],pixels)) {
            collector.cancel(diagnostic.empty()?"material-source-owned-role":diagnostic.c_str());return false;
        }
        pixels.revision=1;if(!collector.cachePbrTexture(images[role],samplers[role],pixels)){diagnostic=collector.diagnostic();return false;}
    }
    std::vector<PbrMeshDrawSource> sources;std::vector<std::uint16_t> nodes;std::vector<ImpostorMeshSourceRunSpan> spans;
    for(const auto& run:runs) {
        PbrMeshDrawSource part;part.resource=(Id(collector.globalPhysicalDraws()+1)<<16)|(Id(run.node)+1);part.revision=1;
        part.vertices=run.vertices.data();part.vertexCount=run.vertices.size();part.indices=run.indices.data();part.indexCount=run.indices.size();
        part.material=material;part.textureMatrix=animation;part.skinned=rigged;
        for(std::size_t role=0;role<4;++role)part.textures[role]=collector.cachedPbrTexture(images[role],samplers[role]);
        sources.push_back(part);nodes.push_back(run.node);spans.push_back(run.span);
    }
    if(!collector.appendPbrPhysical(serial,masked,sources,nodes,spans,draw.mOffset,draw.mCount,pose,state)) {
        diagnostic=collector.diagnostic();return false;
    }
    return true;
}
}
