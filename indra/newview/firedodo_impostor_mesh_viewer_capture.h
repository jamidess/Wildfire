// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_impostor_mesh_state_capture.h"
#include "firedodo_gl_impostor_sampler_capture.h"
#include "firedodo_impostor_mesh_source_capture.h"
#include "firedodo_impostor_mesh_source_stream.h"
#include "lldrawpool.h"
#include "llglslshader.h"
#include "llimagegl.h"
#include "llspatialpartition.h"
#include "llviewershadermgr.h"
#include "llviewertexture.h"
#include "llvoavatar.h"
#include "pipeline.h"

namespace firedodo_impostor_viewer_detail
{
using ImpostorMeshSourceFaceRange=firedodo_native::ImpostorMeshSourceFaceRange;
// Read-only ownership evidence for a referenced palette slot. Authored UUIDs
// cannot identify the current BOM/media/default image selected by a GL draw.
// Rendered avatar atlases are never admissible authored material images.
inline bool impostorMeshSourceMaterialImage(const LLDrawInfo& draw,bool indexed,std::size_t slot,
    GLuint image,std::string& diagnostic)
{
    const auto reject=[&](const char* reason) { diagnostic=reason;return false; };
    if(!image || (indexed && slot>=draw.mTextureList.size()) || (!indexed && slot!=0))
        return reject("mesh-source-viewer-material-slot");
    const auto* expected=indexed?draw.mTextureList[slot].get():draw.mTexture.get();
    if(!expected || !expected->hasGLTexture()) return reject("mesh-source-viewer-material-image-missing");
    const auto* actual=expected->getGLTexture();
    if(!actual || actual->getTexName()!=image || expected->getTexName()!=image)
        return reject("mesh-source-viewer-effective-image-owner");
    for(auto* character:LLCharacter::sInstances) if(auto* avatar=dynamic_cast<LLVOAvatar*>(character)) {
        if(image==avatar->mImpostor.getDepth()) return reject("mesh-source-viewer-material-is-impostor-depth");
        for(unsigned plane=0;plane<avatar->mImpostor.getNumTextures();++plane)
            if(image==avatar->mImpostor.getTexture(plane)) return reject("mesh-source-viewer-material-is-impostor-color");
    }
    return true;
}

inline bool impostorMeshSourceVertexLayout(LLDrawInfo& draw,bool rigged,bool indexed,std::string& diagnostic)
{
    const auto reject=[&](const char* reason) { diagnostic=reason; return false; };
    auto* buffer=draw.mVertexBuffer.get(); auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    if(!buffer || !shader || !glGetAttribLocation || !glGetVertexAttribiv || !glGetVertexAttribPointerv)
        return reject("mesh-source-missing-attribute-state");
    GLint vertex=0,element=0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&vertex); glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&element);
    if(glGetError()!=GL_NO_ERROR || vertex<=0 || element<=0 ||
       static_cast<U32>(vertex)!=LLVertexBuffer::sGLRenderBuffer ||
       static_cast<U32>(element)!=LLVertexBuffer::sGLRenderIndices)
        return reject("mesh-source-effective-buffer");
    struct Attribute { const char* name; LLVertexBuffer::AttributeType kind; GLint size; GLenum type; bool normalized,integer; };
    const std::array<Attribute,6> attributes{{
        {"position",LLVertexBuffer::TYPE_VERTEX,3,GL_FLOAT,false,false},
        {"normal",LLVertexBuffer::TYPE_NORMAL,3,GL_FLOAT,false,false},
        {"texcoord0",LLVertexBuffer::TYPE_TEXCOORD0,2,GL_FLOAT,false,false},
        {"diffuse_color",LLVertexBuffer::TYPE_COLOR,4,GL_UNSIGNED_BYTE,true,false},
        {"texture_index",LLVertexBuffer::TYPE_TEXTURE_INDEX,1,GL_UNSIGNED_INT,false,true},
        {"weight4",LLVertexBuffer::TYPE_WEIGHT4,4,GL_FLOAT,false,false}}};
    for(const auto& attribute:attributes) {
        if(attribute.kind==LLVertexBuffer::TYPE_WEIGHT4 && !rigged) continue;
        const GLint location=glGetAttribLocation(shader->mProgramObject,attribute.name);
        if(location<0 && attribute.integer && !indexed && shader->mFeatures.mIndexedTextureChannels==1) continue;
        if(location<0 || !buffer->hasDataType(attribute.kind)) return reject("mesh-source-active-attribute");
        GLint enabled=0,bound=0,size=0,type=0,stride=0,normalized=0,integer=0,divisor=0; void* pointer=nullptr;
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_ENABLED,&enabled);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING,&bound);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_SIZE,&size);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_TYPE,&type);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_STRIDE,&stride);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_NORMALIZED,&normalized);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_INTEGER,&integer);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_DIVISOR,&divisor);
        glGetVertexAttribPointerv(location,GL_VERTEX_ATTRIB_ARRAY_POINTER,&pointer);
        if(glGetError()!=GL_NO_ERROR || enabled!=1 || bound!=vertex || size!=attribute.size ||
           type!=static_cast<GLint>(attribute.type) || stride!=static_cast<GLint>(LLVertexBuffer::sTypeSize[attribute.kind]) ||
           (normalized!=0)!=attribute.normalized || (integer!=0)!=attribute.integer || divisor ||
           reinterpret_cast<std::uintptr_t>(pointer)!=buffer->getOffset(attribute.kind))
            return reject("mesh-source-attribute-layout");
    }
    return glGetError()==GL_NO_ERROR;
}

