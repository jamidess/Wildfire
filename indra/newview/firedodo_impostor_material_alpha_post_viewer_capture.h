// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_impostor_material_fullbright_post_viewer_capture.h"
#include "firedodo_impostor_material_alpha_post_source_stream.h"
namespace firedodo_impostor_viewer_detail {
// Ordinary FOR_IMPOSTOR adds only water clipping and classic-mode color scale
// to the shared position/UV/COLOR4U state. Reflect them before value reads.
inline bool impostorAlphaExtraUniformLayout(LLGLSLShader* shader,bool fullbright,std::string& diagnostic) {
    if(fullbright)return true;
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
    struct Uniform {const char* name;GLenum type;bool found=false;};
    std::array<Uniform,3> uniforms{{{"waterPlane",GL_FLOAT_VEC4},{"waterSign",GL_FLOAT},{"classic_mode",GL_INT}}};
    GLint count=0,capacity=0;glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORMS,&count);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORM_MAX_LENGTH,&capacity);
    if(glGetError()!=GL_NO_ERROR || count<=0 || count>4096 || capacity<=0 || capacity>4096)return reject("alpha-post-extra-uniform-program");
    std::vector<GLchar> name(static_cast<std::size_t>(capacity));
    for(GLint at=0;at<count;++at) {
        GLsizei length=0;GLint size=0;GLenum type=0;glGetActiveUniform(shader->mProgramObject,GLuint(at),capacity,&length,&size,&type,name.data());
        if(glGetError()!=GL_NO_ERROR || length<=0 || length>=capacity)return reject("alpha-post-extra-uniform-metadata");
        const std::string observed(name.data(),std::size_t(length));
        for(auto& uniform:uniforms)if(observed==uniform.name) {
            if(uniform.found || size!=1 || type!=uniform.type)return reject("alpha-post-extra-uniform-type-or-extent");uniform.found=true;
        }
    }
    for(const auto& uniform:uniforms)if(!uniform.found || glGetUniformLocation(shader->mProgramObject,uniform.name)<0 || glGetError()!=GL_NO_ERROR)
        return reject("alpha-post-extra-uniform-presence");
    return true;
}
template<class Budget>
bool captureImpostorMaterialAlphaViewerDraw(LLDrawInfo& draw,LLVOAvatar* avatar,LLGLSLShader* actualShader,bool rigged,unsigned sweep,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,firedodo_native::Id serial,
    firedodo_native::ImpostorMaterialSourceCapture& collector,Budget& budget,std::string& diagnostic)
{
    using namespace firedodo_native;
    const bool fullbright=draw.mFullbright,masked=true;
    const auto reject=[&](const char* reason){diagnostic=reason;collector.cancel(reason);return false;};
    if(!collector.valid() || !avatar || sweep>=2 || !serial || ranges.empty() || !draw.mCount || draw.mHasGlow ||
       draw.mBump || draw.mShiny || draw.mMaterial || !draw.mMaterialID.isNull() || draw.mNormalMap || draw.mSpecularMap || draw.mGLTFMaterial || !draw.mVertexBuffer || draw.mEnd<draw.mStart ||
       !glGetAttribLocation || !LLPipeline::sImpostorRender || !LLPipeline::sShadowRender || LLPipeline::sReflectionRender || LLPipeline::sRenderingHUDs ||
       (rigged && (draw.mAvatar!=avatar || !draw.mSkinInfo)))return reject("alpha-post-scope-or-owner");
    auto* base=fullbright?&gDeferredFullbrightAlphaMaskProgram:&gDeferredAlphaImpostorProgram;auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    if(!shader || shader!=actualShader || shader!=(rigged?base->mRiggedVariant:base) || !shader->mProgramObject || shader->mDefines.count("IS_ALPHA") ||
       bool(shader->mDefines.count("HAS_SKIN"))!=rigged || bool(shader->mDefines.count("HAS_ALPHA_MASK"))!=masked || bool(shader->mDefines.count("FOR_IMPOSTOR"))==fullbright ||
       gPipeline.mHeroProbeManager.isMirrorPass() || gPipeline.mHeroProbeManager.isRenderingPlanarMirror())return reject("alpha-post-linked-permutation");
    auto* buffer=draw.mVertexBuffer.get();const bool palette=draw.mTextureList.size()>1;const std::size_t slots=palette?draw.mTextureList.size():1;
    const bool indexed=glGetAttribLocation(shader->mProgramObject,"texture_index")>=0;
    if(indexed && buffer->getOffset(LLVertexBuffer::TYPE_TEXTURE_INDEX)!=buffer->getOffset(LLVertexBuffer::TYPE_VERTEX)+12)
        return reject("alpha-post-packed-selector-alias");
    if((palette && !indexed) || !impostorFullbrightUniformLayout(shader,rigged,masked,slots,diagnostic) ||
       !impostorAlphaExtraUniformLayout(shader,fullbright,diagnostic) ||
       !impostorFullbrightVertexLayout(draw,rigged,indexed,diagnostic)){collector.cancel(diagnostic.c_str());return false;}
    if(buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=2 || !buffer->getMappedData() || !buffer->getMappedIndices() ||
       draw.mEnd>=buffer->getNumVerts() || draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset)
        return reject("alpha-post-cpu-mirror-range");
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
    // Both actual alpha traversals write RGBA15; rigged and repeat also write D24.
    if(!validImpostorAlphaPostState(state,rigged,sweep,collector.alphaSkipScreenCopy(sweep)))
        return reject("alpha-post-raster-or-cutoff");
    ImpostorAlphaPostParameters parameters;parameters.mode=fullbright?ImpostorAlphaPostMode::Fullbright:ImpostorAlphaPostMode::Ordinary;
    if(!fullbright) {
        const auto read=[&](const char* name,float* target){const auto location=glGetUniformLocation(shader->mProgramObject,name);
            if(location<0)return false;glGetUniformfv(shader->mProgramObject,location,target);return glGetError()==GL_NO_ERROR;};
        GLint classic=0;const auto classicLocation=glGetUniformLocation(shader->mProgramObject,"classic_mode");
        if(classicLocation<0 || !read("waterPlane",parameters.waterPlane.data()) || !read("waterSign",&parameters.waterSign))return reject("alpha-post-ordinary-state");
        glGetUniformiv(shader->mProgramObject,classicLocation,&classic);parameters.classicMode=classic;
        const auto mirror=glGetUniformLocation(shader->mProgramObject,"mirror_flag");
        if(mirror>=0)glGetUniformfv(shader->mProgramObject,mirror,&parameters.mirrorFlag);
        if(glGetError()!=GL_NO_ERROR || !parameters.valid())return reject("alpha-post-ordinary-state");
    }
    ImpostorMeshSourceStreamInput input;
    const auto field=[&](LLVertexBuffer::AttributeType type)->ImpostorMeshSourceStreamField {
        if(!buffer->hasDataType(type))return {};const auto offset=std::uint64_t(buffer->getOffset(type));if(offset>buffer->getSize())return {};
        return {buffer->getMappedData()+std::size_t(offset),std::size_t(buffer->getSize()-offset),LLVertexBuffer::sTypeSize[type]};
    };
    input.positions=field(LLVertexBuffer::TYPE_VERTEX);input.uvs=field(LLVertexBuffer::TYPE_TEXCOORD0);input.colors=field(LLVertexBuffer::TYPE_COLOR);
    if(rigged)input.weights=field(LLVertexBuffer::TYPE_WEIGHT4);input.indices=buffer->getMappedIndices();input.indexBytes=buffer->getIndicesSize();
    input.first=draw.mStart;input.last=draw.mEnd;input.offset=draw.mOffset;input.count=draw.mCount;input.paletteSize=slots;input.indexed=indexed;input.rigged=rigged;
    std::vector<ImpostorMaterialAlphaStreamRun> runs;
    if(!captureImpostorMaterialAlphaStream(input,ranges,runs) || runs.size()>ImpostorMaterialSourcePacket::maxDraws-collector.nativeRuns())
        return reject("alpha-post-exact-stream");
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
            sizeof(GrassDrawMatrices)+sizeof(ImpostorMaterialAlphaDraw)+pose.skin.joints.size()*sizeof(std::array<float,12>);
    }
    for(std::size_t slot=0;slot<slots;++slot)if(used[slot]) {
        if(!impostorMeshSourceMaterialImage(draw,palette,slot,images[slot],diagnostic) ||
           !queryImpostorIndexedTextureSampling(textureApi,images[slot],samplers[slot],gGLManager.mHasAnisotropic,sampling[slot],&diagnostic)) {
            collector.cancel(diagnostic.c_str());return false;
        }
        const auto* cached=collector.cachedPbrTexture(images[slot],samplers[slot]);
        if(cached){if(!impostor_indexed_sampler_detail::matches(sampling[slot],*cached))return reject("alpha-post-sampled-image-changed");
            bool prior=false;for(std::size_t at=0;at<slot;++at)prior|=used[at]&&images[at]==images[slot]&&samplers[at]==samplers[slot];
            if(!prior && !collector.ownsAlphaTexture(sweep,images[slot],samplers[slot]))
                source+=sampling[slot].totalBytes+sizeof(SkyTextureSnapshot)+sampling[slot].mips.size()*sizeof(SkyTextureMip);
        }
        else {bool prior=false;for(std::size_t at=0;at<slot;++at)prior|=used[at]&&images[at]==images[slot]&&samplers[at]==samplers[slot];
            if(!prior){uncached[slot]=true;bytes+=sampling[slot].totalBytes;source+=sampling[slot].totalBytes+sizeof(SkyTextureSnapshot)+sampling[slot].mips.size()*sizeof(SkyTextureMip);}}
    }
    if(bytes>ImpostorMaterialSourceCapture::maxTextureBytes-collector.textureBytes() || !budget.reserveReadback(bytes,source))return reject("alpha-post-readback-budget");
    for(std::size_t slot=0;slot<slots;++slot)if(uncached[slot]) {
        if(!impostorMeshSourceMaterialImage(draw,palette,slot,images[slot],diagnostic)){collector.cancel(diagnostic.c_str());return false;}
        SkyTextureSnapshot pixels;std::array<GLint,4> swizzle{};const Id id=0x5000000+collector.globalPhysicalDraws()*32+slot+1;
        if(captureImpostorDiffuseAttachmentTexture2D(textureApi,images[slot],samplers[slot],gGLManager.mHasAnisotropic,SkyTextureRole::Environment,id,pixels,
            &diagnostic,&swizzle,sampling[slot].totalBytes)!=SkyTextureCheck::Ready || swizzle!=sampling[slot].swizzle ||
           !impostor_indexed_sampler_detail::matches(sampling[slot],pixels)){collector.cancel(diagnostic.c_str());return false;}
        pixels.revision=1;if(!collector.cachePbrTexture(images[slot],samplers[slot],pixels)){diagnostic=collector.diagnostic();return false;}
    }
    std::vector<ImpostorAlphaPostDrawSource> sources;std::vector<std::uint16_t> nodes;std::vector<ImpostorMeshSourceRunSpan> spans;
    for(const auto& run:runs) {
        ImpostorAlphaPostDrawSource part;part.parameters=parameters;part.geometry.resource=(Id(collector.globalPhysicalDraws()+1)<<16)|(Id(run.node)+1);part.geometry.revision=1;
        part.geometry.vertices=run.vertices.data();part.geometry.vertexCount=run.vertices.size();part.geometry.indices=run.indices.data();part.geometry.indexCount=run.indices.size();
        part.geometry.texture=collector.cachedPbrTexture(images[run.texture],samplers[run.texture]);part.geometry.textureMatrix=animation;part.geometry.state=state;part.geometry.skinned=rigged;
        for(unsigned lane=0;lane<4;++lane)part.geometry.state.textureSwizzle[lane]=sampling[run.texture].swizzle[lane];
        sources.push_back(part);nodes.push_back(run.node);spans.push_back(run.span);
    }
    if(!collector.appendAlphaPhysical(sweep,serial,sources,nodes,spans,draw.mOffset,draw.mCount,pose)){diagnostic=collector.diagnostic();return false;}
    return true;
}
}
