// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_impostor_material_viewer_capture.h"
#include "firedodo_impostor_material_legacy_source_stream.h"
#include "firedodo_native_legacy_material_capture.h"

namespace firedodo_impostor_viewer_detail {
// The common legacy capture helper predates strict reflected uniform checks.
// Certify every payload it can read before allowing any uniform value query.
inline bool impostorMaterialLegacyUniformLayout(LLGLSLShader* shader,bool rigged,bool normalMap,bool specularMap,
    bool masked,std::string& diagnostic)
{
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
    if(!shader || !shader->mProgramObject || !glGetProgramiv || !glGetActiveUniform || !glGetUniformLocation ||
       !glGetUniformfv || !glGetUniformiv)return reject("material-legacy-source-uniform-api");
    GLint current=0,linked=0,count=0,capacity=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    glGetProgramiv(shader->mProgramObject,GL_LINK_STATUS,&linked);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORMS,&count);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORM_MAX_LENGTH,&capacity);
    if(glGetError()!=GL_NO_ERROR || current<=0 || GLuint(current)!=shader->mProgramObject || !linked ||
       count<=0 || count>4096 || capacity<=0 || capacity>4096)
        return reject("material-legacy-source-uniform-program");
    struct Uniform {const char* name;GLenum type;GLint count;bool required;bool found=false;};
    std::vector<Uniform> uniforms{
        {rigged?"projection_matrix":"modelview_projection_matrix",GL_FLOAT_MAT4,1,true},
        {"modelview_matrix",GL_FLOAT_MAT4,1,true},
        {"texture_matrix0",GL_FLOAT_MAT4,1,true},
        {"specular_color",GL_FLOAT_VEC4,1,true},
        {"env_intensity",GL_FLOAT,1,true},
        {"emissive_brightness",GL_FLOAT,1,true},
        {"diffuseMap",GL_SAMPLER_2D,1,true},
        {"mirror_flag",GL_FLOAT,1,false},
        {"has_planar_mirror",GL_INT,1,false}};
    if(rigged)uniforms.push_back({"matrixPalette",GL_FLOAT_MAT3x4,GLint(firedodo_native::SkinPalette::maxJoints),true});
    else uniforms.push_back({"normal_matrix",GL_FLOAT_MAT3,1,true});
    if(masked)uniforms.push_back({"minimum_alpha",GL_FLOAT,1,true});
    if(normalMap)uniforms.push_back({"bumpMap",GL_SAMPLER_2D,1,true});
    if(specularMap)uniforms.push_back({"specularMap",GL_SAMPLER_2D,1,true});
    std::vector<GLchar> name(static_cast<std::size_t>(capacity));
    for(GLint at=0;at<count;++at) {
        GLsizei length=0;GLint size=0;GLenum type=0;
        glGetActiveUniform(shader->mProgramObject,GLuint(at),capacity,&length,&size,&type,name.data());
        if(glGetError()!=GL_NO_ERROR || length<=0 || length>=capacity)
            return reject("material-legacy-source-uniform-metadata");
        std::string observed(name.data(),std::size_t(length));
        if(observed=="matrixPalette[0]")observed="matrixPalette";
        for(auto& uniform:uniforms)if(observed==uniform.name) {
            if(uniform.found || type!=uniform.type || size!=uniform.count)
                return reject("material-legacy-source-uniform-type-or-extent");
            uniform.found=true;
        }
    }
    for(const auto& uniform:uniforms) {
        const auto location=glGetUniformLocation(shader->mProgramObject,uniform.name);
        if(glGetError()!=GL_NO_ERROR || (uniform.required && !uniform.found) ||
           (uniform.found && location<0) || (!uniform.found && location>=0))
            return reject("material-legacy-source-uniform-presence");
    }
    return true;
}
inline bool impostorMaterialLegacyVertexLayout(LLDrawInfo& draw,bool rigged,bool normalMap,bool specularMap,std::string& diagnostic)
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
    const std::array<Attribute,8> attributes{{
        {"position",LLVertexBuffer::TYPE_VERTEX,3,GL_FLOAT,false},
        {"normal",LLVertexBuffer::TYPE_NORMAL,3,GL_FLOAT,false},
        {"texcoord0",LLVertexBuffer::TYPE_TEXCOORD0,2,GL_FLOAT,false},
        {"diffuse_color",LLVertexBuffer::TYPE_COLOR,4,GL_UNSIGNED_BYTE,true},
        {"tangent",LLVertexBuffer::TYPE_TANGENT,4,GL_FLOAT,false},
        {"weight4",LLVertexBuffer::TYPE_WEIGHT4,4,GL_FLOAT,false},
        {"texcoord1",LLVertexBuffer::TYPE_TEXCOORD1,2,GL_FLOAT,false},
        {"texcoord2",LLVertexBuffer::TYPE_TEXCOORD2,2,GL_FLOAT,false}}};
    for(const auto& attribute:attributes) {
        if(attribute.kind==LLVertexBuffer::TYPE_WEIGHT4 && !rigged)continue;
        if((attribute.kind==LLVertexBuffer::TYPE_TANGENT || attribute.kind==LLVertexBuffer::TYPE_TEXCOORD1) && !normalMap)continue;
        if(attribute.kind==LLVertexBuffer::TYPE_TEXCOORD2 && !specularMap)continue;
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
inline bool impostorMaterialLegacyMirrorState(LLGLSLShader* shader,std::string& diagnostic) {
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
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
    return true;
}

template<class Budget>
bool captureImpostorMaterialLegacyViewerDraw(LLDrawInfo& draw,LLVOAvatar* expectedAvatar,unsigned pass,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,const std::array<LLViewerTexture*,4>& owners,
    firedodo_native::Id serial,firedodo_native::ImpostorMaterialSourceCapture& collector,Budget& budget,std::string& diagnostic)
{
    using namespace firedodo_native;
    const auto reject=[&](const char* reason){diagnostic=reason;collector.cancel(reason);return false;};
    if(pass>=24 || !collector.valid() || !expectedAvatar || !serial || !draw.mMaterial || draw.mGLTFMaterial || !draw.mVertexBuffer ||
       !LLPipeline::sImpostorRender || !LLPipeline::sShadowRender || LLPipeline::sReflectionRender || LLPipeline::sRenderingHUDs ||
       ranges.empty() || !draw.mCount || draw.mEnd<draw.mStart || (pass%3==1 && draw.mFullbright) || draw.mHasGlow || draw.mBump)
        return reject("material-legacy-source-scope-pass-or-owner");
    const bool rigged=pass>=12,normal=(pass%12)>=6,specular=(pass%6)>=3,masked=pass%3==1;
    if(rigged && (draw.mAvatar!=expectedAvatar || !draw.mSkinInfo))return reject("material-legacy-source-skin-owner");
    const std::array<unsigned,12> shaderIndices{{0,2,3,4,6,7,8,10,11,12,14,15}};
    auto* base=&gDeferredMaterialProgram[shaderIndices[pass%12]];auto* shader=LLGLSLShader::sCurBoundShaderPtr;
    if(!shader || shader!=(rigged?base->mRiggedVariant:base) || !shader->mProgramObject ||
       bool(shader->mDefines.count("HAS_SKIN"))!=rigged || bool(shader->mDefines.count("HAS_NORMAL_MAP"))!=normal ||
       bool(shader->mDefines.count("HAS_SPECULAR_MAP"))!=specular ||
       !(shader->mDefines.count("HAS_EMISSIVE") || LLGLSLShader::sGlobalDefines.count("HAS_EMISSIVE")))
        return reject("material-legacy-source-linked-permutation");
    const auto alphaMode=shader->mDefines.find("DIFFUSE_ALPHA_MODE");
    if(alphaMode==shader->mDefines.end() || alphaMode->second!=(masked?"2":pass%3==2?"3":"0"))
        return reject("material-legacy-source-alpha-permutation");
    auto* buffer=draw.mVertexBuffer.get();
    if(buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=sizeof(U16) ||
       !buffer->getMappedData() || !buffer->getMappedIndices() || draw.mEnd>=buffer->getNumVerts() ||
       draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset)
        return reject("material-legacy-source-cpu-mirror-range");
    if(!impostorMaterialLegacyUniformLayout(shader,rigged,normal,specular,masked,diagnostic) ||
       !impostorMaterialLegacyVertexLayout(draw,rigged,normal,specular,diagnostic) || !impostorMaterialLegacyMirrorState(shader,diagnostic)) {
        collector.cancel(diagnostic.c_str());return false;
    }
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
    LegacyMaterialMaterial material;GrassDrawMatrices pose;std::array<float,16> animation{};
    std::array<std::uint32_t,3> images{},samplers{};
    if(!captureLegacyMaterialDrawState(api,shader->mProgramObject,rigged,normal,specular,
        masked?LegacyMaterialAlphaMode::AlphaMask:pass%3==2?LegacyMaterialAlphaMode::Emissive:LegacyMaterialAlphaMode::Opaque,
        material,pose,animation,images,samplers,diagnostic) ||
       (rigged && !captureDirectionalShadowSkinPalette(api,shader->mProgramObject,pose.skin,diagnostic))) {
        collector.cancel(diagnostic.empty()?"material-legacy-source-linked-state":diagnostic.c_str());return false;
    }
    if(material.emissiveBrightness!=(draw.mFullbright?1.f:0.f) ||
       (masked && std::memcmp(&material.minimumAlpha,&draw.mAlphaMaskCutoff,sizeof(float))!=0))
        return reject("material-legacy-source-brightness-or-cutoff");
    ImpostorMaterialRasterState state;GLboolean depthWrite=GL_FALSE;GLint function=0,cull=0,front=0,current=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);glGetBooleanv(GL_DEPTH_WRITEMASK,&depthWrite);
    glGetIntegerv(GL_DEPTH_FUNC,&function);glGetIntegerv(GL_CULL_FACE_MODE,&cull);glGetIntegerv(GL_FRONT_FACE,&front);
    state.depthTest=glIsEnabled(GL_DEPTH_TEST)!=0;state.depthWrite=depthWrite!=0;state.depthFunction=function;
    state.cullEnabled=glIsEnabled(GL_CULL_FACE)!=0;state.cullFace=cull;state.frontFace=front;
    if(!glGetBooleani_v || !glIsEnabledi)return reject("material-legacy-source-indexed-raster-api");
    for(unsigned plane=0;plane<4;++plane){GLboolean mask[4]={};glGetBooleani_v(GL_COLOR_WRITEMASK,plane,mask);state.colorWriteMasks[plane]=0;
        for(unsigned lane=0;lane<4;++lane)if(mask[lane])state.colorWriteMasks[plane]|=std::uint8_t(1u<<lane);
        state.blendEnabled|=glIsEnabledi(GL_BLEND,plane)!=0;}
    if(glGetError()!=GL_NO_ERROR || GLuint(current)!=shader->mProgramObject || !state.valid())return reject("material-legacy-source-raster-state");
    ImpostorMaterialLegacyStreamInput input;
    const auto field=[&](LLVertexBuffer::AttributeType kind)->ImpostorMeshSourceStreamField{
        if(!buffer->hasDataType(kind))return {};const auto offset=std::uint64_t(buffer->getOffset(kind));if(offset>buffer->getSize())return {};
        return {buffer->getMappedData()+std::size_t(offset),std::size_t(buffer->getSize()-offset),LLVertexBuffer::sTypeSize[kind]};
    };
    input.positions=field(LLVertexBuffer::TYPE_VERTEX);input.normals=field(LLVertexBuffer::TYPE_NORMAL);
    input.uvs=field(LLVertexBuffer::TYPE_TEXCOORD0);input.colors=field(LLVertexBuffer::TYPE_COLOR);
    if(normal){input.normalUV=field(LLVertexBuffer::TYPE_TEXCOORD1);input.tangents=field(LLVertexBuffer::TYPE_TANGENT);}
    if(specular)input.specularUV=field(LLVertexBuffer::TYPE_TEXCOORD2);if(rigged)input.weights=field(LLVertexBuffer::TYPE_WEIGHT4);
    input.hasNormal=normal;input.hasSpecular=specular;input.indices=buffer->getMappedIndices();input.indexBytes=buffer->getIndicesSize();
    input.first=draw.mStart;input.last=draw.mEnd;input.offset=draw.mOffset;input.count=draw.mCount;input.paletteSize=1;input.rigged=rigged;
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
    const std::array<bool,3> active{{true,normal,specular}};
    std::array<ImpostorIndexedTextureSampling,3> sampling{};std::array<bool,3> uncached{};
    // Neutral roles are descriptor-only ownership, not synthetic observations
    // of an unlinked sampler or a viewer atlas. They are never GPU-read here.
    std::uint64_t bytes=(!normal || !specular)?4:0,source=sizeof(ImpostorMaterialSourcePhysical)+
        ((!normal || !specular)?4+sizeof(SkyTextureSnapshot)+sizeof(SkyTextureMip):0);
    for(const auto& range:ranges){if(range.last<range.first)return reject("material-legacy-source-range");
        source+=(std::uint64_t(range.last)-range.first+1)*sizeof(LegacyMaterialVertex)+std::uint64_t(range.count)*sizeof(std::uint32_t)+
            sizeof(LegacyMaterialDraw)+sizeof(GrassDrawMatrices)+sizeof(ImpostorMaterialLegacyDraw)+sizeof(ImpostorMaterialSourceEvent)+
            pose.skin.joints.size()*sizeof(std::array<float,12>);}
    for(unsigned role=0;role<3;++role)if(active[role]){
        if(!impostorMaterialImageOwner(owners[role],images[role],diagnostic) ||
           !queryImpostorIndexedTextureSampling(textureApi,images[role],samplers[role],gGLManager.mHasAnisotropic,sampling[role],&diagnostic)) {
            collector.cancel(diagnostic.c_str());return false;}
        for(unsigned lane=0;lane<4;++lane)material.textureSwizzles[role][lane]=sampling[role].swizzle[lane];
        const auto* cached=collector.cachedPbrTexture(images[role],samplers[role]);
        if(cached){if(!impostor_indexed_sampler_detail::matches(sampling[role],*cached))return reject("material-legacy-source-role-changed");}
        else {bool prior=false;for(unsigned before=0;before<role;++before)prior|=active[before] && images[before]==images[role] && samplers[before]==samplers[role];
            if(!prior){uncached[role]=true;bytes+=sampling[role].totalBytes;source+=sampling[role].totalBytes+sizeof(SkyTextureSnapshot)+sampling[role].mips.size()*sizeof(SkyTextureMip);}}
    }
    if(bytes>ImpostorMaterialSourceCapture::maxTextureBytes-collector.textureBytes() || !budget.reserveReadback(bytes,source))
        return reject("material-legacy-source-readback-budget");
    std::vector<ImpostorMaterialLegacyStreamRun> runs;
    if(!captureImpostorMaterialLegacyStream(input,ranges,runs) || runs.size()>ImpostorMaterialSourcePacket::maxDraws-collector.nativeRuns())
        return reject("material-legacy-source-exact-geometry");
    for(unsigned role=0;role<3;++role)if(uncached[role]){
        if(!impostorMaterialImageOwner(owners[role],images[role],diagnostic)){collector.cancel(diagnostic.c_str());return false;}
        SkyTextureSnapshot pixels;std::array<GLint,4> swizzle{};const Id local=0x3000000+collector.globalPhysicalDraws()*3+role+1;
        if(captureImpostorDiffuseAttachmentTexture2D(textureApi,images[role],samplers[role],gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,local,pixels,&diagnostic,&swizzle,sampling[role].totalBytes)!=SkyTextureCheck::Ready ||
           swizzle!=sampling[role].swizzle || !impostor_indexed_sampler_detail::matches(sampling[role],pixels)) {
            collector.cancel(diagnostic.empty()?"material-legacy-source-owned-role":diagnostic.c_str());return false;}
        pixels.revision=1;if(!collector.cachePbrTexture(images[role],samplers[role],pixels)){diagnostic=collector.diagnostic();return false;}
    }
    if((!normal || !specular) && !collector.ensureLegacyNeutralTexture()){diagnostic=collector.diagnostic();return false;}
    std::vector<LegacyMaterialDrawSource> sources;std::vector<std::uint16_t> nodes;std::vector<ImpostorMeshSourceRunSpan> spans;
    for(const auto& run:runs){LegacyMaterialDrawSource part;part.resource=(Id(collector.globalPhysicalDraws()+1)<<16)|(Id(run.node)+1);part.revision=1;
        part.vertices=run.vertices.data();part.vertexCount=run.vertices.size();part.indices=run.indices.data();part.indexCount=run.indices.size();
        part.material=material;part.textureMatrix=animation;part.skinned=rigged;
        for(unsigned role=0;role<3;++role)part.textures[role]=active[role]?collector.cachedPbrTexture(images[role],samplers[role]):collector.cachedLegacyNeutralTexture();
        sources.push_back(part);nodes.push_back(run.node);spans.push_back(run.span);}
    if(!collector.appendLegacyPhysical(serial,pass,sources,nodes,spans,draw.mOffset,draw.mCount,pose,state)){diagnostic=collector.diagnostic();return false;}
    return true;
}
}

