// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_impostor_material_legacy_viewer_capture.h"
#include "firedodo_impostor_material_fullbright_post_source_stream.h"
#include "firedodo_gl_fullbright_capture.h"

namespace firedodo_impostor_viewer_detail {
// Certify every uniform read by the older fullbright state helper before any
// value query. Inactive material roles and normal streams are never inspected.
inline bool impostorFullbrightUniformLayout(LLGLSLShader* shader,bool rigged,bool mask,std::size_t palette,
    std::string& diagnostic)
{
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
    if(!shader || !shader->mProgramObject || !glGetProgramiv || !glGetActiveUniform || !glGetUniformLocation ||
       !glGetUniformfv || !glGetUniformiv || !palette || palette>32)return reject("fullbright-post-uniform-api");
    GLint current=0,linked=0,count=0,capacity=0;glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    glGetProgramiv(shader->mProgramObject,GL_LINK_STATUS,&linked);glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORMS,&count);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORM_MAX_LENGTH,&capacity);
    if(glGetError()!=GL_NO_ERROR || current<=0 || GLuint(current)!=shader->mProgramObject || !linked || count<=0 || count>4096 ||
       capacity<=0 || capacity>4096)return reject("fullbright-post-uniform-program");
    struct Uniform {std::string name;GLenum type;GLint count;bool required,found=false;};
    std::vector<Uniform> uniforms{{rigged?"projection_matrix":"modelview_projection_matrix",GL_FLOAT_MAT4,1,true},
        {"modelview_matrix",GL_FLOAT_MAT4,1,true},{"texture_matrix0",GL_FLOAT_MAT4,1,true},
        {"mirror_flag",GL_FLOAT,1,false},{"has_planar_mirror",GL_INT,1,false}};
    if(rigged)uniforms.push_back({"matrixPalette",GL_FLOAT_MAT3x4,110,true});
    if(mask)uniforms.push_back({"minimum_alpha",GL_FLOAT,1,true});
    const auto diffuse=glGetUniformLocation(shader->mProgramObject,"diffuseMap");
    if(diffuse>=0 && palette!=1)return reject("fullbright-post-nonindexed-palette");
    if(diffuse>=0)uniforms.push_back({"diffuseMap",GL_SAMPLER_2D,1,true});
    else for(std::size_t at=0;at<palette;++at)uniforms.push_back({"tex"+std::to_string(at),GL_SAMPLER_2D,1,true});
    std::vector<GLchar> name(static_cast<std::size_t>(capacity));
    for(GLint at=0;at<count;++at) {
        GLsizei length=0;GLint size=0;GLenum type=0;glGetActiveUniform(shader->mProgramObject,GLuint(at),capacity,&length,&size,&type,name.data());
        if(glGetError()!=GL_NO_ERROR || length<=0 || length>=capacity)return reject("fullbright-post-uniform-metadata");
        std::string observed(name.data(),std::size_t(length));if(observed=="matrixPalette[0]")observed="matrixPalette";
        for(auto& uniform:uniforms)if(observed==uniform.name) {
            if(uniform.found || uniform.type!=type || uniform.count!=size)return reject("fullbright-post-uniform-type-or-extent");uniform.found=true;
        }
    }
    for(const auto& uniform:uniforms) {
        const auto location=glGetUniformLocation(shader->mProgramObject,uniform.name.c_str());
        if(glGetError()!=GL_NO_ERROR || (uniform.required && !uniform.found) || (uniform.found && location<0) || (!uniform.found && location>=0))
            return reject("fullbright-post-uniform-presence");
    }
    return true;
}
inline bool impostorFullbrightVertexLayout(LLDrawInfo& draw,bool rigged,bool indexed,std::string& diagnostic)
{
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
    auto* buffer=draw.mVertexBuffer.get();auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    if(!buffer || !shader || !glGetAttribLocation || !glGetVertexAttribiv || !glGetVertexAttribPointerv)return reject("fullbright-post-attribute-api");
    GLint vertex=0,element=0;glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&vertex);glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&element);
    if(glGetError()!=GL_NO_ERROR || vertex<=0 || element<=0 || U32(vertex)!=LLVertexBuffer::sGLRenderBuffer ||
       U32(element)!=LLVertexBuffer::sGLRenderIndices)return reject("fullbright-post-effective-buffer");
    struct Attribute {const char* name;LLVertexBuffer::AttributeType kind;GLint size;GLenum type;bool normalized,integer;};
    const std::array<Attribute,5> attributes{{{"position",LLVertexBuffer::TYPE_VERTEX,3,GL_FLOAT,false,false},
        {"texcoord0",LLVertexBuffer::TYPE_TEXCOORD0,2,GL_FLOAT,false,false},
        {"diffuse_color",LLVertexBuffer::TYPE_COLOR,4,GL_UNSIGNED_BYTE,true,false},
        {"texture_index",LLVertexBuffer::TYPE_TEXTURE_INDEX,1,GL_UNSIGNED_INT,false,true},
        {"weight4",LLVertexBuffer::TYPE_WEIGHT4,4,GL_FLOAT,false,false}}};
    for(const auto& attribute:attributes) {
        if((attribute.integer && !indexed) || (attribute.kind==LLVertexBuffer::TYPE_WEIGHT4 && !rigged))continue;
        const auto location=glGetAttribLocation(shader->mProgramObject,attribute.name);
        if(location<0 || !buffer->hasDataType(attribute.kind))return reject("fullbright-post-active-attribute");
        GLint enabled=0,bound=0,size=0,type=0,stride=0,normalized=0,integer=0,divisor=0;void* pointer=nullptr;
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_ENABLED,&enabled);glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING,&bound);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_SIZE,&size);glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_TYPE,&type);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_STRIDE,&stride);glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_NORMALIZED,&normalized);
        glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_INTEGER,&integer);glGetVertexAttribiv(location,GL_VERTEX_ATTRIB_ARRAY_DIVISOR,&divisor);
        glGetVertexAttribPointerv(location,GL_VERTEX_ATTRIB_ARRAY_POINTER,&pointer);
        if(glGetError()!=GL_NO_ERROR || enabled!=1 || bound!=vertex || size!=attribute.size || type!=GLint(attribute.type) ||
           stride!=GLint(LLVertexBuffer::sTypeSize[attribute.kind]) || (normalized!=0)!=attribute.normalized ||
           (integer!=0)!=attribute.integer || divisor || reinterpret_cast<std::uintptr_t>(pointer)!=buffer->getOffset(attribute.kind))
            return reject("fullbright-post-attribute-layout");
    }
    return true;
}
template<class Budget>
bool captureImpostorMaterialFullbrightViewerDraw(LLDrawInfo& draw,LLVOAvatar* avatar,bool masked,bool rigged,unsigned sweep,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,firedodo_native::Id serial,
    firedodo_native::ImpostorMaterialSourceCapture& collector,Budget& budget,std::string& diagnostic)
{
    using namespace firedodo_native;
    const auto reject=[&](const char* reason){diagnostic=reason;collector.cancel(reason);return false;};
    if(!collector.valid() || !avatar || sweep>=2 || !serial || ranges.empty() || !draw.mCount || !draw.mFullbright || draw.mHasGlow ||
       draw.mBump || draw.mShiny || draw.mGLTFMaterial || !draw.mVertexBuffer || draw.mEnd<draw.mStart ||
       !glGetAttribLocation || !LLPipeline::sImpostorRender || !LLPipeline::sShadowRender || LLPipeline::sReflectionRender || LLPipeline::sRenderingHUDs ||
       (rigged && (draw.mAvatar!=avatar || !draw.mSkinInfo)))return reject("fullbright-post-scope-or-owner");
    auto* base=masked?&gDeferredFullbrightAlphaMaskProgram:&gDeferredFullbrightProgram;auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    if(!shader || shader!=(rigged?base->mRiggedVariant:base) || !shader->mProgramObject || shader->mDefines.count("IS_ALPHA") ||
       bool(shader->mDefines.count("HAS_SKIN"))!=rigged || bool(shader->mDefines.count("HAS_ALPHA_MASK"))!=masked ||
       gPipeline.mHeroProbeManager.isMirrorPass() || gPipeline.mHeroProbeManager.isRenderingPlanarMirror())return reject("fullbright-post-linked-permutation");
    auto* buffer=draw.mVertexBuffer.get();const bool palette=draw.mTextureList.size()>1;const std::size_t slots=palette?draw.mTextureList.size():1;
    const bool indexed=glGetAttribLocation(shader->mProgramObject,"texture_index")>=0;
    if(indexed && buffer->getOffset(LLVertexBuffer::TYPE_TEXTURE_INDEX)!=buffer->getOffset(LLVertexBuffer::TYPE_VERTEX)+12)
        return reject("fullbright-post-packed-selector-alias");
    if((palette && !indexed) || !impostorFullbrightUniformLayout(shader,rigged,masked,slots,diagnostic) ||
       !impostorFullbrightVertexLayout(draw,rigged,indexed,diagnostic)){collector.cancel(diagnostic.c_str());return false;}
    if(buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=2 || !buffer->getMappedData() || !buffer->getMappedIndices() ||
       draw.mEnd>=buffer->getNumVerts() || draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset)
        return reject("fullbright-post-cpu-mirror-range");
    struct Api {
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
        decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;decltype(::glGetBooleani_v) glGetBooleani_v=::glGetBooleani_v;
        decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;decltype(::glIsEnabledi) glIsEnabledi=::glIsEnabledi;
        decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    FullbrightDrawState state;GrassDrawMatrices pose;std::array<float,16> animation{};std::vector<std::uint32_t> images,samplers;
    if(!captureFullbrightDrawState(api,shader->mProgramObject,state,pose,animation,slots,images,samplers,diagnostic,rigged,masked,glClipControl!=nullptr) ||
       (rigged && !captureDirectionalShadowSkinPalette(api,shader->mProgramObject,pose.skin,diagnostic))) {
        collector.cancel(diagnostic.c_str());return false;
    }
    // Both actual post traversals reset to RGB7. The second is not mask0.
    if(!validImpostorFullbrightState(state) || (masked && std::memcmp(&state.minimumAlpha,&draw.mAlphaMaskCutoff,4)))
        return reject("fullbright-post-raster-or-cutoff");
    ImpostorMeshSourceStreamInput input;
    const auto field=[&](LLVertexBuffer::AttributeType type)->ImpostorMeshSourceStreamField {
        if(!buffer->hasDataType(type))return {};const auto offset=std::uint64_t(buffer->getOffset(type));if(offset>buffer->getSize())return {};
        return {buffer->getMappedData()+std::size_t(offset),std::size_t(buffer->getSize()-offset),LLVertexBuffer::sTypeSize[type]};
    };
    input.positions=field(LLVertexBuffer::TYPE_VERTEX);input.uvs=field(LLVertexBuffer::TYPE_TEXCOORD0);input.colors=field(LLVertexBuffer::TYPE_COLOR);
    if(rigged)input.weights=field(LLVertexBuffer::TYPE_WEIGHT4);input.indices=buffer->getMappedIndices();input.indexBytes=buffer->getIndicesSize();
    input.first=draw.mStart;input.last=draw.mEnd;input.offset=draw.mOffset;input.count=draw.mCount;input.paletteSize=slots;input.indexed=indexed;input.rigged=rigged;
    std::vector<ImpostorMaterialFullbrightStreamRun> runs;
    if(!captureImpostorMaterialFullbrightStream(input,ranges,runs) || runs.size()>ImpostorMaterialSourcePacket::maxDraws-collector.nativeRuns())
        return reject("fullbright-post-exact-stream");
    struct TextureApi {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
        decltype(::glGetSamplerParameteriv) glGetSamplerParameteriv=::glGetSamplerParameteriv;decltype(::glGetSamplerParameterfv) glGetSamplerParameterfv=::glGetSamplerParameterfv;
        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;decltype(&::glGetError) glGetError=&::glGetError;
    } textureApi;
    std::vector<bool> used(slots),uncached(slots);std::vector<ImpostorIndexedTextureSampling> sampling(slots);
    std::uint64_t bytes=0,source=sizeof(ImpostorMaterialFullbrightPhysical);
    for(const auto& run:runs) {
        used[run.texture]=true;source+=run.vertices.size()*sizeof(FullbrightVertex)+run.indices.size()*4+sizeof(FullbrightDraw)+sizeof(FullbrightDrawState)+
            sizeof(GrassDrawMatrices)+sizeof(ImpostorMaterialFullbrightDraw)+pose.skin.joints.size()*sizeof(std::array<float,12>);
    }
    for(std::size_t slot=0;slot<slots;++slot)if(used[slot]) {
        if(!impostorMeshSourceMaterialImage(draw,palette,slot,images[slot],diagnostic) ||
           !queryImpostorIndexedTextureSampling(textureApi,images[slot],samplers[slot],gGLManager.mHasAnisotropic,sampling[slot],&diagnostic)) {
            collector.cancel(diagnostic.c_str());return false;
        }
        const auto* cached=collector.cachedPbrTexture(images[slot],samplers[slot]);
        if(cached){if(!impostor_indexed_sampler_detail::matches(sampling[slot],*cached))return reject("fullbright-post-sampled-image-changed");
            bool prior=false;for(std::size_t at=0;at<slot;++at)prior|=used[at]&&images[at]==images[slot]&&samplers[at]==samplers[slot];
            if(!prior && !collector.ownsFullbrightTexture(sweep,images[slot],samplers[slot]))
                source+=sampling[slot].totalBytes+sizeof(SkyTextureSnapshot)+sampling[slot].mips.size()*sizeof(SkyTextureMip);
        }
        else {bool prior=false;for(std::size_t at=0;at<slot;++at)prior|=used[at]&&images[at]==images[slot]&&samplers[at]==samplers[slot];
            if(!prior){uncached[slot]=true;bytes+=sampling[slot].totalBytes;source+=sampling[slot].totalBytes+sizeof(SkyTextureSnapshot)+sampling[slot].mips.size()*sizeof(SkyTextureMip);}}
    }
    if(bytes>ImpostorMaterialSourceCapture::maxTextureBytes-collector.textureBytes() || !budget.reserveReadback(bytes,source))return reject("fullbright-post-readback-budget");
    for(std::size_t slot=0;slot<slots;++slot)if(uncached[slot]) {
        if(!impostorMeshSourceMaterialImage(draw,palette,slot,images[slot],diagnostic)){collector.cancel(diagnostic.c_str());return false;}
        SkyTextureSnapshot pixels;std::array<GLint,4> swizzle{};const Id id=0x4000000+collector.globalPhysicalDraws()*32+slot+1;
        if(captureImpostorDiffuseAttachmentTexture2D(textureApi,images[slot],samplers[slot],gGLManager.mHasAnisotropic,SkyTextureRole::Environment,id,pixels,
            &diagnostic,&swizzle,sampling[slot].totalBytes)!=SkyTextureCheck::Ready || swizzle!=sampling[slot].swizzle ||
           !impostor_indexed_sampler_detail::matches(sampling[slot],pixels)){collector.cancel(diagnostic.c_str());return false;}
        pixels.revision=1;if(!collector.cachePbrTexture(images[slot],samplers[slot],pixels)){diagnostic=collector.diagnostic();return false;}
    }
    std::vector<FullbrightDrawSource> sources;std::vector<std::uint16_t> nodes;std::vector<ImpostorMeshSourceRunSpan> spans;
    for(const auto& run:runs) {
        FullbrightDrawSource part;part.resource=(Id(collector.globalPhysicalDraws()+1)<<16)|(Id(run.node)+1);part.revision=1;
        part.vertices=run.vertices.data();part.vertexCount=run.vertices.size();part.indices=run.indices.data();part.indexCount=run.indices.size();
        part.texture=collector.cachedPbrTexture(images[run.texture],samplers[run.texture]);part.textureMatrix=animation;part.state=state;part.skinned=rigged;
        for(unsigned lane=0;lane<4;++lane)part.state.textureSwizzle[lane]=sampling[run.texture].swizzle[lane];
        sources.push_back(part);nodes.push_back(run.node);spans.push_back(run.span);
    }
    if(!collector.appendFullbrightPhysical(sweep,serial,sources,nodes,spans,draw.mOffset,draw.mCount,pose)){diagnostic=collector.diagnostic();return false;}
    return true;
}
}
