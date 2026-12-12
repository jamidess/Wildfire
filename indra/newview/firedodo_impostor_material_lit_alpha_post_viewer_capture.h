#pragma once
#include "firedodo_impostor_material_alpha_post_viewer_capture.h"
#include "firedodo_impostor_material_legacy_viewer_capture.h"
#include "firedodo_impostor_material_lit_alpha_post_source_stream.h"
#include "firedodo_gl_legacy_alpha_capture.h"
#include "firedodo_gl_pbr_alpha_capture.h"

namespace firedodo_impostor_viewer_detail {
// The older forward observers read narrowly typed uniform destinations. Prove
// every consumed shape and each indexed array element before calling them.
inline bool impostorMaterialLitAlphaUniformLayout(LLGLSLShader* shader,bool rigged,bool pbr,bool normal,bool specular,std::string& diagnostic,
    bool nativeModern=false) {
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
    if(!shader || !shader->mProgramObject || !glGetProgramiv || !glGetActiveUniform || !glGetUniformLocation)return reject("lit-alpha-uniform-api");
    GLint current=0,linked=0,count=0,capacity=0;glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    glGetProgramiv(shader->mProgramObject,GL_LINK_STATUS,&linked);glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORMS,&count);
    glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORM_MAX_LENGTH,&capacity);
    if(glGetError()!=GL_NO_ERROR || GLuint(current)!=shader->mProgramObject || !linked || count<=0 || count>4096 || capacity<=0 || capacity>4096)
        return reject("lit-alpha-linked-program");
    struct Uniform {const char* name;GLenum type;GLint count;bool required=true;bool found=false;};
    std::vector<Uniform> fields{{rigged?"projection_matrix":"modelview_projection_matrix",GL_FLOAT_MAT4,1},
        {"modelview_matrix",GL_FLOAT_MAT4,1},{"texture_matrix0",GL_FLOAT_MAT4,1},{"diffuseMap",GL_SAMPLER_2D,1},
        {"waterPlane",GL_FLOAT_VEC4,1},{"waterSign",GL_FLOAT,1},{"mirror_flag",GL_FLOAT,1,false},
        {"light_position",GL_FLOAT_VEC4,8},{"light_direction",GL_FLOAT_VEC3,8},{"light_attenuation",GL_FLOAT_VEC4,8},{"light_diffuse",GL_FLOAT_VEC3,8}};
    if(rigged)fields.push_back({"matrixPalette",GL_FLOAT_MAT3x4,110});else fields.push_back({"normal_matrix",GL_FLOAT_MAT3,1});
    if(pbr) {
        fields.push_back({"metallicFactor",GL_FLOAT,1});fields.push_back({"roughnessFactor",GL_FLOAT,1});fields.push_back({"emissiveColor",GL_FLOAT_VEC3,1});
        fields.push_back({"bumpMap",GL_SAMPLER_2D,1});fields.push_back({"specularMap",GL_SAMPLER_2D,1});fields.push_back({"emissiveMap",GL_SAMPLER_2D,1});
        fields.push_back({"light_deferred_attenuation",GL_FLOAT_VEC2,8});fields.push_back({"is_particle",GL_INT,1,false});
        for(const auto* name:{"texture_base_color_transform","texture_normal_transform","texture_metallic_roughness_transform","texture_emissive_transform"})fields.push_back({name,GL_FLOAT_VEC4,2});
    } else {
        fields.push_back({"specular_color",GL_FLOAT_VEC4,1});fields.push_back({"env_intensity",GL_FLOAT,1});fields.push_back({"emissive_brightness",GL_FLOAT,1});
        if(normal)fields.push_back({"bumpMap",GL_SAMPLER_2D,1});if(specular)fields.push_back({"specularMap",GL_SAMPLER_2D,1});
    }
    std::vector<GLchar> name(std::size_t(capacity),0);
    for(GLint at=0;at<count;++at) {
        GLsizei length=0;GLint size=0;GLenum type=0;glGetActiveUniform(shader->mProgramObject,GLuint(at),capacity,&length,&size,&type,name.data());
        if(glGetError()!=GL_NO_ERROR || length<=0 || length>=capacity)return reject("lit-alpha-uniform-metadata");
        const std::string observed(name.data(),std::size_t(length));
        for(auto& field:fields) {
            const std::string base(field.name);const bool array=field.count>1;
            if(observed==base || (array && observed==base+"[0]")) {
                if(field.found || type!=field.type || size!=field.count)return reject("lit-alpha-uniform-type-or-array-extent");field.found=true;
            } else if(observed.size()>base.size() && observed.compare(0,base.size(),base)==0 && observed[base.size()]=='[')
                return reject("lit-alpha-unexpected-indexed-uniform");
        }
    }
    for(const auto& field:fields) {
        const auto location=glGetUniformLocation(shader->mProgramObject,field.name);
        if(glGetError()!=GL_NO_ERROR || (field.required && !field.found) || (field.found && location<0) || (!field.found && location>=0))
            return reject("lit-alpha-uniform-presence");
        if(field.found && field.count>1)for(GLint element=0;element<field.count;++element) {
            const auto indexed=std::string(field.name)+"["+std::to_string(element)+"]";
            if(glGetUniformLocation(shader->mProgramObject,indexed.c_str())<0 || glGetError()!=GL_NO_ERROR)return reject("lit-alpha-uniform-element-location");
        }
    }
    // Source material lighting admits no screen/depth/shadow/hero dependency.
    // The modern route separately witnesses both default cube arrays and their
    // exact source-eye UBO before and after retaining a native publication.
    for(const auto* inactive:{"sceneMap","sceneDepth","shadowMap0","shadowMap1","shadowMap2","shadowMap3","depthMap","heroProbes","planarMirror","minimum_alpha"})
        if(glGetUniformLocation(shader->mProgramObject,inactive)>=0 || glGetError()!=GL_NO_ERROR)return reject("lit-alpha-unowned-linked-input");
    if(!nativeModern)for(const auto* inactive:{"reflectionProbes","irradianceProbes"})
        if(glGetUniformLocation(shader->mProgramObject,inactive)>=0 || glGetError()!=GL_NO_ERROR)return reject("lit-alpha-unowned-linked-probe-input");
    return true;
}

