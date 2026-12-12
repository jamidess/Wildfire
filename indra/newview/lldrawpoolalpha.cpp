/**
 * @file lldrawpoolalpha.cpp
 * @brief LLDrawPoolAlpha class implementation
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "lldrawpoolalpha.h"
#if LL_WINDOWS
#include "firedodo_hud_blinn_prep_proof.h"
#include "firedodo_hud_eep_uniforms.h"
#include <chrono>
#endif

#include "llglheaders.h"
#include "llviewercontrol.h"
#include "llcriticaldamp.h"
#include "llfasttimer.h"
#include "llrender.h"

#include "llcubemap.h"
#include "llsky.h"
#include "lldrawable.h"
#include "llface.h"
#include "llviewercamera.h"
#include "llviewertexturelist.h"    // For debugging
#include "llviewerobjectlist.h" // For debugging
#include "llviewerwindow.h"
#include "pipeline.h"
#include "llviewershadermgr.h"
#include "llviewerregion.h"
#include "lldrawpoolwater.h"
#include "llspatialpartition.h"
#include "llglcommonfunc.h"
#include "llvoavatar.h"
#include "llframetimer.h"
#include "gltfscenemanager.h"
#include "firedodo_render_bridge.h"
#include "firedodo_gl_viewport.h"
#include "firedodo_alpha_sampler_cache.h"
#include "firedodo_alpha_capture.h"
#include "firedodo_gl_alpha_blend_capture.h"
#include "firedodo_gl_legacy_alpha_capture.h"
#include "firedodo_gl_pbr_alpha_capture.h"
#include "firedodo_gl_particle_alpha_capture.h"
#include "firedodo_gl_glow_capture.h"
#include "firedodo_native_alpha_scene_recording.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_simple.h"
#include "firedodo_native_legacy_material_capture.h"
#include "firedodo_native_lighting_parameters.h"
#include "firedodo_impostor_viewer_capture.h"
#include "firedodo_gl_impostor_avatar_targets.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>
#include <string>
#include <vector>

#include "llenvironment.h"

namespace
{
#if !LL_WINDOWS
struct FiredodoImpostorAlphaTargetApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(::glDrawBuffers) glDrawBuffers=::glDrawBuffers;
    decltype(&::glGetError) glGetError=&::glGetError;
};
thread_local firedodo_native::ImpostorAvatarDrawBufferScope firedodoImpostorAlphaTargets;
class FiredodoImpostorAlphaTargetScope
{
    bool mRequested=false,mReady=true;
public:
    FiredodoImpostorAlphaTargetScope(const FiredodoImpostorAlphaTargetScope&)=delete;
    FiredodoImpostorAlphaTargetScope& operator=(const FiredodoImpostorAlphaTargetScope&)=delete;
    FiredodoImpostorAlphaTargetScope()
    {
        mRequested=LLPipeline::sImpostorRender && LLPipeline::sRenderDeferred;
        if(!mRequested)return;
        gGL.flush();FiredodoImpostorAlphaTargetApi api;
        const bool recovered=!firedodoImpostorAlphaTargets.active() || firedodoImpostorAlphaTargets.end(api);
        mReady=recovered && firedodoImpostorAlphaTargets.begin(api);
        if(!mReady)
        {
            firedodoImpostorViewerUnsupported(1,"alpha-post-target-routing-unavailable");
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorAlphaTargets BEGIN_FAIL "
                << firedodoImpostorAlphaTargets.diagnostic() << LL_ENDL;
        }
    }
    ~FiredodoImpostorAlphaTargetScope()
    {
        if(!mRequested || !firedodoImpostorAlphaTargets.active())return;
        gGL.flush();FiredodoImpostorAlphaTargetApi api;
        if(!firedodoImpostorAlphaTargets.end(api))
        {
            firedodoImpostorViewerUnsupported(1,"alpha-post-target-routing-restore-failed");
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorAlphaTargets END_FAIL "
                << firedodoImpostorAlphaTargets.diagnostic() << LL_ENDL;
        }
    }
    bool ready() const {return mReady;}
};
#endif
}

void firedodo_native::discardImpostorAlphaTargetScope()
{
#if !LL_WINDOWS
    firedodoImpostorAlphaTargets.discardForDestroyedTargets();
#endif
}

bool LLDrawPoolAlpha::sShowDebugAlpha = false;
bool LLDrawPoolAlpha::sShowDebugAlphaRigged = false;

#define current_shader (LLGLSLShader::sCurBoundShaderPtr)

LLVector4 LLDrawPoolAlpha::sWaterPlane;

// minimum alpha before discarding a fragment
static const F32 MINIMUM_ALPHA = 0.004f; // ~ 1/255

// minimum alpha before discarding a fragment when rendering impostors
static const F32 MINIMUM_IMPOSTOR_ALPHA = 0.1f;

namespace
{
#if !LL_WINDOWS
struct NativeAlphaBlendCapture;
thread_local NativeAlphaBlendCapture* activeNativeAlphaGlow=nullptr;
// Each invocation owns only the draws that actually reached this sorted GL
// pass, retaining shader-family runs, current skin palettes and animated UVs.
struct NativeAlphaBlendCapture
{
    using Id=firedodo_native::Id;
    struct OwnedDraw
    {
        firedodo_native::AlphaBlendDrawSource source;
        firedodo_native::SimpleTextureBatch geometry;
        std::size_t texture=0;
    };
    struct OwnedLegacyDraw
    {
        firedodo_native::LegacyAlphaDrawSource source;
        std::vector<firedodo_native::LegacyMaterialVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::array<std::size_t,3> textures{};
    };
    struct OwnedPbrDraw
    {
        firedodo_native::PbrAlphaDrawSource source;
        std::vector<firedodo_native::PbrMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::array<std::size_t,4> textures{};
    };
    struct OwnedGlowDraw
    {
        firedodo_native::GlowDrawSource source;
        firedodo_native::SimpleTextureBatch geometry;
        std::array<std::size_t,2> textures{};
    };
    static constexpr std::uint64_t maxTextureBytes=512ull*1024ull*1024ull;
    const Id frame=static_cast<Id>(LLFrameTimer::getFrameCount());
    bool preWater=false,riggedPass=false;
    firedodo_native::GrassFrameView view;
    firedodo_native::GrassFrameView legacyView;
    firedodo_native::GrassFrameView pbrView;
    firedodo_native::GrassFrameView glowView;
    firedodo_native::GrassCheck check=firedodo_native::GrassCheck::Ready;
    const char* stage="viewport";
    std::string diagnostic;
    std::vector<OwnedDraw> owned;
    std::vector<OwnedLegacyDraw> ownedLegacy;
    std::vector<OwnedPbrDraw> ownedPbr;
    std::vector<OwnedGlowDraw> ownedGlow;
    std::vector<firedodo_native::AlphaSceneRun> runs;
    std::vector<GLuint> textureNames;
    std::vector<firedodo_native::SkyTextureSnapshot> textures;
    std::vector<std::array<GLint,4>> swizzles;
    firedodo_native::AlphaBlendAtmosphereParameters atmosphere;
    std::uint32_t atmosphereFields=0;
    std::size_t renderedDraws=0,sourceDraw=0,simpleDraws=0,fullbrightDraws=0;
    std::size_t legacyDraws=0,pbrDraws=0,riggedDraws=0,animatedLegacyDraws=0,animatedPbrDraws=0;
    std::size_t animatedDraws=0,animatedSimpleDraws=0,animatedFullbrightDraws=0;
    std::size_t particleDraws=0,litParticleDraws=0,fullbrightParticleDraws=0;
    std::size_t glowRenderedDraws=0,pbrGlowDraws=0,riggedGlowDraws=0;
    std::size_t unsupportedLegacyDraws=0,unsupportedPbrDraws=0,unsupportedRiggedDraws=0;
    std::size_t unsupportedParticleDraws=0,unsupportedShaderDraws=0,glowDraws=0,replacedDraws=0;
    std::size_t animatedUnsupportedLegacyDraws=0,animatedUnsupportedPbrDraws=0;
    std::size_t animatedUnsupportedRiggedDraws=0,animatedUnsupportedParticleDraws=0,animatedUnsupportedShaderDraws=0;
    std::size_t ownedVertices=0,ownedIndices=0,repairedNormals=0,recoveredUVComponents=0;
    std::uint64_t ownedTextureBytes=0,eligibleIndices=0;

    NativeAlphaBlendCapture(bool beforeWater,bool rigged):preWater(beforeWater),riggedPass(rigged)
    {
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[2]<=0 || viewport[3]<=0 || viewport[2]>4096 || viewport[3]>4096)
            { check=firedodo_native::GrassCheck::InvalidData; return; }
        view.width=static_cast<std::uint32_t>(viewport[2]);
        view.height=static_cast<std::uint32_t>(viewport[3]);
        legacyView.width=view.width; legacyView.height=view.height;
        pbrView.width=view.width; pbrView.height=view.height;
        glowView.width=view.width; glowView.height=view.height;
    }

    void appendRun(firedodo_native::AlphaShaderFamily family,std::size_t first)
    {
        if(!runs.empty() && runs.back().family==family && runs.back().first+runs.back().count==first)
            ++runs.back().count;
        else runs.push_back({family,first,1});
    }

    bool captureSkin(LLDrawInfo& draw,firedodo_native::GrassDrawMatrices& matrices,bool rigged)
    {
        using namespace firedodo_native;
        if(!rigged) return true;
        stage="skin-palette";
        static_assert(SkinPalette::maxJoints==LL_MAX_JOINTS_PER_MESH_OBJECT,
            "Native joint bound must match the object skinning shader");
        if(!draw.mAvatar || !draw.mSkinInfo) { check=GrassCheck::Missing; return false; }
        const auto& palette=draw.mAvatar->updateSkinInfoMatrixPalette(draw.mSkinInfo);
        const auto count=palette.mMatrixPalette.size();
        if(!count || count>SkinPalette::maxJoints || palette.mGLMp.size()!=count*12)
            { check=GrassCheck::InvalidData; return false; }
        matrices.skin.joints.resize(count);
        for(std::size_t joint=0;joint<count;++joint)
        {
            std::array<float,12> glJoint{};
            std::copy_n(palette.mGLMp.data()+joint*12,12,glJoint.begin());
            matrices.skin.joints[joint]=skinJointFromOpenGL(glJoint);
        }
        return true;
    }

    bool captureTexture(std::uint32_t name,std::uint32_t sampler,std::size_t& index)
    {
        using namespace firedodo_native;
        if(!name) { stage="missing-effective-texture"; check=GrassCheck::Missing; return false; }
        if(sampler) { stage="sampler-object"; check=GrassCheck::Unsupported; return false; }
        for(index=0;index<textureNames.size();++index) if(textureNames[index]==name) return true;
        if(textures.size()>=GrassSnapshot::maxCaptureTextures)
            { stage="aggregate-texture-limit"; check=GrassCheck::Limit; return false; }
        struct TextureApi
        {
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
            decltype(&::glGetError) glGetError=&::glGetError;
        } api;
        SkyTextureSnapshot captured; std::array<GLint,4> swizzle{};
        stage="texture-readback";
        const auto result=captureSkyTexture2D(api,name,0,gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,name,captured,&diagnostic,&swizzle,maxTextureBytes-ownedTextureBytes);
        if(result!=SkyTextureCheck::Ready)
            { check=result==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported; return false; }
        for(const auto& mip:captured.mips) ownedTextureBytes+=mip.bytes.size();
        textureNames.push_back(name); textures.push_back(std::move(captured)); swizzles.push_back(swizzle);
        return true;
    }

    void capturePbr(LLDrawInfo& draw,LLGLSLShader* shader,bool rigged)
    {
        using namespace firedodo_native;
        sourceDraw=renderedDraws-1;
        try
        {
            stage="pbr-alpha-shader-permutation";
            if(!shader || bool(shader->mDefines.count("HAS_SKIN"))!=rigged ||
               !shader->mDefines.count("DIFFUSE_ALPHA_MODE") || shader->mDefines.at("DIFFUSE_ALPHA_MODE")!="1")
                { check=GrassCheck::Unsupported; return; }
            stage="pbr-alpha-source-buffer";
            if(!draw.mVertexBuffer || draw.mEnd<draw.mStart) { check=GrassCheck::Missing; return; }
            if(owned.size()+ownedLegacy.size()+ownedPbr.size()+ownedGlow.size()>=GrassSnapshot::maxDraws)
                { check=GrassCheck::Limit; return; }
            OwnedPbrDraw output; output.source.skinned=rigged;
            GrassDrawMatrices matrices;
            std::array<std::uint32_t,4> names{},samplers{};
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            const bool alphaMask=shader->mDefines.count("HAS_ALPHA_MASK") || LLGLSLShader::sGlobalDefines.count("HAS_ALPHA_MASK");
            stage="pbr-alpha-effective-draw-state";
            if(!capturePbrAlphaBlendDrawState(api,shader->mProgramObject,rigged,alphaMask,output.source.material,
                output.source.state,matrices,output.source.textureMatrix,names,samplers,diagnostic,true))
                { check=GrassCheck::Unsupported; return; }
            if(!captureSkin(draw,matrices,rigged)) return;
            stage="pbr-alpha-effective-atmosphere";
            if(!captureAlphaBlendAtmosphere(api,shader->mProgramObject,atmosphere,atmosphereFields,diagnostic))
                { check=GrassCheck::Unsupported; return; }
            stage="pbr-alpha-forward-lights";
            if(!capturePbrAlphaBlendLights(api,shader->mProgramObject,output.source.lights,diagnostic))
                { check=GrassCheck::Unsupported; return; }
            output.source.hasLights=true;
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            stage="pbr-alpha-buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset || draw.mCount%3)
                { check=GrassCheck::InvalidData; return; }
            if(count>GrassSnapshot::maxVertices || draw.mCount>GrassSnapshot::maxIndices-ownedIndices)
                { check=GrassCheck::Limit; return; }
            output.vertices.resize(count); output.indices.resize(draw.mCount);
            LLStrider<LLVector4a> position,tangent,weights;
            LLStrider<LLVector3> normal;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> color;
            LLStrider<U16> element;
            stage="pbr-alpha-vertex-and-index-map";
            const bool mapped=buffer->getVertexStrider(position,first,count) &&
                buffer->getNormalStrider(normal,first,count) && buffer->getTangentStrider(tangent,first,count) &&
                buffer->getTexCoord0Strider(uv,first,count) && buffer->getColorStrider(color,first,count) &&
                (!rigged || buffer->getWeight4Strider(weights,first,count)) &&
                buffer->getIndexStrider(element,draw.mOffset,draw.mCount);
            if(!mapped) { buffer->unmapBuffer(); check=GrassCheck::Missing; return; }
            for(U32 vertex=0;vertex<count;++vertex)
            {
                auto& target=output.vertices[vertex];
                std::copy_n(position[vertex].getF32ptr(),3,target.position.begin());
                std::copy_n(normal[vertex].mV,3,target.normal.begin());
                std::copy_n(tangent[vertex].getF32ptr(),4,target.tangent.begin());
                std::copy_n(uv[vertex].mV,2,target.uv.begin());
                std::copy_n(color[vertex].mV,4,target.color.begin());
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,target.weights.begin());
            }
            for(U32 index=0;index<draw.mCount;++index)
            {
                if(element[index]<first || element[index]>draw.mEnd) { check=GrassCheck::InvalidData; break; }
                output.indices[index]=element[index]-first;
            }
            buffer->unmapBuffer(); if(check!=GrassCheck::Ready) return;
            stage="pbr-alpha-indexed-compaction";
            check=compactPbrMeshIndexedVertices(output.vertices,output.indices);
            if(check!=GrassCheck::Ready) return;
            if(output.vertices.size()>GrassSnapshot::maxVertices-ownedVertices) { check=GrassCheck::Limit; return; }
            PbrMeshFrameRecovery repaired;
            stage="pbr-alpha-invalid-frame-recovery";
            check=recoverPbrMeshInvalidFrames(output.vertices,output.indices,&repaired);
            if(check!=GrassCheck::Ready) return;
            repairedNormals+=repaired.normals.repairedNormals;
            for(unsigned role=0;role<4;++role)
            {
                if(!captureTexture(names[role],samplers[role],output.textures[role])) return;
                for(unsigned channel=0;channel<4;++channel)
                    output.source.material.textureSwizzles[role][channel]=
                        static_cast<std::uint32_t>(swizzles[output.textures[role]][channel]);
            }
            output.source.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
            output.source.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
            if(!output.source.revision) output.source.revision=1;
            ownedVertices+=output.vertices.size(); ownedIndices+=output.indices.size();
            appendRun(AlphaShaderFamily::PbrMaterial,ownedPbr.size());
            ownedPbr.push_back(std::move(output)); pbrView.matrices.push_back(std::move(matrices));
        }
        catch(const std::exception& error) { diagnostic=error.what(); check=GrassCheck::Limit; }
    }

    void captureLegacy(LLDrawInfo& draw,LLGLSLShader* shader,bool rigged)
    {
        using namespace firedodo_native;
        sourceDraw=renderedDraws-1;
        try
        {
            stage="legacy-shader-permutation";
            if(!shader || bool(shader->mDefines.count("HAS_SKIN"))!=rigged ||
               !shader->mDefines.count("DIFFUSE_ALPHA_MODE") || shader->mDefines.at("DIFFUSE_ALPHA_MODE")!="1")
                { check=GrassCheck::Unsupported; return; }
            const bool normalMap=shader->mDefines.count("HAS_NORMAL_MAP")!=0;
            const bool specularMap=shader->mDefines.count("HAS_SPECULAR_MAP")!=0;
            stage="legacy-source-buffer";
            if(!draw.mVertexBuffer || draw.mEnd<draw.mStart)
                { check=GrassCheck::Missing; return; }
            if(owned.size()+ownedLegacy.size()+ownedPbr.size()+ownedGlow.size()>=GrassSnapshot::maxDraws)
                { check=GrassCheck::Limit; return; }
            OwnedLegacyDraw output; output.source.skinned=rigged;
            GrassDrawMatrices matrices;
            std::array<std::uint32_t,3> names{},samplers{};
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            stage="legacy-effective-draw-state";
            if(!captureLegacyAlphaBlendDrawState(api,shader->mProgramObject,rigged,normalMap,specularMap,
                output.source.material,output.source.state,matrices,output.source.textureMatrix,
                names,samplers,diagnostic,true)) { check=GrassCheck::Unsupported; return; }
            if(!captureSkin(draw,matrices,rigged)) return;
            stage="legacy-effective-atmosphere";
            if(!captureAlphaBlendAtmosphere(api,shader->mProgramObject,atmosphere,atmosphereFields,diagnostic))
                { check=GrassCheck::Unsupported; return; }
            LegacyAlphaLights lights;
            stage="legacy-forward-lights";
            if(!captureLegacyAlphaBlendLights(api,shader->mProgramObject,lights,diagnostic))
                { check=GrassCheck::Unsupported; return; }
            output.source.lights=lights; output.source.hasLights=true;
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            stage="legacy-buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset || draw.mCount%3)
                { check=GrassCheck::InvalidData; return; }
            if(count>GrassSnapshot::maxVertices || draw.mCount>GrassSnapshot::maxIndices-ownedIndices)
                { check=GrassCheck::Limit; return; }
            output.vertices.resize(count); output.indices.resize(draw.mCount);
            LLStrider<LLVector4a> position,tangent,weights;
            LLStrider<LLVector3> normal;
            LLStrider<LLVector2> uv0,uv1,uv2;
            LLStrider<LLColor4U> color;
            LLStrider<U16> element;
            stage="legacy-vertex-and-index-map";
            const bool mapped=buffer->getVertexStrider(position,first,count) &&
                buffer->getNormalStrider(normal,first,count) && buffer->getTexCoord0Strider(uv0,first,count) &&
                (!normalMap || (buffer->getTangentStrider(tangent,first,count) && buffer->getTexCoord1Strider(uv1,first,count))) &&
                (!specularMap || buffer->getTexCoord2Strider(uv2,first,count)) &&
                buffer->getColorStrider(color,first,count) && (!rigged || buffer->getWeight4Strider(weights,first,count)) &&
                buffer->getIndexStrider(element,draw.mOffset,draw.mCount);
            if(!mapped) { buffer->unmapBuffer(); check=GrassCheck::Missing; return; }
            for(U32 vertex=0;vertex<count;++vertex)
            {
                auto& target=output.vertices[vertex];
                std::copy_n(position[vertex].getF32ptr(),3,target.position.begin());
                std::copy_n(normal[vertex].mV,3,target.normal.begin());
                std::copy_n(uv0[vertex].mV,2,target.uv[0].begin());
                std::copy_n(color[vertex].mV,4,target.color.begin());
                if(normalMap)
                {
                    std::copy_n(tangent[vertex].getF32ptr(),4,target.tangent.begin());
                    std::copy_n(uv1[vertex].mV,2,target.uv[1].begin());
                }
                if(specularMap) std::copy_n(uv2[vertex].mV,2,target.uv[2].begin());
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,target.weights.begin());
            }
            for(U32 index=0;index<draw.mCount;++index)
            {
                if(element[index]<first || element[index]>draw.mEnd) { check=GrassCheck::InvalidData; break; }
                output.indices[index]=element[index]-first;
            }
            buffer->unmapBuffer(); if(check!=GrassCheck::Ready) return;
            stage="legacy-indexed-compaction";
            check=compactLegacyMaterialIndexedVertices(output.vertices,output.indices);
            if(check!=GrassCheck::Ready) return;
            if(output.vertices.size()>GrassSnapshot::maxVertices-ownedVertices)
                { check=GrassCheck::Limit; return; }
            // These recovery routines inspect only which UV/frame streams exist;
            // the forward BLEND material and its no-discard shader stay separate.
            LegacyMaterialMaterial repairStreams;
            repairStreams.hasNormalMap=normalMap; repairStreams.hasSpecularMap=specularMap;
            LegacyMaterialUVRecoveryStats uvRecovery; LegacyMaterialFrameRecovery frameRecovery;
            stage="legacy-invalid-stream-recovery";
            check=recoverLegacyMaterialInvalidUVs(output.vertices,output.indices,repairStreams,&uvRecovery);
            if(check==GrassCheck::Ready)
                check=recoverLegacyMaterialInvalidFrames(output.vertices,output.indices,repairStreams,&frameRecovery);
            if(check!=GrassCheck::Ready) return;
            recoveredUVComponents+=uvRecovery.repairedComponents;
            repairedNormals+=frameRecovery.normals.repairedNormals;
            for(unsigned role=0;role<3;++role)
            {
                const bool used=role==0 || (role==1?normalMap:specularMap);
                if(!used) { output.textures[role]=output.textures[0]; continue; }
                if(!captureTexture(names[role],samplers[role],output.textures[role])) return;
                for(unsigned channel=0;channel<4;++channel)
                    output.source.material.textureSwizzles[role][channel]=
                        static_cast<std::uint32_t>(swizzles[output.textures[role]][channel]);
            }
            output.source.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
            output.source.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
            if(!output.source.revision) output.source.revision=1;
            ownedVertices+=output.vertices.size(); ownedIndices+=output.indices.size();
            appendRun(AlphaShaderFamily::LegacyMaterial,ownedLegacy.size());
            ownedLegacy.push_back(std::move(output)); legacyView.matrices.push_back(std::move(matrices));
        }
        catch(const std::exception& error) { diagnostic=error.what(); check=GrassCheck::Limit; }
    }

    void afterDraw(LLDrawInfo& draw,LLGLSLShader* shader,LLGLSLShader* simpleShader,
        LLGLSLShader* fullbrightShader,LLGLSLShader* pbrShader,bool legacy,bool pbr,bool rigged,bool particle)
    {
        using namespace firedodo_native;
        if(!draw.mCount) return;
        ++renderedDraws;
        if(check==GrassCheck::Ready && shader &&
           !FiredodoRenderBridge::getInstance().captureNativeWorldCpuSkyBinding(frame,*shader,diagnostic))
            { stage="world-cpu-sky-after-draw";check=GrassCheck::Unsupported; }
        // Classification is exclusive and independent of earlier capture
        // failures, so the complete pass remains diagnosable.
        const bool animated=draw.mTextureMatrix!=nullptr;
        if(particle && (rigged || legacy || pbr))
            { ++unsupportedParticleDraws; animatedUnsupportedParticleDraws+=animated; return; }
        if(pbr)
        {
            if(!pbrShader || shader!=(rigged?pbrShader->mRiggedVariant:pbrShader))
            {
                ++unsupportedPbrDraws; animatedUnsupportedPbrDraws+=animated;
                if(rigged) { ++unsupportedRiggedDraws; animatedUnsupportedRiggedDraws+=animated; }
                return;
            }
            ++pbrDraws; animatedPbrDraws+=animated; animatedDraws+=animated;
            riggedDraws+=rigged; eligibleIndices+=draw.mCount;
            if(check==GrassCheck::Ready) capturePbr(draw,shader,rigged);
            return;
        }
        if(legacy)
        {
            ++legacyDraws; animatedLegacyDraws+=animated; animatedDraws+=animated;
            riggedDraws+=rigged; eligibleIndices+=draw.mCount;
            if(check==GrassCheck::Ready) captureLegacy(draw,shader,rigged);
            return;
        }
        const bool fullbright=fullbrightShader && shader==(rigged?fullbrightShader->mRiggedVariant:fullbrightShader);
        const auto* expectedSimple=simpleShader?(rigged?simpleShader->mRiggedVariant:simpleShader):nullptr;
        if(!shader || (!fullbright && shader!=expectedSimple))
        {
            if(particle) { ++unsupportedParticleDraws; animatedUnsupportedParticleDraws+=animated; }
            else { ++unsupportedShaderDraws; animatedUnsupportedShaderDraws+=animated; }
            return;
        }
        if(particle) { ++particleDraws; fullbrightParticleDraws+=fullbright; }
        riggedDraws+=rigged;
        if(fullbright) ++fullbrightDraws; else ++simpleDraws;
        if(animated)
        {
            ++animatedDraws;
            if(fullbright) ++animatedFullbrightDraws; else ++animatedSimpleDraws;
        }
        if(draw.mVertexBuffer && draw.mVertexBuffer->hasDataType(LLVertexBuffer::TYPE_EMISSIVE)) ++glowDraws;
        eligibleIndices+=draw.mCount;
        if(check!=GrassCheck::Ready) return;
        sourceDraw=renderedDraws-1;
        try
        {
            stage="source-buffer";
            if(!draw.mVertexBuffer || draw.mEnd<draw.mStart)
                { check=GrassCheck::Missing; return; }
            if(owned.size()+ownedLegacy.size()+ownedPbr.size()+ownedGlow.size()>=GrassSnapshot::maxDraws)
                { stage="aggregate-draw-limit"; check=GrassCheck::Limit; return; }
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset ||
               draw.mCount%3)
                { stage="buffer-range"; check=GrassCheck::InvalidData; return; }
            if(count>GrassSnapshot::maxVertices || draw.mCount>GrassSnapshot::maxIndices-ownedIndices)
                { stage="aggregate-geometry-limit"; check=GrassCheck::Limit; return; }
            const bool indexed=draw.mTextureList.size()>1;
            const std::size_t paletteSize=indexed?draw.mTextureList.size():1;
            if(paletteSize>GrassSnapshot::maxTextures)
                { stage="texture-palette-limit"; check=GrassCheck::Limit; return; }
            AlphaBlendDrawState state; GrassDrawMatrices matrices;
            std::array<float,16> textureMatrix{};
            std::vector<std::uint32_t> names,samplers;
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(&::glGetError) glGetError=&::glGetError;
            } stateApi;
            stage=particle?"particle-effective-draw-state":"effective-draw-state";
            const bool stateCaptured=particle?
                captureParticleAlphaBlendDrawState(stateApi,shader->mProgramObject,fullbright,state,matrices,
                    textureMatrix,paletteSize,names,samplers,diagnostic,true):
                captureSimpleAlphaBlendDrawState(stateApi,shader->mProgramObject,fullbright,state,matrices,
                    textureMatrix,paletteSize,names,samplers,diagnostic,rigged,false,true);
            if(!stateCaptured)
                { check=GrassCheck::Unsupported; return; }
            if(particle && !fullbright) litParticleDraws+=state.useLitParticles;
            if(!captureSkin(draw,matrices,rigged)) return;
            stage="effective-atmosphere";
            if(!captureAlphaBlendAtmosphere(stateApi,shader->mProgramObject,atmosphere,atmosphereFields,diagnostic))
                { check=GrassCheck::Unsupported; return; }

            std::vector<GrassVertex> vertices(count);
            std::vector<std::uint32_t> textureIndices(count),indices(draw.mCount);
            LLStrider<LLVector4a> position;
            LLStrider<LLVector3> normal;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> color;
            LLStrider<LLVector4a> weights;
            LLStrider<U16> element;
            // LLVOPartGroup does not initialize the normal stream of
            // fullbright particles. Its shader does not consume that stream.
            const bool hasNormals=!(particle && fullbright) && buffer->hasDataType(LLVertexBuffer::TYPE_NORMAL);
            stage="vertex-and-index-map";
            const bool mapped=buffer->getVertexStrider(position,first,count) &&
                (fullbright || hasNormals) && (!hasNormals || buffer->getNormalStrider(normal,first,count)) &&
                buffer->getTexCoord0Strider(uv,first,count) && buffer->getColorStrider(color,first,count) &&
                (!rigged || buffer->getWeight4Strider(weights,first,count)) &&
                buffer->getIndexStrider(element,draw.mOffset,draw.mCount);
            if(!mapped) { buffer->unmapBuffer(); check=GrassCheck::Missing; return; }
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr();
                vertices[vertex].position={{p[0],p[1],p[2]}};
                vertices[vertex].normal=hasNormals?std::array<float,3>{{normal[vertex].mV[0],normal[vertex].mV[1],normal[vertex].mV[2]}}:
                    std::array<float,3>{{0,0,1}};
                vertices[vertex].uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                vertices[vertex].color={{color[vertex].mV[0],color[vertex].mV[1],color[vertex].mV[2],color[vertex].mV[3]}};
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,vertices[vertex].weights.begin());
                if(indexed) std::memcpy(&textureIndices[vertex],p+3,sizeof(std::uint32_t));
            }
            for(U32 index=0;index<draw.mCount;++index)
            {
                if(element[index]<first || element[index]>draw.mEnd)
                    { check=GrassCheck::InvalidData; break; }
                indices[index]=element[index]-first;
            }
            buffer->unmapBuffer();
            if(check!=GrassCheck::Ready) return;
            std::vector<SimpleTextureBatch> groups;
            stage="contiguous-texture-runs";
            check=splitSimpleTextureBatch(vertices,indices,textureIndices,paletteSize,groups);
            if(check!=GrassCheck::Ready) return;
            for(auto& group:groups)
            {
                if(owned.size()+ownedLegacy.size()+ownedPbr.size()+ownedGlow.size()>=GrassSnapshot::maxDraws ||
                   group.vertices.size()>GrassSnapshot::maxVertices-ownedVertices ||
                   group.indices.size()>GrassSnapshot::maxIndices-ownedIndices)
                    { stage="aggregate-compact-geometry-limit"; check=GrassCheck::Limit; return; }
                SimpleUVRecoveryStats uvRecovery; SimpleNormalRepairStats normalRecovery;
                stage="invalid-uv-recovery";
                check=recoverSimpleInvalidUVs(group.vertices,group.indices,uvRecovery);
                if(check!=GrassCheck::Ready) return;
                recoveredUVComponents+=uvRecovery.repairedComponents;
                stage="normal-reconstruction";
                check=repairSimpleNormals(group.vertices,group.indices,normalRecovery);
                if(check!=GrassCheck::Ready) return;
                repairedNormals+=normalRecovery.repaired;
                std::size_t texture=0;
                if(!captureTexture(names[group.textureIndex],samplers[group.textureIndex],texture)) return;
                OwnedDraw output; output.texture=texture; output.geometry=std::move(group);
                output.source.state=state;
                for(unsigned channel=0;channel<4;++channel)
                    output.source.state.textureSwizzle[channel]=static_cast<std::uint32_t>(swizzles[texture][channel]);
                output.source.geometry.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
                output.source.geometry.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                    (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
                if(!output.source.geometry.revision) output.source.geometry.revision=1;
                output.source.geometry.textureMatrix=textureMatrix;
                output.source.geometry.skinned=rigged;
                if(draw.mModelMatrix)
                {
                    std::array<float,16> model{}; std::memcpy(model.data(),draw.mModelMatrix->mMatrix,sizeof(model));
                    output.source.geometry.model=treeMatrixFromOpenGL(model);
                }
                ownedVertices+=output.geometry.vertices.size(); ownedIndices+=output.geometry.indices.size();
                appendRun(AlphaShaderFamily::Simple,owned.size());
                owned.push_back(std::move(output)); view.matrices.push_back(matrices);
            }
        }
        catch(const std::exception& error)
            { diagnostic=error.what(); check=GrassCheck::Limit; }
    }

    void afterGlowDraw(LLDrawInfo& draw,LLGLSLShader* shader,bool pbr,bool rigged)
    {
        using namespace firedodo_native;
        ++glowRenderedDraws; pbrGlowDraws+=pbr; riggedGlowDraws+=rigged;
        if(check!=GrassCheck::Ready) return;
        try
        {
            stage="glow-source-buffer";
            if(preWater || !shader || !draw.mVertexBuffer || draw.mEnd<draw.mStart ||
               bool(shader->mDefines.count("HAS_SKIN"))!=rigged)
                { check=GrassCheck::Unsupported; return; }
            if(owned.size()+ownedLegacy.size()+ownedPbr.size()+ownedGlow.size()>=GrassSnapshot::maxDraws)
                { check=GrassCheck::Limit; return; }
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset || draw.mCount%3)
                { check=GrassCheck::InvalidData; return; }
            if(count>GrassSnapshot::maxVertices || draw.mCount>GrassSnapshot::maxIndices-ownedIndices)
                { check=GrassCheck::Limit; return; }
            const bool indexed=!pbr && draw.mTextureList.size()>1;
            const std::size_t geometryPalette=indexed?draw.mTextureList.size():1;
            const std::size_t paletteSize=pbr?2:geometryPalette;
            if(paletteSize>GrassSnapshot::maxTextures) { check=GrassCheck::Limit; return; }
            GlowDrawState state; GrassDrawMatrices matrices;
            std::array<float,16> animation{};
            std::vector<std::uint32_t> names,samplers;
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetFloatv) glGetFloatv=&::glGetFloatv;
                decltype(::glGetFramebufferAttachmentParameteriv) glGetFramebufferAttachmentParameteriv=::glGetFramebufferAttachmentParameteriv;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            stage="glow-effective-draw-state";
            if(!captureGlowDrawState(api,shader->mProgramObject,pbr,state,matrices,animation,
                paletteSize,names,samplers,diagnostic,rigged)) { check=GrassCheck::Unsupported; return; }
            if(!captureSkin(draw,matrices,rigged)) return;
            std::vector<GrassVertex> vertices(count);
            std::vector<std::uint32_t> textureIndices(count),indices(draw.mCount);
            LLStrider<LLVector4a> position,weights;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> emissive;
            LLStrider<U16> element;
            stage="glow-vertex-and-index-map";
            const bool mapped=buffer->getVertexStrider(position,first,count) &&
                buffer->getTexCoord0Strider(uv,first,count) && buffer->getEmissiveStrider(emissive,first,count) &&
                (!rigged || buffer->getWeight4Strider(weights,first,count)) &&
                buffer->getIndexStrider(element,draw.mOffset,draw.mCount);
            if(!mapped) { buffer->unmapBuffer(); check=GrassCheck::Missing; return; }
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr();
                auto& target=vertices[vertex]; target.position={{p[0],p[1],p[2]}};
                target.normal={{0,0,1}}; target.uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                std::copy_n(emissive[vertex].mV,4,target.color.begin());
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,target.weights.begin());
                if(indexed) std::memcpy(&textureIndices[vertex],p+3,sizeof(std::uint32_t));
            }
            for(U32 index=0;index<draw.mCount;++index)
            {
                if(element[index]<first || element[index]>draw.mEnd) { check=GrassCheck::InvalidData; break; }
                indices[index]=element[index]-first;
            }
            buffer->unmapBuffer(); if(check!=GrassCheck::Ready) return;
            std::vector<SimpleTextureBatch> groups;
            stage="glow-contiguous-texture-runs";
            check=splitSimpleTextureBatch(vertices,indices,textureIndices,geometryPalette,groups);
            if(check!=GrassCheck::Ready) return;
            for(auto& group:groups)
            {
                if(owned.size()+ownedLegacy.size()+ownedPbr.size()+ownedGlow.size()>=GrassSnapshot::maxDraws ||
                   group.vertices.size()>GrassSnapshot::maxVertices-ownedVertices ||
                   group.indices.size()>GrassSnapshot::maxIndices-ownedIndices)
                    { check=GrassCheck::Limit; return; }
                SimpleUVRecoveryStats recovery;
                stage="glow-invalid-uv-recovery";
                check=recoverSimpleInvalidUVs(group.vertices,group.indices,recovery);
                if(check!=GrassCheck::Ready) return;
                recoveredUVComponents+=recovery.repairedComponents;
                OwnedGlowDraw output; output.source.state=state;
                const auto roles=pbr?2u:1u;
                for(unsigned role=0;role<roles;++role)
                {
                    const auto paletteIndex=pbr?role:group.textureIndex;
                    if(!captureTexture(names[paletteIndex],samplers[paletteIndex],output.textures[role])) return;
                    for(unsigned channel=0;channel<4;++channel)
                        output.source.state.textureSwizzles[role][channel]=
                            static_cast<std::uint32_t>(swizzles[output.textures[role]][channel]);
                }
                output.geometry=std::move(group);
                output.source.geometry.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
                output.source.geometry.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                    (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
                if(!output.source.geometry.revision) output.source.geometry.revision=1;
                output.source.geometry.textureMatrix=animation; output.source.geometry.skinned=rigged;
                ownedVertices+=output.geometry.vertices.size(); ownedIndices+=output.geometry.indices.size();
                appendRun(AlphaShaderFamily::Glow,ownedGlow.size());
                ownedGlow.push_back(std::move(output)); glowView.matrices.push_back(matrices);
            }
        }
        catch(const std::exception& error) { diagnostic=error.what(); check=GrassCheck::Limit; }
    }

    void finish()
    {
        using namespace firedodo_native;
        AlphaBlendSnapshot snapshot; LegacyAlphaSnapshot legacySnapshot; PbrAlphaSnapshot pbrSnapshot;
        GlowSnapshot glowSnapshot;
        TerrainLightingParameters lighting;
        bool submitted=false;
        auto& bridge=FiredodoRenderBridge::getInstance();
        if(check==GrassCheck::Ready)
        {
            try
            {
                static Id epoch=0;
                const GrassIdentity identity{frame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),frame};
                GrassCaptureDiagnostic details;
                if(!owned.empty())
                {
                    stage="owned-simple-snapshot";
                    std::vector<AlphaBlendDrawSource> sources; sources.reserve(owned.size());
                    for(auto& draw:owned)
                    {
                        draw.source.geometry.vertices=draw.geometry.vertices.data();
                        draw.source.geometry.vertexCount=draw.geometry.vertices.size();
                        draw.source.geometry.indices=draw.geometry.indices.data();
                        draw.source.geometry.indexCount=draw.geometry.indices.size();
                        draw.source.geometry.texture=&textures[draw.texture]; sources.push_back(draw.source);
                    }
                    check=snapshot.capture(identity,sources.data(),sources.size(),&details);
                }
                if(check==GrassCheck::Ready && !ownedLegacy.empty())
                {
                    stage="owned-legacy-alpha-snapshot";
                    std::vector<LegacyAlphaDrawSource> sources; sources.reserve(ownedLegacy.size());
                    for(auto& draw:ownedLegacy)
                    {
                        draw.source.vertices=draw.vertices.data(); draw.source.vertexCount=draw.vertices.size();
                        draw.source.indices=draw.indices.data(); draw.source.indexCount=draw.indices.size();
                        for(unsigned role=0;role<3;++role) draw.source.textures[role]=&textures[draw.textures[role]];
                        sources.push_back(draw.source);
                    }
                    check=legacySnapshot.capture(identity,sources.data(),sources.size(),&details);
                }
                if(check!=GrassCheck::Ready && details.attribute)
                    diagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
                if(check==GrassCheck::Ready && !ownedPbr.empty())
                {
                    stage="owned-pbr-alpha-snapshot";
                    std::vector<PbrAlphaDrawSource> sources; sources.reserve(ownedPbr.size());
                    for(auto& draw:ownedPbr)
                    {
                        draw.source.vertices=draw.vertices.data(); draw.source.vertexCount=draw.vertices.size();
                        draw.source.indices=draw.indices.data(); draw.source.indexCount=draw.indices.size();
                        for(unsigned role=0;role<4;++role) draw.source.textures[role]=&textures[draw.textures[role]];
                        sources.push_back(draw.source);
                    }
                    check=pbrSnapshot.capture(identity,sources.data(),sources.size(),&details);
                    if(check!=GrassCheck::Ready && details.attribute)
                        diagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
                }
                if(check==GrassCheck::Ready && !ownedGlow.empty())
                {
                    stage="owned-glow-snapshot";
                    std::vector<GlowDrawSource> sources; sources.reserve(ownedGlow.size());
                    for(auto& draw:ownedGlow)
                    {
                        draw.source.geometry.vertices=draw.geometry.vertices.data();
                        draw.source.geometry.vertexCount=draw.geometry.vertices.size();
                        draw.source.geometry.indices=draw.geometry.indices.data();
                        draw.source.geometry.indexCount=draw.geometry.indices.size();
                        draw.source.geometry.texture=&textures[draw.textures[0]];
                        if(draw.source.state.pbr) draw.source.emissiveTexture=&textures[draw.textures[1]];
                        sources.push_back(draw.source);
                    }
                    check=glowSnapshot.capture(identity,sources.data(),sources.size(),&details);
                    if(check!=GrassCheck::Ready && details.attribute)
                        diagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
                }
                if(check==GrassCheck::Ready && !runs.empty())
                {
                    stage="lighting";
                    if(!bridge.captureNativeLightingParameters(lighting)) check=GrassCheck::InvalidData;
                }
                if(check==GrassCheck::Ready)
                {
                    stage=runs.empty()?"absent-pass":"native-render";
                    submitted=bridge.runNativeAlphaSceneDiagnostic(snapshot,view,legacySnapshot,legacyView,runs,
                        runs.empty()?nullptr:&lighting,preWater,runs.empty()?nullptr:&atmosphere,
                        nullptr,&pbrSnapshot,&pbrView,&glowSnapshot,&glowView);
                    if(!submitted) check=GrassCheck::Unsupported;
                }
            }
            catch(const std::exception& error) { diagnostic=error.what(); check=GrassCheck::Limit; }
        }
        LL_INFOS("Firedodo") << "NativeAlphaBlendCapture "
            << (check==GrassCheck::Ready?"PASS":"FAIL")
            << " frame=" << frame << " preWater=" << preWater << " riggedPass=" << riggedPass
            << " check=" << static_cast<unsigned>(check) << " stage=" << stage << " sourceDraw=" << sourceDraw
            << " renderedDraws=" << renderedDraws << " simpleDraws=" << simpleDraws << " fullbrightDraws=" << fullbrightDraws
            << " legacyDraws=" << legacyDraws << " pbrDraws=" << pbrDraws << " riggedDraws=" << riggedDraws
            << " animatedLegacyDraws=" << animatedLegacyDraws << " animatedPbrDraws=" << animatedPbrDraws
            << " animatedDraws=" << animatedDraws << " animatedSimpleDraws=" << animatedSimpleDraws
            << " animatedFullbrightDraws=" << animatedFullbrightDraws
            << " particleDraws=" << particleDraws << " litParticleDraws=" << litParticleDraws
            << " fullbrightParticleDraws=" << fullbrightParticleDraws
            << " unsupportedLegacyDraws=" << unsupportedLegacyDraws << " unsupportedPbrDraws=" << unsupportedPbrDraws
            << " unsupportedRiggedDraws=" << unsupportedRiggedDraws << " unsupportedParticleDraws=" << unsupportedParticleDraws
            << " unsupportedShaderDraws=" << unsupportedShaderDraws << " replacedDraws=" << replacedDraws
            << " animatedUnsupportedLegacyDraws=" << animatedUnsupportedLegacyDraws
            << " animatedUnsupportedPbrDraws=" << animatedUnsupportedPbrDraws
            << " animatedUnsupportedRiggedDraws=" << animatedUnsupportedRiggedDraws
            << " animatedUnsupportedParticleDraws=" << animatedUnsupportedParticleDraws
            << " animatedUnsupportedShaderDraws=" << animatedUnsupportedShaderDraws
            << " glowDraws=" << glowDraws << " glowRenderedDraws=" << glowRenderedDraws
            << " pbrGlowDraws=" << pbrGlowDraws << " riggedGlowDraws=" << riggedGlowDraws
            << " glowOwnedDraws=" << ownedGlow.size() << " eligibleIndices=" << eligibleIndices
            << " ownedDraws=" << owned.size()+ownedLegacy.size()+ownedPbr.size()+ownedGlow.size() << " simpleOwnedDraws=" << owned.size()
            << " legacyOwnedDraws=" << ownedLegacy.size() << " pbrOwnedDraws=" << ownedPbr.size()
            << " sortedRuns=" << runs.size()
            << " ownedVertices=" << ownedVertices << " ownedIndices=" << ownedIndices
            << " textures=" << textures.size() << " ownedTextureBytes=" << ownedTextureBytes
            << " repairedNormals=" << repairedNormals << " recoveredUVComponents=" << recoveredUVComponents
            << " atmosphereFields=0x" << std::hex << atmosphereFields << std::dec
            << " nativeSubmission=" << submitted << " coverage=PASS_ALPHA_STATIC_RIGGED_SIMPLE_FULLBRIGHT_LEGACY_PBR_PARTICLE_BLEND"
            << " path=owned-animated-texture-matrix,sorted-contiguous-runs,no-gl-scene-color " << diagnostic << LL_ENDL;
        if(check!=GrassCheck::Ready)
        {
            const auto reason=std::string("native alpha blend capture failed: ")+stage;
            bridge.cancelNativeTerrainSkyPresentation(reason.c_str());
        }
    }
};
#endif
}

LLDrawPoolAlpha::LLDrawPoolAlpha(U32 type) :
        LLRenderPass(type), target_shader(NULL),
        mColorSFactor(LLRender::BF_UNDEF), mColorDFactor(LLRender::BF_UNDEF),
        mAlphaSFactor(LLRender::BF_UNDEF), mAlphaDFactor(LLRender::BF_UNDEF)
{

}

LLDrawPoolAlpha::~LLDrawPoolAlpha()
{
}


void LLDrawPoolAlpha::prerender()
{
    mShaderLevel = LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_OBJECT);
}

S32 LLDrawPoolAlpha::getNumPostDeferredPasses()
{
    return 1;
}

extern bool gCubeSnapshot;

#if LL_WINDOWS
namespace
{
    thread_local FiredodoHudBlinnPrepProof* sHudBlinnPrepProof = nullptr;
}

FiredodoHudBlinnPrepProof* firedodoExchangeHudBlinnPrepProofForTest(FiredodoHudBlinnPrepProof* proof) noexcept
{
    auto* const previous = sHudBlinnPrepProof;
    sHudBlinnPrepProof = proof;
    return previous;
}
#endif

// set some common parameters on the given shader to prepare for alpha rendering
template<bool Observe = false>
static void prepare_alpha_shader(LLGLSLShader* shader, bool deferredEnvironment, F32 water_sign,
                                 [[maybe_unused]] U32* prepares = nullptr)
{
    if constexpr (Observe) ++*prepares;
    static LLCachedControl<F32> displayGamma(gSavedSettings, "RenderDeferredDisplayGamma");
    F32 gamma = displayGamma;

    static LLStaticHashedString waterSign("waterSign");

    // Does this deferred shader need environment uniforms set such as sun_dir, etc. ?
    // NOTE: We don't actually need a gbuffer since we are doing forward rendering (for transparency) post deferred rendering
    // TODO: bindDeferredShader() probably should have the updating of the environment uniforms factored out into updateShaderEnvironmentUniforms()
    // i.e. shaders\class1\deferred\alphaF.glsl
    if (deferredEnvironment)
    {
        shader->mCanBindFast = false;
    }

    shader->bind();
    shader->uniform1f(LLShaderMgr::DISPLAY_GAMMA, (gamma > 0.1f) ? 1.0f / gamma : (1.0f / 2.2f));
    shader->uniform1i(LLShaderMgr::CUBE_SNAPSHOT, (gCubeSnapshot || gPipeline.mHeroProbeManager.isRenderingPlanarMirror()) ? 1 : 0);

    if (LLPipeline::sRenderingHUDs)
    { // for HUD attachments, only the pre-water pass is executed and we never want to clip anything
        LLVector4 near_clip(0, 0, -1, 0);
        shader->uniform1f(waterSign, 1.f);
        shader->uniform4fv(LLShaderMgr::WATER_WATERPLANE, 1, near_clip.mV);
    }
    else
    {
        shader->uniform1f(waterSign, water_sign);
        shader->uniform4fv(LLShaderMgr::WATER_WATERPLANE, 1, LLDrawPoolAlpha::sWaterPlane.mV);
    }

    if (LLPipeline::sImpostorRender)
    {
        shader->setMinimumAlpha(MINIMUM_IMPOSTOR_ALPHA);
    }
    else
    {
        shader->setMinimumAlpha(MINIMUM_ALPHA);
    }

    // <FS:Firedodo> Lit Particles
    static LLStaticHashedString sUseLitParticles("use_lit_particles");
    shader->uniform1i(sUseLitParticles, LLPipeline::RenderLitParticles ? 1 : 0);
    // </FS:Firedodo>

    //also prepare rigged variant
    if (shader->mRiggedVariant && shader->mRiggedVariant != shader)
    {
        prepare_alpha_shader<Observe>(shader->mRiggedVariant, deferredEnvironment, water_sign, prepares);
    }
}

void LLDrawPoolAlpha::renderPostDeferred(S32 pass)
{
    renderPostDeferred(pass, nullptr, nullptr, nullptr);
}

void LLDrawPoolAlpha::renderPostDeferred(S32 pass, const FiredodoHudGltfInputs* hudGltfGeometry,
                                         FiredodoHudGltfHighlightProof* highlightProof,
                                         const FiredodoHudAlphaInput* hudAlpha)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;

    if (LLPipeline::isWaterClip() && getType() == LLDrawPool::POOL_ALPHA_PRE_WATER)
    { // don't render alpha objects on the other side of the water plane if water is opaque
        return;
    }

    F32 water_sign = 1.f;

    if (getType() == LLDrawPool::POOL_ALPHA_PRE_WATER)
    {
        water_sign = -1.f;
    }

    if (LLPipeline::sUnderWaterRender)
    {
        water_sign *= -1.f;
    }

    // prepare shaders
    llassert(LLPipeline::sRenderDeferred);

#if LL_WINDOWS
    extern bool gSnapshot;
    extern bool gDisplaySwapBuffers;
    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
    const bool ordinaryHud = LLPipeline::sRenderingHUDs && hudAlpha && hudAlpha->completed &&
        !gSnapshot && !gCubeSnapshot && !LLPipeline::CameraOffset && !LLDrawPoolAlpha::sShowDebugAlpha &&
        !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender && !LLPipeline::sImpostorRender &&
        !gPipeline.mHeroProbeManager.isRenderingPlanarMirror() && firedodoIsNativeD3D12UiPassScopeActive() &&
        firedodoIsNativeD3D12ZeroGlModeActive() && firedodoIsNativeD3D12FullCutoverActive();
    const firedodo_hud_eep_uniforms::Scope eepUniformScope(ordinaryHud);
#endif

    emissive_shader = &gDeferredEmissiveProgram;
    prepare_alpha_shader(emissive_shader, false, water_sign);

    pbr_emissive_shader = &gPBRGlowProgram;
    prepare_alpha_shader(pbr_emissive_shader, false, water_sign);


    fullbright_shader   =
        (LLPipeline::sImpostorRender) ? &gDeferredFullbrightAlphaMaskProgram :
        (LLPipeline::sRenderingHUDs) ? &gHUDFullbrightAlphaMaskAlphaProgram :
        &gDeferredFullbrightAlphaMaskAlphaProgram;
    prepare_alpha_shader(fullbright_shader, true, water_sign);

    simple_shader   =
        (LLPipeline::sImpostorRender) ? &gDeferredAlphaImpostorProgram :
        (LLPipeline::sRenderingHUDs) ? &gHUDAlphaProgram :
        &gDeferredAlphaProgram;

#if LL_WINDOWS
    if (!ordinaryHud || !gDisplaySwapBuffers)
#endif
    {
        // The ordinary native HUD color draws select classic fullbright or glTF alpha.
        prepare_alpha_shader(simple_shader, true, water_sign);
    }
    if (gFiredodoLitAlphaProgram.isComplete())
        prepare_alpha_shader(&gFiredodoLitAlphaProgram, true, water_sign);
    if (gFiredodoNormalAlphaProgram.isComplete())
        prepare_alpha_shader(&gFiredodoNormalAlphaProgram, true, water_sign);

    constexpr U32 materialPrograms = LLMaterial::SHADER_COUNT * 2;
    const auto prepareMaterials = [water_sign]<bool Observe>(U32* prepares) {
        for (U32 i = 0; i < materialPrograms; ++i)
        {
            prepare_alpha_shader<Observe>(&gDeferredMaterialProgram[i], true, water_sign, prepares);
        }
    };
#if LL_WINDOWS
    auto* const prep = LLPipeline::sRenderingHUDs ? sHudBlinnPrepProof : nullptr;
    const bool observe = prep && !prep->timingOnly;
    const bool time = prep && prep->timingOnly && ordinaryHud;
    const bool skipUnusedMaterials = ordinaryHud && !(prep && prep->forceLegacy);
    using PrepClock = std::chrono::steady_clock;
    const auto start = time ? PrepClock::now() : PrepClock::time_point{};
    if (!skipUnusedMaterials)
    {
        if (observe) prepareMaterials.operator()<true>(&prep->recursivePrepares);
        else prepareMaterials.operator()<false>(nullptr);
    }
    if (time)
    {
        prep->loopNs += static_cast<U64>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(PrepClock::now() - start).count());
        ++prep->timedLoops;
    }
    if (observe)
    {
        ++prep->hudPools;
        ++(ordinaryHud ? prep->ordinary : prep->fallback);
        if (hudAlpha && hudAlpha->completed && hudAlpha->completed->empty()) ++prep->completedEmpty;
        (skipUnusedMaterials ? prep->skippedPrograms : prep->legacyPrograms) += materialPrograms;
    }
#else
    prepareMaterials.operator()<false>(nullptr);
#endif

    pbr_shader =
        (LLPipeline::sRenderingHUDs) ? &gHUDPBRAlphaProgram :
        &gDeferredPBRAlphaProgram;

    prepare_alpha_shader(pbr_shader, true, water_sign);

    // explicitly unbind here so render loop doesn't make assumptions about the last shader
    // already being setup for rendering
    LLGLSLShader::unbind();

    if (!LLPipeline::sRenderingHUDs)
    {
        // first pass, render rigged objects only and render to depth buffer
        forwardRender(true);
    }

    // second pass, regular forward alpha rendering
    forwardRender(false, hudGltfGeometry, highlightProof, hudAlpha);

    // final pass, render to depth for depth of field effects
    if (!LLPipeline::sImpostorRender && LLPipeline::RenderDepthOfField && !gCubeSnapshot && !LLPipeline::sRenderingHUDs && getType() == LLDrawPool::POOL_ALPHA_POST_WATER)
    {
        //update depth buffer sampler
        simple_shader = fullbright_shader = &gDeferredFullbrightAlphaMaskProgram;

        simple_shader->bind();
        simple_shader->setMinimumAlpha(0.33f);

        // mask off color buffer writes as we're only writing to depth buffer
        gGL.setColorMask(false, false);

        // If the face is more than 90% transparent, then don't update the Depth buffer for Dof
        // We don't want the nearly invisible objects to cause of DoF effects
        renderAlpha(getVertexDataMask() | LLVertexBuffer::MAP_TEXTURE_INDEX | LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_TEXCOORD2,
            true); // <--- discard mostly transparent faces

        gGL.setColorMask(true, false);
    }
}

void LLDrawPoolAlpha::forwardRender(bool rigged, const FiredodoHudGltfInputs* hudGltfGeometry,
                                    FiredodoHudGltfHighlightProof* highlightProof,
                                    const FiredodoHudAlphaInput* hudAlpha)
{
    gPipeline.enableLightsDynamic();

    LLGLSPipelineAlpha gls_pipeline_alpha;

    //enable writing to alpha for emissive effects
    gGL.setColorMask(true, true);

    bool write_depth = rigged ||
        LLDrawPoolWater::sSkipScreenCopy
        // we want depth written so that rendered alpha will
        // contribute to the alpha mask used for impostors
        || LLPipeline::sImpostorRenderAlphaDepthPass
        || getType() == LLDrawPoolAlpha::POOL_ALPHA_PRE_WATER; // needed for accurate water fog


    LLGLDepthTest depth(GL_TRUE, write_depth ? GL_TRUE : GL_FALSE);

    mColorSFactor = LLRender::BF_SOURCE_ALPHA;           // } regular alpha blend
    mColorDFactor = LLRender::BF_ONE_MINUS_SOURCE_ALPHA; // }
    mAlphaSFactor = LLRender::BF_ZERO;                         // } glow suppression
    mAlphaDFactor = LLRender::BF_ONE_MINUS_SOURCE_ALPHA;       // }
    gGL.blendFunc(mColorSFactor, mColorDFactor, mAlphaSFactor, mAlphaDFactor);

    if (rigged && mType == LLDrawPool::POOL_ALPHA_POST_WATER)
    { // draw GLTF scene to depth buffer before rigged alpha
        LL::GLTFSceneManager::instance().render(false, false);
        LL::GLTFSceneManager::instance().render(false, true);
        LL::GLTFSceneManager::instance().render(false, false, true);
        LL::GLTFSceneManager::instance().render(false, true, true);
    }

#if !LL_WINDOWS
    // Source forward shaders expose one color output. Preserve every other
    // deferred material plane through both alpha traversals.
    FiredodoImpostorAlphaTargetScope sourceTargets;
    if(!sourceTargets.ready())return;

    // If the face is more than 90% transparent, then don't update the Depth buffer for Dof
    // We don't want the nearly invisible objects to cause of DoF effects
    const unsigned sourceSweep=LLPipeline::sImpostorRenderAlphaDepthPass?1u:0u;
    const bool nativeSourcePhase=getType()==LLDrawPool::POOL_ALPHA_POST_WATER &&
        firedodoImpostorViewerAlphaPhaseBegin(rigged,sourceSweep);
    renderAlpha(getVertexDataMask() | LLVertexBuffer::MAP_TEXTURE_INDEX | LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_TEXCOORD2, false, rigged, hudAlpha);
    if(nativeSourcePhase)firedodoImpostorViewerPhaseEnd();
#else
    renderAlpha(getVertexDataMask() | LLVertexBuffer::MAP_TEXTURE_INDEX | LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_TEXCOORD2, false, rigged, hudAlpha);
#endif

    gGL.setColorMask(true, false);

    if (!rigged && (LLPipeline::sRenderingHUDs || getType() == LLDrawPoolAlpha::POOL_ALPHA_POST_WATER))
    { //render "highlight alpha" on final non-rigged pass for non-HUDs (HUDs only run pre-water alpha pass)
        // NOTE -- hacky call here protected by !rigged instead of alongside "forwardRender"
        // so renderDebugAlpha is executed while gls_pipeline_alpha and depth GL state
        // variables above are still in scope
        renderDebugAlpha(hudGltfGeometry, highlightProof);
    }
}

void LLDrawPoolAlpha::renderDebugAlpha(const FiredodoHudGltfInputs* hudGltfGeometry,
                                       FiredodoHudGltfHighlightProof* highlightProof)
{
    if (sShowDebugAlpha && !gCubeSnapshot && !LLPipeline::sReflectionRender)
    {
        gHighlightProgram.bind();
        gGL.diffuseColor4f(1, 0, 0, 1);
        gGL.getTexUnit(0)->bindFast(LLViewerFetchedTexture::getSmokeImage());


        renderAlphaHighlight();

        pushUntexturedBatches(LLRenderPass::PASS_ALPHA_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_ALPHA_INVISIBLE);

        // Material alpha mask
        gGL.diffuseColor4f(0, 0, 1, 1);
        pushUntexturedBatches(LLRenderPass::PASS_MATERIAL_ALPHA_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_NORMMAP_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_SPECMAP_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_NORMSPEC_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK);

        // Keep the Highlight shader and smoke texture active for both input routes.
        auto* route = highlightProof ? (hudGltfGeometry ? &highlightProof->owned : &highlightProof->legacy) : nullptr;
        auto submitHighlight = [&](LLDrawInfo& draw) {
            pushUntexturedBatch(draw);
            if (route)
            {
                ++route->entries;
                route->draws += draw.mCount != 0u;
            }
        };
        if (hudGltfGeometry)
        {
            for (const auto& draw : hudGltfGeometry->mask)
            {
                submitHighlight(*draw.get());
            }
        }
        else if (route)
        {
            auto* begin = gPipeline.beginRenderMap(LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK);
            auto* end = gPipeline.endRenderMap(LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK);
            for (auto it = begin; it != end; )
            {
                LLDrawInfo* draw = *it;
                LLCullResult::increment_iterator(it, end);
                submitHighlight(*draw);
            }
        }
        else
        {
            pushUntexturedBatches(LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK);
        }
        if (route)
        {
            ++route->reads;
        }

        gGL.diffuseColor4f(0, 1, 0, 1);
        pushUntexturedBatches(LLRenderPass::PASS_INVISIBLE);
        // <FS:Beq> FIRE-32132 et al. Allow rigged mesh transparency highlights to be toggled
        if (sShowDebugAlphaRigged)
        {
        // </FS:Beq>
        gHighlightProgram.mRiggedVariant->bind();
        gGL.diffuseColor4f(0, 1, 0, 1);// <FS:Beq/> FIRE-32132 et al. (can plain PASS_ALPHA_MASK_RIGGED exist?) paint it green if so.
        pushRiggedBatches(LLRenderPass::PASS_ALPHA_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED, false);

        // Material alpha mask
        gGL.diffuseColor4f(0, 1, 1, 1);// <FS:Beq/> FIRE-32132 et al. Allow rigged mesh transparency highlights to be toggled
        pushRiggedBatches(LLRenderPass::PASS_MATERIAL_ALPHA_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_NORMMAP_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_SPECMAP_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_NORMSPEC_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED, false);

        gGL.diffuseColor4f(0, 1, 0, 1);
        pushRiggedBatches(LLRenderPass::PASS_INVISIBLE_RIGGED, false);
        // <FS:Beq> FIRE-32132 et al. Allow rigged mesh transparency highlights to be toggled
        }
        // </FS:Beq>
        LLGLSLShader::sCurBoundShaderPtr->unbind();
    }
}

void LLDrawPoolAlpha::renderAlphaHighlight()
{
    for (int pass = 0; pass < 2; ++pass)
    { //two passes, one rigged and one not
        const LLVOAvatar* lastAvatar = nullptr;
        U64 lastMeshId = 0;
        bool skipLastSkin = false;

        LLCullResult::sg_iterator begin = pass == 0 ? gPipeline.beginAlphaGroups() : gPipeline.beginRiggedAlphaGroups();
        LLCullResult::sg_iterator end = pass == 0 ? gPipeline.endAlphaGroups() : gPipeline.endRiggedAlphaGroups();

        for (LLCullResult::sg_iterator i = begin; i != end; ++i)
        {
            LLSpatialGroup* group = *i;
            if (group->getSpatialPartition()->mRenderByGroup &&
                !group->isDead())
            {
                LLSpatialGroup::drawmap_elem_t& draw_info = group->getOrCreateDrawMapEntry(LLRenderPass::PASS_ALPHA+pass); // <-- hacky + pass to use PASS_ALPHA_RIGGED on second pass

                for (LLSpatialGroup::drawmap_elem_t::iterator k = draw_info.begin(); k != draw_info.end(); ++k)
                {
                    LLDrawInfo& params = **k;

                    bool rigged = (params.mAvatar != nullptr);
                    gHighlightProgram.bind(rigged);

                    if (rigged)
                    {
                        if (!uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
                        { // failed to upload matrix palette, skip rendering
                            continue;
                        }
                    }

                    // <FS:Beq> FIRE-32132 et al. Allow rigged mesh transparency highlights to be toggled
                    if (rigged && !sShowDebugAlphaRigged)
                    {
                        // if we don't want to show rigged alpha highlights then skip
                        continue;
                    }
                    else if (rigged && sShowDebugAlphaRigged)
                    {
                        // if we do and this is rigged then use a different colour
                        gGL.diffuseColor4f(1, 0.5, 0, 1);
                    }
                    else // NB dangling else to drop through to "normal behaviour"
                    // </FS:Beq>
                    gGL.diffuseColor4f(1, 0, 0, 1);
                    LLRenderPass::applyModelMatrix(params);
                    params.mVertexBuffer->setBuffer();
                    params.mVertexBuffer->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
                }
            }
        }
    }

    // make sure static version of highlight shader is bound before returning
    gHighlightProgram.bind();
}

inline bool IsFullbright(LLDrawInfo& params)
{
    return params.mFullbright;
}

inline bool IsMaterial(LLDrawInfo& params)
{
    return params.mMaterial != nullptr;
}

inline bool IsEmissive(LLDrawInfo& params)
{
    return params.mVertexBuffer->hasDataType(LLVertexBuffer::TYPE_EMISSIVE);
}

inline void Draw(LLDrawInfo* draw, U32 mask)
{
    draw->mVertexBuffer->setBuffer();
    LLRenderPass::applyModelMatrix(*draw);
    draw->mVertexBuffer->drawRange(LLRender::TRIANGLES, draw->mStart, draw->mEnd, draw->mCount, draw->mOffset);
}

bool LLDrawPoolAlpha::TexSetup(LLDrawInfo* draw, bool use_material)
{
    bool tex_setup = false;

    if (draw->mGLTFMaterial)
    {
        if (draw->mTextureMatrix)
        {
            tex_setup = true;
            gGL.getTexUnit(0)->activate();
            gGL.matrixMode(LLRender::MM_TEXTURE);
            gGL.loadMatrix((GLfloat*)draw->mTextureMatrix->mMatrix);
            gPipeline.mTextureMatrixOps++;
        }
    }
    else
    {
        if (!LLPipeline::sRenderingHUDs && use_material && current_shader)
        {
            if (draw->mNormalMap)
            {
                current_shader->bindTexture(LLShaderMgr::BUMP_MAP, draw->mNormalMap);
            }

            if (draw->mSpecularMap)
            {
                current_shader->bindTexture(LLShaderMgr::SPECULAR_MAP, draw->mSpecularMap);
            }
        }
        else if (current_shader == simple_shader || current_shader == simple_shader->mRiggedVariant)
        {
            current_shader->bindTexture(LLShaderMgr::BUMP_MAP, LLViewerFetchedTexture::sFlatNormalImagep);
            current_shader->bindTexture(LLShaderMgr::SPECULAR_MAP, LLViewerFetchedTexture::sWhiteImagep);
        }
        if (draw->mTextureList.size() > 1)
        {
            for (U32 i = 0; i < draw->mTextureList.size(); ++i)
            {
                if (draw->mTextureList[i].notNull())
                {
                    gGL.getTexUnit(i)->bindFast(draw->mTextureList[i]);
                }
            }
        }
        else
        { //not batching textures or batch has only 1 texture -- might need a texture matrix
            if (draw->mTexture.notNull())
            {
                if (use_material)
                {
                    current_shader->bindTexture(LLShaderMgr::DIFFUSE_MAP, draw->mTexture);
                }
                else
                {
                    gGL.getTexUnit(0)->bindFast(draw->mTexture);
                }

                if (draw->mTextureMatrix)
                {
                    tex_setup = true;
                    gGL.getTexUnit(0)->activate();
                    gGL.matrixMode(LLRender::MM_TEXTURE);
                    gGL.loadMatrix((GLfloat*)draw->mTextureMatrix->mMatrix);
                    gPipeline.mTextureMatrixOps++;
                }
            }
            else
            {
                gGL.getTexUnit(0)->unbindFast(LLTexUnit::TT_TEXTURE);
            }
        }
    }

    return tex_setup;
}

void LLDrawPoolAlpha::RestoreTexSetup(bool tex_setup)
{
    if (tex_setup)
    {
        gGL.getTexUnit(0)->activate();
        gGL.matrixMode(LLRender::MM_TEXTURE);
        gGL.loadIdentity();
        gGL.matrixMode(LLRender::MM_MODELVIEW);
    }
}

void LLDrawPoolAlpha::drawEmissive(LLDrawInfo* draw)
{
    LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, 1.f);
    draw->mVertexBuffer->setBuffer();
    draw->mVertexBuffer->drawRange(LLRender::TRIANGLES, draw->mStart, draw->mEnd, draw->mCount, draw->mOffset);
#if !LL_WINDOWS
    if(activeNativeAlphaGlow)
        activeNativeAlphaGlow->afterGlowDraw(*draw,current_shader,false,draw->mAvatar!=nullptr);
#endif
}


void LLDrawPoolAlpha::renderEmissives(std::vector<LLDrawInfo*>& emissives)
{
    emissive_shader->bind();
    emissive_shader->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, 1.f);

    for (LLDrawInfo* draw : emissives)
    {
        bool tex_setup = TexSetup(draw, false);
        drawEmissive(draw);
        RestoreTexSetup(tex_setup);
    }
}

void LLDrawPoolAlpha::renderPbrEmissives(std::vector<LLDrawInfo*>& emissives)
{
    pbr_emissive_shader->bind();

    for (LLDrawInfo* draw : emissives)
    {
        llassert(draw->mGLTFMaterial);
        LLGLDisable cull_face(draw->mGLTFMaterial->mDoubleSided ? GL_CULL_FACE : 0);
        draw->mGLTFMaterial->bind(draw->mTexture);
        draw->mVertexBuffer->setBuffer();
        draw->mVertexBuffer->drawRange(LLRender::TRIANGLES, draw->mStart, draw->mEnd, draw->mCount, draw->mOffset);
#if !LL_WINDOWS
        if(activeNativeAlphaGlow) activeNativeAlphaGlow->afterGlowDraw(*draw,current_shader,true,false);
#endif
    }
}

void LLDrawPoolAlpha::renderRiggedEmissives(std::vector<LLDrawInfo*>& emissives)
{
    LLGLDepthTest depth(GL_TRUE, GL_FALSE); //disable depth writes since "emissive" is additive so sorting doesn't matter
    LLGLSLShader* shader = emissive_shader->mRiggedVariant;
    shader->bind();
    shader->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, 1.f);

    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;

    for (LLDrawInfo* draw : emissives)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("Emissives");

        if (uploadMatrixPalette(draw->mAvatar, draw->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
        {
            bool tex_setup = TexSetup(draw, false);
            drawEmissive(draw);
            RestoreTexSetup(tex_setup);
        }
    }
}

void LLDrawPoolAlpha::renderRiggedPbrEmissives(std::vector<LLDrawInfo*>& emissives)
{
    LLGLDepthTest depth(GL_TRUE, GL_FALSE); //disable depth writes since "emissive" is additive so sorting doesn't matter
    pbr_emissive_shader->bind(true);

    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;

    for (LLDrawInfo* draw : emissives)
    {
        if (!uploadMatrixPalette(draw->mAvatar, draw->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
        { // failed to upload matrix palette, skip rendering
            continue;
        }

        LLGLDisable cull_face(draw->mGLTFMaterial->mDoubleSided ? GL_CULL_FACE : 0);
        draw->mGLTFMaterial->bind(draw->mTexture);
        draw->mVertexBuffer->setBuffer();
        draw->mVertexBuffer->drawRange(LLRender::TRIANGLES, draw->mStart, draw->mEnd, draw->mCount, draw->mOffset);
#if !LL_WINDOWS
        if(activeNativeAlphaGlow) activeNativeAlphaGlow->afterGlowDraw(*draw,current_shader,true,true);
#endif
    }
}

void LLDrawPoolAlpha::renderAlpha(U32 mask, bool depth_only, bool rigged,
                                  const FiredodoHudAlphaInput* hudAlpha)
{
    FiredodoRenderBridge::getInstance().cancelLiveScenePrefetch();
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
#if !LL_WINDOWS
    const bool nativeAlphaMainView=!depth_only && !LLPipeline::sRenderingHUDs && !gCubeSnapshot &&
        !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender && !LLPipeline::sImpostorRender;
    std::unique_ptr<NativeAlphaBlendCapture> nativeAlpha;
    if(nativeAlphaMainView && FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesAlphaBlend())
        nativeAlpha=std::make_unique<NativeAlphaBlendCapture>(getType()==LLDrawPool::POOL_ALPHA_PRE_WATER,rigged);
    struct RestoreGlowCapture
    {
        NativeAlphaBlendCapture* previous;
        ~RestoreGlowCapture() { activeNativeAlphaGlow=previous; }
    } restoreGlowCapture{activeNativeAlphaGlow};
    activeNativeAlphaGlow=nativeAlpha.get();
#endif
    // Ordinary alpha/emissive draws do not change GL_VIEWPORT, and each hybrid
    // insertion restores it. Keep this snapshot local to this invocation, not
    // the frame (pre/post-water, reflection and resized targets are distinct).
    FiredodoGLPassViewport replacementViewport;
    // Sampler assignments belong to the two stable global resolve programs,
    // not a frame/target. Revision/context keys invalidate stale validated reads.
    static thread_local FiredodoAlphaSamplerCache replacementSamplers;
    bool initialized_lighting = false;
    bool light_enabled = true;
    S32  last_is_particle = -1;

    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    const LLGLSLShader* lastAvatarShader = nullptr;
    bool skipLastSkin = false;

    auto* const hudProof = hudAlpha ? hudAlpha->proof : nullptr;
    FiredodoHudAlphaInput::Groups groups;
    if (hudAlpha && hudAlpha->completed)
    {
        groups = *hudAlpha->completed;
        if (hudProof) ++hudProof->completedReads;
    }
    else if (rigged)
    {
        groups = {gPipeline.beginRiggedAlphaGroups(), gPipeline.endRiggedAlphaGroups()};
    }
    else
    {
        groups = {gPipeline.beginAlphaGroups(), gPipeline.endAlphaGroups()};
        if (hudProof)
        {
            ++hudProof->legacyBegins;
            ++hudProof->legacyEnds;
        }
    }
    if (hudProof) hudProof->groups += groups.size();

    LLEnvironment& env = LLEnvironment::instance();
    F32 water_height = env.getWaterHeight();

    bool above_water = getType() == LLDrawPool::POOL_ALPHA_POST_WATER;
    if (LLPipeline::sUnderWaterRender)
    {
        above_water = !above_water;
    }


    for (LLSpatialGroup* group : groups)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("renderAlpha - group");
        llassert(group);
        llassert(group->getSpatialPartition());

        if (group->getSpatialPartition()->mRenderByGroup &&
            !group->isDead())
        {

            LLSpatialBridge* bridge = group->getSpatialPartition()->asBridge();
            const LLVector4a* ext = bridge ? bridge->getSpatialExtents() : group->getExtents();

            if (!LLPipeline::sRenderingHUDs) // ignore above/below water for HUD render
            {
                if (above_water)
                { // reject any spatial groups that have no part above water
                    if (ext[1].getF32ptr()[2] < water_height)
                    {
                        continue;
                    }
                }
                else
                { // reject any spatial groups that he no part below water
                    if (ext[0].getF32ptr()[2] > water_height)
                    {
                        continue;
                    }
                }
            }

            static std::vector<LLDrawInfo*> emissives;
            static std::vector<LLDrawInfo*> rigged_emissives;
            static std::vector<LLDrawInfo*> pbr_emissives;
            static std::vector<LLDrawInfo*> pbr_rigged_emissives;

            emissives.resize(0);
            rigged_emissives.resize(0);
            pbr_emissives.resize(0);
            pbr_rigged_emissives.resize(0);

            bool is_particle_or_hud_particle = group->getSpatialPartition()->mPartitionType == LLViewerRegion::PARTITION_PARTICLE
                                                      || group->getSpatialPartition()->mPartitionType == LLViewerRegion::PARTITION_HUD_PARTICLE;

            // <FS:LO> Dont suspend partical processing while particles are hidden, just skip over drawing them
            if(!(gPipeline.sRenderParticles) && (
                                                 group->getSpatialPartition()->mPartitionType == LLViewerRegion::PARTITION_PARTICLE ||
                                                 group->getSpatialPartition()->mPartitionType == LLViewerRegion::PARTITION_HUD_PARTICLE))
            {
                continue;
            }
            // </FS:LO>

            bool disable_cull = is_particle_or_hud_particle;
            LLGLDisable cull(disable_cull ? GL_CULL_FACE : 0);

            LLSpatialGroup::drawmap_elem_t& draw_info = group->getOrCreateDrawMapEntry(rigged ? LLRenderPass::PASS_ALPHA_RIGGED : LLRenderPass::PASS_ALPHA);

            for (LLSpatialGroup::drawmap_elem_t::iterator k = draw_info.begin(); k != draw_info.end(); ++k)
            {
                LLDrawInfo& params = **k;
                if ((bool)params.mAvatar != rigged)
                {
                    continue;
                }
                FiredodoRenderBridge& firedodo = FiredodoRenderBridge::getInstance();
                unsigned replacementDraws = 0;
#if !LL_WINDOWS
                firedodo_alpha_capture::DrawScope alphaCapture(
                    !depth_only && !rigged && !LLPipeline::sRenderingHUDs && !gCubeSnapshot &&
                    !LLPipeline::sReflectionRender && !is_particle_or_hud_particle,
                    static_cast<int>(gPipeline.mRT->screen.getWidth()),
                    static_cast<int>(gPipeline.mRT->screen.getHeight()), [&params]()
                    {
                        std::ostringstream info;
                        info << "stage=sorted-alpha-batch\nindices=" << params.mCount
                             << "\nfullbright=" << params.mFullbright
                             << "\nmaterial=" << (params.mMaterial != nullptr)
                             << "\ntexture=" << (params.mTexture ? params.mTexture->getID().asString() : "none");
                        return info.str();
                    });
#endif
                if (!depth_only && !rigged && !LLPipeline::sRenderingHUDs && !gCubeSnapshot &&
                    !LLPipeline::sReflectionRender &&
                    (replacementDraws = firedodo.renderLiveGBufferSceneReplacementRun(
                        params,
                        !is_particle_or_hud_particle && std::next(k) != draw_info.end() ? *std::next(k) : nullptr,
                        replacementViewport,
                        replacementSamplers,
                        static_cast<S32>(gPipeline.mRT->screen.getWidth()),
                        static_cast<S32>(gPipeline.mRT->screen.getHeight()),
                        is_particle_or_hud_particle)) != 0)
                {
#if !LL_WINDOWS
                    alphaCapture.replaced(replacementDraws);
                    if(nativeAlpha) nativeAlpha->replacedDraws+=replacementDraws;
#endif
                    // The replacement is a full-screen 2D pass.  It changes
                    // the bound shader, texture bindings, blend function and
                    // matrix hashes in the middle of Firestorm's sorted alpha
                    // loop.  Leaving those changes for the next draw made an
                    // unowned alpha face consume stale lighting/transform
                    // state, so it could appear fullbright or detached while
                    // the camera moved.  Re-establish a valid alpha baseline
                    // and invalidate every local state cache before skipping
                    // the owned draw.
                    gPipeline.bindDeferredShaderFast(*simple_shader);
                    gGL.getTexUnit(0)->activate();
                    gGL.blendFunc(mColorSFactor, mColorDFactor, mAlphaSFactor, mAlphaDFactor);
                    gGLLastMatrix = nullptr;
                    initialized_lighting = false;
                    light_enabled = true;
                    last_is_particle = -1;
                    lastAvatar = nullptr;
                    lastMeshId = 0;
                    lastAvatarShader = nullptr;
                    skipLastSkin = false;
                    target_shader = nullptr;
                    firedodo.noteLiveSceneReplacementAlphaDrawSkipped();
                    if (replacementDraws == 2)
                    {
                        // Both immediate neighbours were consumed, in order.
                        // A partial pair returns one; the next loop iteration
                        // then retains the unconsumed neighbour on its own path.
                        ++k;
                        firedodo.noteLiveSceneReplacementAlphaDrawSkipped();
                    }
                    continue;
                }

                LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("ra - push batch");

                LLRenderPass::applyModelMatrix(params);

                LLMaterial* mat = NULL;
                LLGLTFMaterial *gltf_mat = params.mGLTFMaterial;

                LLGLDisable cull_face(gltf_mat && gltf_mat->mDoubleSided ? GL_CULL_FACE : 0);

                if (gltf_mat && gltf_mat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND)
                {
                    target_shader = pbr_shader;
                    if (params.mAvatar != nullptr)
                    {
                        target_shader = target_shader->mRiggedVariant;
                    }

                    // shader must be bound before LLGLTFMaterial::bind
                    if (current_shader != target_shader || last_is_particle != 0)
                    {
                        if (current_shader != target_shader)
                        {
                            gPipeline.bindDeferredShaderFast(*target_shader);
                        }
                        static LLStaticHashedString sIsParticle("is_particle");
                        target_shader->uniform1i(sIsParticle, 0);
                        last_is_particle = 0;
                    }

                    params.mGLTFMaterial->bind(params.mTexture);
                }
                else
                {
                    mat = LLPipeline::sRenderingHUDs ? nullptr : params.mMaterial;

                    if (params.mFullbright)
                    {
                        // Turn off lighting if it hasn't already been so.
                        if (light_enabled || !initialized_lighting)
                        {
                            initialized_lighting = true;
                            target_shader = fullbright_shader;

                            light_enabled = false;
                        }
                    }
                    // Turn on lighting if it isn't already.
                    else if (!light_enabled || !initialized_lighting)
                    {
                        initialized_lighting = true;
                        target_shader = simple_shader;
                        light_enabled = true;
                    }

                    if (LLPipeline::sRenderingHUDs)
                    {
                        target_shader = fullbright_shader;
                    }
                    else if (mat)
                    {
                        U32 mask = params.mShaderMask;

                        llassert(mask < LLMaterial::SHADER_COUNT);
                        target_shader = &(gDeferredMaterialProgram[mask]);
                    }
                    else if (!params.mFullbright)
                    {
                        target_shader = simple_shader;
                    }
                    else
                    {
                        target_shader = fullbright_shader;
                    }

                    if (params.mAvatar != nullptr)
                    {
                        llassert(target_shader->mRiggedVariant != nullptr);
                        target_shader = target_shader->mRiggedVariant;
                    }

                    S32 cur_is_particle = (is_particle_or_hud_particle && !LLPipeline::sRenderingHUDs) ? 1 : 0;
                    if (current_shader != target_shader || last_is_particle != cur_is_particle)
                    {// If we need shaders, and we're not ALREADY using the proper shader, then bind it
                    // (this way we won't rebind shaders unnecessarily).
                        if (current_shader != target_shader)
                        {
                            gPipeline.bindDeferredShaderFast(*target_shader);

                            if (params.mFullbright)
                            { // make sure the bind the exposure map for fullbright shaders so they can cancel out exposure
                                S32 channel = target_shader->enableTexture(LLShaderMgr::EXPOSURE_MAP);
                                if (channel > -1)
                                {
                                    gGL.getTexUnit(channel)->bind(&gPipeline.mExposureMap);
                                }
                            }
                        }

                        // <FS:Firedodo> Lit Particles
                        static LLStaticHashedString sIsParticle("is_particle");
                        target_shader->uniform1i(sIsParticle, cur_is_particle);
                        last_is_particle = cur_is_particle;
                        // </FS:Firedodo>
                    }

                    LLVector4 spec_color(1, 1, 1, 1);
                    F32 env_intensity = 0.0f;
                    F32 brightness = 1.0f;

                    // We have a material.  Supply the appropriate data here.
                    if (mat)
                    {
                        spec_color = params.mSpecColor;
                        env_intensity = params.mEnvIntensity;
                        brightness = params.mFullbright ? 1.f : 0.f;
                    }

                    if (current_shader)
                    {
                        current_shader->uniform4f(LLShaderMgr::SPECULAR_COLOR, spec_color.mV[VRED], spec_color.mV[VGREEN], spec_color.mV[VBLUE], spec_color.mV[VALPHA]);
                        current_shader->uniform1f(LLShaderMgr::ENVIRONMENT_INTENSITY, env_intensity);
                        current_shader->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, brightness);
                    }
                }

                if (params.mAvatar && !uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, lastAvatarShader, skipLastSkin))
                {
                    continue;
                }

                bool tex_setup = TexSetup(&params, (mat != nullptr));

                {
                    gGL.blendFunc((LLRender::eBlendFactor) params.mBlendFuncSrc, (LLRender::eBlendFactor) params.mBlendFuncDst, mAlphaSFactor, mAlphaDFactor);

                    bool reset_minimum_alpha = false;
                    if (!LLPipeline::sImpostorRender &&
                        params.mBlendFuncDst != LLRender::BF_SOURCE_ALPHA &&
                        params.mBlendFuncSrc != LLRender::BF_SOURCE_ALPHA)
                    { // this draw call has a custom blend function that may require rendering of "invisible" fragments
                        current_shader->setMinimumAlpha(0.f);
                        reset_minimum_alpha = true;
                    }

                    params.mVertexBuffer->setBuffer();
                    params.mVertexBuffer->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
#if LL_WINDOWS
                    if (LLPipeline::sRenderingHUDs && sHudBlinnPrepProof && !sHudBlinnPrepProof->timingOnly && params.mCount > 0)
                    {
                        auto& proof = *sHudBlinnPrepProof;
                        if (params.mGLTFMaterial.notNull() && current_shader == pbr_shader) ++proof.gltfDraws;
                        else if (params.mGLTFMaterial.isNull() && current_shader == fullbright_shader)
                        {
                            ++(params.mMaterial.notNull() ? proof.blinnDraws : proof.classicDraws);
                        }
                        else ++proof.otherDraws;
                    }
#endif
                    if (hudProof && params.mCount > 0)
                    {
                        ++hudProof->batches;
                        const auto addByte = [&](U8 byte) {
                            hudProof->orderedDigest = (hudProof->orderedDigest ^ byte) * 1099511628211ull;
                        };
                        for (U8 byte : params.mMaterialID.mData) addByte(byte);
                        for (U32 field : {static_cast<U32>(params.mStart), static_cast<U32>(params.mEnd),
                                          static_cast<U32>(params.mCount), static_cast<U32>(params.mOffset)})
                        {
                            for (U32 shift = 0; shift < 32u; shift += 8u)
                                addByte(static_cast<U8>(field >> shift));
                        }
                    }
                    stop_glerror();

#if !LL_WINDOWS
                    firedodoCaptureImpostorAlphaAfterDraw(params,current_shader);

                    if(nativeAlpha) nativeAlpha->afterDraw(params,current_shader,simple_shader,fullbright_shader,pbr_shader,
                        mat!=nullptr,gltf_mat!=nullptr,rigged,is_particle_or_hud_particle);
#endif

                    if (reset_minimum_alpha)
                    {
                        current_shader->setMinimumAlpha(MINIMUM_ALPHA);
                    }
                }

                // If this alpha mesh has glow, then draw it a second time to add the destination-alpha (=glow).  Interleaving these state-changing calls is expensive, but glow must be drawn Z-sorted with alpha.
                if (getType() != LLDrawPool::POOL_ALPHA_PRE_WATER &&
                    params.mVertexBuffer->hasDataType(LLVertexBuffer::TYPE_EMISSIVE))
                {
                    if (params.mAvatar != nullptr)
                    {
                        if (params.mGLTFMaterial.isNull())
                        {
                            rigged_emissives.push_back(&params);
                        }
                        else
                        {
                            pbr_rigged_emissives.push_back(&params);
                        }
                    }
                    else
                    {
                        if (params.mGLTFMaterial.isNull())
                        {
                            emissives.push_back(&params);
                        }
                        else
                        {
                            pbr_emissives.push_back(&params);
                        }
                    }
                }

                if (tex_setup)
                {
                    gGL.getTexUnit(0)->activate();
                    gGL.matrixMode(LLRender::MM_TEXTURE);
                    gGL.loadIdentity();
                    gGL.matrixMode(LLRender::MM_MODELVIEW);
                }
            }

            // render emissive faces into alpha channel for bloom effects
            if (!depth_only)
            {
                gPipeline.enableLightsDynamic();

                // install glow-accumulating blend mode
                // don't touch color, add to alpha (glow)
                gGL.blendFunc(LLRender::BF_ZERO, LLRender::BF_ONE, LLRender::BF_ONE, LLRender::BF_ONE);

                bool rebind = false;
                LLGLSLShader* lastShader = current_shader;
                if (!emissives.empty())
                {
                    light_enabled = true;
                    renderEmissives(emissives);
                    rebind = true;
                }

                if (!pbr_emissives.empty())
                {
                    light_enabled = true;
                    renderPbrEmissives(pbr_emissives);
                    rebind = true;
                }

                if (!rigged_emissives.empty())
                {
                    light_enabled = true;
                    renderRiggedEmissives(rigged_emissives);
                    rebind = true;
                }

                if (!pbr_rigged_emissives.empty())
                {
                    light_enabled = true;
                    renderRiggedPbrEmissives(pbr_rigged_emissives);
                    rebind = true;
                }

                // restore our alpha blend mode
                gGL.blendFunc(mColorSFactor, mColorDFactor, mAlphaSFactor, mAlphaDFactor);

                if (lastShader && rebind)
                {
                    lastShader->bind();
                }
            }
        }
    }

    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    LLVertexBuffer::unbind();

    if (!light_enabled)
    {
        gPipeline.enableLightsDynamic();
    }
#if !LL_WINDOWS
    if(nativeAlpha) nativeAlpha->finish();
#endif
}