// Call only after the physical pushBatch draw and before it restores the
// animated texture matrix. Root/face ownership and whole-source census belong
// to the enclosing generation attempt; this observer never changes a GL draw.
template<class Budget,class Collector>
bool captureImpostorMeshViewerDraw(LLDrawInfo& draw,LLVOAvatar* expectedAvatar,bool rigged,
    firedodo_native::ImpostorMeshSourceFamily family,const std::vector<ImpostorMeshSourceFaceRange>& orderedRanges,
    firedodo_native::Id physicalSerial,Collector& collector,
    Budget& budget,std::string& diagnostic)
{
    using namespace firedodo_native;
    const auto reject=[&](const char* reason) { diagnostic=reason; collector.cancel(reason); return false; };
    const bool mask=family==ImpostorMeshSourceFamily::Mask;
    if(!collector.valid() || !expectedAvatar || !physicalSerial ||
       physicalSerial>ImpostorMeshSourcePacket::maxDraws ||
       orderedRanges.empty() || !LLPipeline::sImpostorRender || !LLPipeline::sShadowRender ||
       LLPipeline::sReflectionRender || LLPipeline::sRenderingHUDs ||
       (family!=ImpostorMeshSourceFamily::Simple && !mask) || !draw.mCount ||
       !draw.mVertexBuffer || draw.mEnd<draw.mStart ||
       (rigged && (draw.mAvatar!=expectedAvatar || !draw.mSkinInfo)))
        return reject("mesh-source-viewer-scope-or-draw-owner");
    auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    auto* base=mask?&gDeferredDiffuseAlphaMaskProgram:&gDeferredDiffuseProgram;
    if(!shader || shader!=(rigged?base->mRiggedVariant:base) || !shader->mProgramObject ||
       bool(shader->mDefines.count("HAS_SKIN"))!=rigged)
        return reject("mesh-source-viewer-program");
    auto* buffer=draw.mVertexBuffer.get();
    const bool indexed=draw.mTextureList.size()>1;
    const auto paletteSize=indexed?draw.mTextureList.size():1u;
    if(paletteSize>32 || buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=sizeof(U16) ||
       !buffer->getMappedData() || !buffer->getMappedIndices() || draw.mEnd>=buffer->getNumVerts() ||
       draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset ||
       (indexed && (LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]!=16 ||
        buffer->getOffset(LLVertexBuffer::TYPE_TEXTURE_INDEX)!=buffer->getOffset(LLVertexBuffer::TYPE_VERTEX)+12)))
        return reject("mesh-source-viewer-cpu-mirror-or-range");
    if(!impostorMeshSourceVertexLayout(draw,rigged,indexed,diagnostic)) {
        collector.cancel(diagnostic.c_str()); return false;
    }
    struct Api {
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(&::glGetFloatv) glGetFloatv=&::glGetFloatv;
        decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
        decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
        decltype(::glGetBooleani_v) glGetBooleani_v=::glGetBooleani_v;
        decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
        decltype(::glIsEnabledi) glIsEnabledi=::glIsEnabledi;
        decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
    if(glGetError()!=GL_NO_ERROR || viewport[2]<=0 || viewport[3]<=0)
        return reject("mesh-source-viewer-viewport");
    ImpostorMeshDrawObservation observed;
    if(!captureImpostorMeshDrawState(api,shader->mProgramObject,rigged,mask,paletteSize,
        {static_cast<std::uint32_t>(viewport[2]),static_cast<std::uint32_t>(viewport[3])},
        observed,diagnostic,glClipControl!=nullptr)) {
        collector.cancel(diagnostic.c_str()); return false;
    }
    if(mask && std::memcmp(&observed.state.minimumAlpha,&draw.mAlphaMaskCutoff,sizeof(float))!=0)
        return reject("mesh-source-viewer-cutoff-mismatch");
    ImpostorMeshSourceStreamInput input;
    const auto field=[&](LLVertexBuffer::AttributeType kind)->ImpostorMeshSourceStreamField {
        if(!buffer->hasDataType(kind)) return {};
        const auto offset=std::uint64_t(buffer->getOffset(kind));
        if(offset>buffer->getSize()) return {};
        return {buffer->getMappedData()+static_cast<std::size_t>(offset),
            static_cast<std::size_t>(buffer->getSize()-offset),LLVertexBuffer::sTypeSize[kind]};
    };
    input.positions=field(LLVertexBuffer::TYPE_VERTEX); input.normals=field(LLVertexBuffer::TYPE_NORMAL);
    input.uvs=field(LLVertexBuffer::TYPE_TEXCOORD0); input.colors=field(LLVertexBuffer::TYPE_COLOR);
    if(rigged) input.weights=field(LLVertexBuffer::TYPE_WEIGHT4);
    input.indices=buffer->getMappedIndices(); input.indexBytes=buffer->getIndicesSize();
    input.first=draw.mStart; input.last=draw.mEnd; input.offset=draw.mOffset; input.count=draw.mCount;
    input.paletteSize=paletteSize; input.rigged=rigged; input.indexed=indexed;
    std::vector<SimpleTextureBatch> groups;
    std::vector<std::uint16_t> runNodes;
    std::vector<ImpostorMeshSourceRunSpan> runSpans;
    if(!captureImpostorMeshSourceStream(input,orderedRanges,groups,runNodes,runSpans))
        return reject("mesh-source-viewer-selected-geometry");
    if(groups.size()>ImpostorMeshSourcePacket::maxDraws-collector.nativeRuns())
        return reject("mesh-source-viewer-native-run-limit");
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
    std::vector<ImpostorIndexedTextureSampling> sampling(paletteSize);
    std::vector<bool> used(paletteSize),uncached(paletteSize);
    std::uint64_t textureBytes=0,sourceBytes=sizeof(GrassSnapshot)+sizeof(GrassFrameView)+
        sizeof(ImpostorMeshSourcePhysical)+groups.size()*sizeof(ImpostorMeshSourceRunSpan);
    for(auto& group:groups) {
        SimpleUVRecoveryStats uvs; SimpleNormalRepairStats normals;
        if(recoverSimpleInvalidUVs(group.vertices,group.indices,uvs)!=GrassCheck::Ready ||
           repairSimpleNormals(group.vertices,group.indices,normals)!=GrassCheck::Ready)
            return reject("mesh-source-viewer-geometry-recovery");
        sourceBytes+=group.vertices.size()*sizeof(GrassVertex)+group.indices.size()*sizeof(std::uint32_t)+
            sizeof(GrassDraw)+sizeof(GrassDrawMatrices)+sizeof(ImpostorMeshSourceDraw)+
            observed.pose.skin.joints.size()*sizeof(std::array<float,12>);
        const auto slot=group.textureIndex;
        if(used[slot]) continue;
        used[slot]=true;
        const auto image=observed.textures[slot],sampler=observed.samplers[slot];
        if(!image) return reject("mesh-source-viewer-missing-effective-material");
        if(!impostorMeshSourceMaterialImage(draw,indexed,slot,image,diagnostic)) {
            collector.cancel(diagnostic.c_str());return false;
        }
        if(!queryImpostorIndexedTextureSampling(textureApi,image,sampler,gGLManager.mHasAnisotropic,
            sampling[slot],&diagnostic)) { collector.cancel(diagnostic.c_str()); return false; }
        const auto* cached=collector.cachedTexture(image,sampler);
        if(cached) {
            if(!impostor_indexed_sampler_detail::matches(sampling[slot],*cached))
                return reject("mesh-source-viewer-material-changed");
        } else {
            uncached[slot]=true; textureBytes+=sampling[slot].totalBytes;
            sourceBytes+=sampling[slot].totalBytes+sizeof(SkyTextureSnapshot)+sampling[slot].mips.size()*sizeof(SkyTextureMip);
        }
    }
    if(textureBytes>ImpostorMeshSourceCapture::maxTextureBytes-collector.textureBytes() ||
       !budget.reserveReadback(textureBytes,sourceBytes)) return reject("mesh-source-viewer-source-readback-budget");
    // Metadata and both reservations precede every GPU material pixel read.
    for(std::size_t slot=0;slot<paletteSize;++slot) if(uncached[slot]) {
        const auto image=observed.textures[slot],sampler=observed.samplers[slot];
        if(collector.cachedTexture(image,sampler)) continue;
        if(!impostorMeshSourceMaterialImage(draw,indexed,slot,image,diagnostic)) {
            collector.cancel(diagnostic.c_str());return false;
        }
        SkyTextureSnapshot pixels; std::array<GLint,4> swizzle{};
        // GL names are confined to this synchronous lookup cache. Packet
        // identities are local source serials, versioned by frame/epoch/ticket.
        const Id material=(physicalSerial-1)*64+slot+1;
        if(captureImpostorDiffuseAttachmentTexture2D(textureApi,image,sampler,gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,material,pixels,&diagnostic,&swizzle,sampling[slot].totalBytes)!=SkyTextureCheck::Ready ||
           swizzle!=std::array<GLint,4>{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}} ||
           !impostor_indexed_sampler_detail::matches(sampling[slot],pixels)) {
            collector.cancel(diagnostic.empty()?"mesh-source-viewer-material-ownership":diagnostic.c_str()); return false;
        }
        pixels.revision=1;
        if(!collector.cacheTexture(image,sampler,pixels)) { diagnostic=collector.diagnostic();return false; }
    }
    std::vector<GrassDrawSource> sources; sources.reserve(groups.size());
    for(std::size_t at=0;at<groups.size();++at) {
        const auto& group=groups[at];
        GrassDrawSource source;
        source.resource=(physicalSerial<<16)|(Id(runNodes[at])+1);
        source.revision=1;
        source.vertices=group.vertices.data(); source.vertexCount=group.vertices.size();
        source.indices=group.indices.data(); source.indexCount=group.indices.size(); source.skinned=rigged;
        source.textureMatrix=observed.animation; source.alphaCutoff=observed.state.minimumAlpha;
        source.texture=collector.cachedTexture(observed.textures[group.textureIndex],observed.samplers[group.textureIndex]);
        sources.push_back(source);
    }
    if(!collector.appendPhysical(physicalSerial,family,sources,runNodes,runSpans,
        draw.mOffset,draw.mCount,observed.pose,observed.state)) {
        diagnostic=collector.diagnostic(); return false;
    }
    return true;
}

// Compatibility for an already certified single-node physical invocation.
template<class Budget>
bool captureImpostorMeshViewerDraw(LLDrawInfo& draw,LLVOAvatar* expectedAvatar,bool rigged,
    firedodo_native::ImpostorMeshSourceFamily family,std::uint16_t node,
    firedodo_native::Id physicalSerial,firedodo_native::ImpostorMeshSourceCapture& collector,
    Budget& budget,std::string& diagnostic)
{
    const std::vector<ImpostorMeshSourceFaceRange> ranges{{node,draw.mStart,draw.mEnd,draw.mOffset,draw.mCount}};
    return captureImpostorMeshViewerDraw(draw,expectedAvatar,rigged,family,ranges,
        physicalSerial,collector,budget,diagnostic);
}
}