template<class Budget,class CaptureInputs>
bool captureImpostorMaterialLitAlphaViewerDraw(LLDrawInfo& draw,LLVOAvatar* avatar,LLGLSLShader* actualShader,bool rigged,unsigned sweep,
    const std::vector<firedodo_native::ImpostorMeshSourceFaceRange>& ranges,const std::array<LLViewerTexture*,4>& owners,
    firedodo_native::Id serial,firedodo_native::ImpostorMaterialSourceCapture& collector,Budget& budget,CaptureInputs&& captureInputs,std::string& diagnostic)
{
    using namespace firedodo_native;
    const auto reject=[&](const char* reason){diagnostic=reason;collector.cancel(reason);return false;};
    const bool pbr=draw.mGLTFMaterial.notNull(),legacy=!pbr && draw.mMaterial.notNull();
    if(!pbr && !legacy)return captureImpostorMaterialAlphaViewerDraw(draw,avatar,actualShader,rigged,sweep,ranges,serial,collector,budget,diagnostic);
    const bool sceneProbes=gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes");
    const bool nativeModern=LLPipeline::sReflectionProbesEnabled && gSavedSettings.getBOOL("RenderReflectionsEnabled") &&
        (sceneProbes?(LLPipeline::sReflectionProbeLevel>=1 && LLPipeline::sReflectionProbeLevel<=3):
            LLPipeline::sReflectionProbeLevel==0) &&
        gSavedSettings.getS32("RenderReflectionProbeLevel")==LLPipeline::sReflectionProbeLevel;
    if(!collector.valid() || !avatar || sweep>=2 || !serial || ranges.empty() || !draw.mCount || draw.mHasGlow || draw.mBump || !draw.mVertexBuffer || draw.mEnd<draw.mStart ||
       !LLPipeline::sImpostorRender || !LLPipeline::sShadowRender || LLPipeline::sReflectionRender || LLPipeline::sRenderingHUDs ||
       (rigged && (draw.mAvatar!=avatar || !draw.mSkinInfo)) ||
       (!nativeModern && (LLPipeline::sReflectionProbesEnabled || gSavedSettings.getBOOL("RenderReflectionsEnabled"))))return reject("lit-alpha-scope-or-owner");
    auto* buffer=draw.mVertexBuffer.get();auto* shader=LLGLSLShader::sCurBoundShaderPtr;const unsigned mask=draw.mShaderMask;
    const bool normal=legacy && (mask&8u),specular=legacy && (mask&4u);
    auto* base=pbr?&gDeferredPBRAlphaProgram:&gDeferredMaterialProgram[mask&15u];
    if(!shader || shader!=actualShader || shader!=(rigged?base->mRiggedVariant:base) || !shader->mProgramObject ||
       bool(shader->mDefines.count("HAS_SKIN"))!=rigged || shader->mDefines.count("FOR_IMPOSTOR") || shader->mDefines.count("HAS_SUN_SHADOW") ||
       (pbr?(draw.mGLTFMaterial->mAlphaMode!=LLGLTFMaterial::ALPHA_MODE_BLEND || shader->mDefines.count("HAS_ALPHA_MASK") ||
        !shader->mDefines.count("HAS_NORMAL_MAP") || !shader->mDefines.count("HAS_SPECULAR_MAP") || !shader->mDefines.count("HAS_EMISSIVE_MAP")):
        (mask>=32 || (mask&3u)!=1u || bool(mask&16u)!=rigged || bool(shader->mDefines.count("HAS_NORMAL_MAP"))!=normal ||
         bool(shader->mDefines.count("HAS_SPECULAR_MAP"))!=specular)) ||
       gPipeline.mHeroProbeManager.isMirrorPass() || gPipeline.mHeroProbeManager.isRenderingPlanarMirror() || buffer->hasDataType(LLVertexBuffer::TYPE_EMISSIVE))return reject("lit-alpha-linked-permutation");
    if(nativeModern && (shader->mShaderLevel<3 || !shader->mFeatures.hasReflectionProbes || shader->mDefines.count("SSR")))
        return reject("lit-alpha-native-default-program-profile");
    const auto mode=shader->mDefines.find("DIFFUSE_ALPHA_MODE");
    if(mode==shader->mDefines.end() || mode->second!="1" || draw.mTextureList.size()>1 || buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=2 ||
       !buffer->getMappedData() || !buffer->getMappedIndices() || draw.mEnd>=buffer->getNumVerts() ||
       draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset)return reject("lit-alpha-physical-range-or-mode");
    if(!impostorMaterialLitAlphaUniformLayout(shader,rigged,pbr,normal,specular,diagnostic,nativeModern) ||
       !(pbr?impostorMaterialVertexLayout(draw,rigged,diagnostic):impostorMaterialLegacyVertexLayout(draw,rigged,normal,specular,diagnostic)) ||
       !impostorMaterialLegacyMirrorState(shader,diagnostic)){collector.cancel(diagnostic.c_str());return false;}
    struct Api {
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
        decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    AlphaBlendDrawState state;GrassDrawMatrices pose;std::array<float,16> animation{};std::array<std::uint32_t,4> images{},samplers{};
    LegacyAlphaMaterial legacyMaterial;LegacyAlphaLights legacyLights;PbrAlphaMaterial pbrMaterial;PbrAlphaLights pbrLights;
    if(pbr) {
        if(!capturePbrAlphaBlendDrawState(api,shader->mProgramObject,rigged,false,pbrMaterial,state,pose,animation,images,samplers,diagnostic) ||
           !capturePbrAlphaBlendLights(api,shader->mProgramObject,pbrLights,diagnostic)){collector.cancel(diagnostic.c_str());return false;}
        GLint particle=0;const auto particleLocation=glGetUniformLocation(shader->mProgramObject,"is_particle");if(particleLocation>=0)glGetUniformiv(shader->mProgramObject,particleLocation,&particle);
        if(glGetError()!=GL_NO_ERROR || particle!=0 || pbrMaterial.doubleSided!=draw.mGLTFMaterial->mDoubleSided)return reject("lit-alpha-pbr-particle-or-sides");
    } else {
        std::array<std::uint32_t,3> image3{},sampler3{};
        if(!captureLegacyAlphaBlendDrawState(api,shader->mProgramObject,rigged,normal,specular,legacyMaterial,state,pose,animation,image3,sampler3,diagnostic) ||
           !captureLegacyAlphaBlendLights(api,shader->mProgramObject,legacyLights,diagnostic)){collector.cancel(diagnostic.c_str());return false;}
        std::copy(image3.begin(),image3.end(),images.begin());std::copy(sampler3.begin(),sampler3.end(),samplers.begin());
        if(legacyMaterial.emissiveBrightness!=(draw.mFullbright?1.f:0.f))return reject("lit-alpha-legacy-fullbright-factor");
    }
    if((rigged && !captureDirectionalShadowSkinPalette(api,shader->mProgramObject,pose.skin,diagnostic)) ||
       !validImpostorLitAlphaPostState(state,rigged,sweep,collector.alphaSkipScreenCopy(sweep))){collector.cancel(diagnostic.empty()?"lit-alpha-effective-state":diagnostic.c_str());return false;}
    ImpostorMaterialAlphaLighting lighting;
    if(!captureInputs(*shader,pbr,lighting) || !collector.witnessAlphaLitInputs(sweep,lighting)){collector.cancel(diagnostic.empty()?"lit-alpha-lighting-inputs":diagnostic.c_str());return false;}
    const auto field=[&](LLVertexBuffer::AttributeType kind)->ImpostorMeshSourceStreamField {
        if(!buffer->hasDataType(kind))return {};const auto offset=std::uint64_t(buffer->getOffset(kind));if(offset>buffer->getSize())return {};
        return {buffer->getMappedData()+std::size_t(offset),std::size_t(buffer->getSize()-offset),LLVertexBuffer::sTypeSize[kind]};
    };
    ImpostorMaterialLegacyStreamInput legacyInput;ImpostorMaterialPbrStreamInput pbrInput;
    const auto baseInput=[&](ImpostorMeshSourceStreamInput& input){input.positions=field(LLVertexBuffer::TYPE_VERTEX);input.normals=field(LLVertexBuffer::TYPE_NORMAL);
        input.uvs=field(LLVertexBuffer::TYPE_TEXCOORD0);input.colors=field(LLVertexBuffer::TYPE_COLOR);if(rigged)input.weights=field(LLVertexBuffer::TYPE_WEIGHT4);
        input.indices=buffer->getMappedIndices();input.indexBytes=buffer->getIndicesSize();input.first=draw.mStart;input.last=draw.mEnd;
        input.offset=draw.mOffset;input.count=draw.mCount;input.paletteSize=1;input.rigged=rigged;};
    baseInput(legacyInput);baseInput(pbrInput);legacyInput.hasNormal=normal;legacyInput.hasSpecular=specular;
    if(normal){legacyInput.tangents=field(LLVertexBuffer::TYPE_TANGENT);legacyInput.normalUV=field(LLVertexBuffer::TYPE_TEXCOORD1);}
    if(specular)legacyInput.specularUV=field(LLVertexBuffer::TYPE_TEXCOORD2);pbrInput.tangents=field(LLVertexBuffer::TYPE_TANGENT);
    std::vector<ImpostorMaterialLegacyStreamRun> legacyRuns;std::vector<ImpostorMaterialPbrStreamRun> pbrRuns;
    if(!(pbr?captureImpostorMaterialLitPbrAlphaStream(pbrInput,ranges,pbrRuns):captureImpostorMaterialLitLegacyAlphaStream(legacyInput,ranges,legacyRuns)))return reject("lit-alpha-exact-stream");
    const auto count=pbr?pbrRuns.size():legacyRuns.size();if(count>ImpostorMaterialSourcePacket::maxDraws-collector.nativeRuns())return reject("lit-alpha-global-run-budget");
    struct TextureApi {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;decltype(::glGetSamplerParameteriv) glGetSamplerParameteriv=::glGetSamplerParameteriv;
        decltype(::glGetSamplerParameterfv) glGetSamplerParameterfv=::glGetSamplerParameterfv;decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;decltype(&::glGetError) glGetError=&::glGetError;
    } textureApi;
    const unsigned roles=pbr?4u:3u;const std::array<bool,4> active{{true,pbr||normal,pbr||specular,pbr}};
    const auto family=pbr?ImpostorMaterialAlphaBank::Pbr:ImpostorMaterialAlphaBank::Legacy;
    const bool neutral=!pbr && (!normal || !specular);const bool newNeutral=neutral && !collector.cachedLegacyNeutralTexture();
    std::array<ImpostorIndexedTextureSampling,4> sampling{};std::array<bool,4> uncached{};
    std::uint64_t bytes=newNeutral?4:0,source=sizeof(ImpostorMaterialFullbrightPhysical);
    if(neutral && !collector.ownsAlphaTexture(sweep,0,0,family))source+=4+sizeof(SkyTextureSnapshot)+sizeof(SkyTextureMip);
    const auto logical=[&](const auto& runs,std::size_t vertexBytes,std::size_t drawBytes){for(const auto& run:runs)
        source+=run.vertices.size()*vertexBytes+run.indices.size()*4+drawBytes+sizeof(GrassDrawMatrices)+sizeof(ImpostorMaterialLitAlphaDraw)+
            sizeof(ImpostorMaterialAlphaEvent)+pose.skin.joints.size()*sizeof(std::array<float,12>);};
    if(pbr)logical(pbrRuns,sizeof(PbrMeshVertex),sizeof(PbrAlphaDraw));else logical(legacyRuns,sizeof(LegacyMaterialVertex),sizeof(LegacyAlphaDraw));
    for(unsigned role=0;role<roles;++role)if(active[role]) {
        if(!impostorMaterialImageOwner(owners[role],images[role],diagnostic) ||
           !queryImpostorIndexedTextureSampling(textureApi,images[role],samplers[role],gGLManager.mHasAnisotropic,sampling[role],&diagnostic)){collector.cancel(diagnostic.c_str());return false;}
        for(unsigned lane=0;lane<4;++lane)(pbr?pbrMaterial.textureSwizzles[role]:legacyMaterial.textureSwizzles[role])[lane]=sampling[role].swizzle[lane];
        const auto* cached=collector.cachedPbrTexture(images[role],samplers[role]);
        if(cached && !impostor_indexed_sampler_detail::matches(sampling[role],*cached))return reject("lit-alpha-material-image-changed");
        bool prior=false;for(unsigned before=0;before<role;++before)prior|=active[before] && images[before]==images[role] && samplers[before]==samplers[role];
        if(!prior) {
            if(!collector.ownsAlphaTexture(sweep,images[role],samplers[role],family))source+=sampling[role].totalBytes+sizeof(SkyTextureSnapshot)+sampling[role].mips.size()*sizeof(SkyTextureMip);
            if(!cached){uncached[role]=true;bytes+=sampling[role].totalBytes;}
        }
    }
    if(bytes>ImpostorMaterialSourceCapture::maxTextureBytes-collector.textureBytes() || !budget.reserveReadback(bytes,source))return reject("lit-alpha-material-budget");
    for(unsigned role=0;role<roles;++role)if(uncached[role]) {
        if(!impostorMaterialImageOwner(owners[role],images[role],diagnostic)){collector.cancel(diagnostic.c_str());return false;}
        SkyTextureSnapshot pixels;std::array<GLint,4> swizzle{};const Id id=0x6000000+collector.globalPhysicalDraws()*4+role+1;
        if(captureImpostorDiffuseAttachmentTexture2D(textureApi,images[role],samplers[role],gGLManager.mHasAnisotropic,SkyTextureRole::Environment,id,pixels,&diagnostic,&swizzle,sampling[role].totalBytes)!=SkyTextureCheck::Ready ||
           swizzle!=sampling[role].swizzle || !impostor_indexed_sampler_detail::matches(sampling[role],pixels)){collector.cancel(diagnostic.c_str());return false;}
        pixels.revision=1;if(!collector.cachePbrTexture(images[role],samplers[role],pixels)){diagnostic=collector.diagnostic();return false;}
    }
    if(neutral && !collector.ensureLegacyNeutralTexture()){diagnostic=collector.diagnostic();return false;}
    std::vector<std::uint16_t> nodes;std::vector<ImpostorMeshSourceRunSpan> spans;
    if(pbr) {
        std::vector<PbrAlphaDrawSource> sources;
        for(const auto& run:pbrRuns) {PbrAlphaDrawSource part;part.resource=(Id(collector.globalPhysicalDraws()+1)<<16)|(Id(run.node)+1);part.revision=1;
            part.vertices=run.vertices.data();part.vertexCount=run.vertices.size();part.indices=run.indices.data();part.indexCount=run.indices.size();
            part.material=pbrMaterial;part.hasLights=true;part.lights=pbrLights;part.state=state;part.textureMatrix=animation;part.skinned=rigged;
            for(unsigned role=0;role<4;++role)part.textures[role]=collector.cachedPbrTexture(images[role],samplers[role]);
            sources.push_back(part);nodes.push_back(run.node);spans.push_back(run.span);}
        if(!collector.appendPbrAlphaPhysical(sweep,serial,sources,nodes,spans,draw.mOffset,draw.mCount,pose)){diagnostic=collector.diagnostic();return false;}
    } else {
        std::vector<LegacyAlphaDrawSource> sources;
        for(const auto& run:legacyRuns) {LegacyAlphaDrawSource part;part.resource=(Id(collector.globalPhysicalDraws()+1)<<16)|(Id(run.node)+1);part.revision=1;
            part.vertices=run.vertices.data();part.vertexCount=run.vertices.size();part.indices=run.indices.data();part.indexCount=run.indices.size();
            part.material=legacyMaterial;part.hasLights=true;part.lights=legacyLights;part.state=state;part.textureMatrix=animation;part.skinned=rigged;
            for(unsigned role=0;role<3;++role)part.textures[role]=active[role]?collector.cachedPbrTexture(images[role],samplers[role]):collector.cachedLegacyNeutralTexture();
            sources.push_back(part);nodes.push_back(run.node);spans.push_back(run.span);}
        if(!collector.appendLegacyAlphaPhysical(sweep,serial,sources,nodes,spans,draw.mOffset,draw.mCount,pose)){diagnostic=collector.diagnostic();return false;}
    }
    return true;
}
}
