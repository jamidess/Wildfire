/**
 * @file lldrawpooltree.cpp
 * @brief LLDrawPoolTree class implementation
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

#include "lldrawpooltree.h"

#include "lldrawable.h"
#include "llface.h"
#include "llsky.h"
#include "llvotree.h"
#include "pipeline.h"
#include "llviewercamera.h"
#include "llviewershadermgr.h"
#include "llrender.h"
#include "llviewercontrol.h"
#include "llviewerregion.h"
#include "llenvironment.h"
#include "llframetimer.h"
#include "firedodo_native_tree.h"
#include "firedodo_native_terrain.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_render_bridge.h"
#include "firedodo_directional_shadow_capture.h"
#include "firedodo_probe_environment_geometry_capture.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

extern bool gCubeSnapshot;

S32 LLDrawPoolTree::sDiffTex = 0;
static LLGLSLShader* shader = NULL;

#if !LL_WINDOWS
namespace
{
firedodo_native::TreeGeometrySnapshot& nativeTreeGeometrySnapshot()
{
    static firedodo_native::TreeGeometrySnapshot value; return value;
}
firedodo_native::TreeSnapshot& nativeTreeSnapshot()
{
    static firedodo_native::TreeSnapshot value; return value;
}
bool& nativeTreeSubmissionPending()
{
    static bool value=false; return value;
}
bool& nativeTreeLightingPending()
{
    static bool value=false; return value;
}
bool& nativeTreeParityPending()
{
    static bool value=false; return value;
}
bool& nativeTreeScenePending()
{
    static bool value=false; return value;
}
firedodo_native::TerrainLightingParameters& nativeTreeLightingParameters()
{
    static firedodo_native::TerrainLightingParameters value; return value;
}
}
#endif

LLDrawPoolTree::LLDrawPoolTree(LLViewerTexture *texturep) :
    LLFacePool(POOL_TREE),
    mTexturep(texturep)
{
    mTexturep->setAddressMode(LLTexUnit::TAM_WRAP);
}

//============================================
// deferred implementation
//============================================
void LLDrawPoolTree::beginDeferredPass(S32 pass)
{
    LL_RECORD_BLOCK_TIME(FTM_RENDER_TREES);

    shader = &gDeferredTreeProgram;
    shader->bind();
    shader->setMinimumAlpha(0.5f);
}

void LLDrawPoolTree::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED;
#if !LL_WINDOWS
    firedodo_probe_environment_capture::Tree localSourceTree(this);
#endif

    if (mDrawFace.empty())
    {
        return;
    }


// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
    if( (LLPipeline::sRenderTextures) )
        gGL.getTexUnit(sDiffTex)->bindFast( mTexturep );
    else
        gGL.getTexUnit(sDiffTex)->bindFast( LLViewerFetchedTexture::sDefaultDiffuseImagep );
// [/SL:KB]
//    gGL.getTexUnit(sDiffTex)->bindFast(mTexturep);
    mTexturep->addTextureStats(1024.f * 1024.f); // <=== keep Linden tree textures at full res

#if !LL_WINDOWS
    captureNativeTreeGeometry();

    firedodo_native::TreeFrameView native_view;
    const bool capture_matrices=nativeTreeSubmissionPending() && nativeTreeSnapshot().ready();
    const bool capture_lighting=capture_matrices && nativeTreeLightingPending();
    const bool capture_parity=capture_matrices && nativeTreeParityPending();
    const bool capture_scene=capture_matrices && nativeTreeScenePending();
    firedodo_native::TerrainParityReference parity_reference;
    if(capture_matrices)
    {
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[2]>0 && viewport[3]>0)
        {
            native_view.width=static_cast<std::uint32_t>(viewport[2]);
            native_view.height=static_cast<std::uint32_t>(viewport[3]);
            native_view.matrices.reserve(mDrawFace.size());
        }
        if(capture_lighting && !FiredodoRenderBridge::getInstance().
            captureNativeLightingParameters(nativeTreeLightingParameters()))
            nativeTreeLightingParameters().preExposure=0.f;
        if(capture_parity && native_view.width && native_view.height)
            FiredodoRenderBridge::getInstance().captureNativeTerrainParityBaseline(
                parity_reference,native_view.width,native_view.height);
    }
#endif

    for (std::vector<LLFace*>::iterator iter = mDrawFace.begin();
        iter != mDrawFace.end(); iter++)
    {
        LLFace* face = *iter;
        LLVertexBuffer* buff = face->getVertexBuffer();

        if (buff)
        {
            LLMatrix4* model_matrix = &(face->getDrawable()->getRegion()->mRenderMatrix);

            llassert(gGL.getMatrixMode() == LLRender::MM_MODELVIEW);
            LLRenderPass::applyModelMatrix(model_matrix);

#if !LL_WINDOWS
            if(capture_matrices && native_view.width && native_view.height)
            {
                gGL.syncMatrices();
                const GLint clip_location=shader && shader->mProgramObject ?
                    glGetUniformLocation(shader->mProgramObject,"modelview_projection_matrix"):-1;
                const GLint model_view_location=shader && shader->mProgramObject ?
                    glGetUniformLocation(shader->mProgramObject,"modelview_matrix"):-1;
                const GLint normal_location=shader && shader->mProgramObject ?
                    glGetUniformLocation(shader->mProgramObject,"normal_matrix"):-1;
                if(clip_location>=0 && model_view_location>=0 && normal_location>=0)
                {
                    std::array<float,16> clip_gl{},model_view_gl{};
                    std::array<float,9> normal_gl{};
                    glGetUniformfv(shader->mProgramObject,clip_location,clip_gl.data());
                    glGetUniformfv(shader->mProgramObject,model_view_location,model_view_gl.data());
                    glGetUniformfv(shader->mProgramObject,normal_location,normal_gl.data());
                    firedodo_native::TreeDrawMatrices matrices;
                    matrices.modelViewProjection=firedodo_native::treeClipFromOpenGL(clip_gl);
                    matrices.modelView=firedodo_native::treeMatrixFromOpenGL(model_view_gl);
                    matrices.normalTransform=firedodo_native::treeNormalFromOpenGL(normal_gl);
                    native_view.matrices.push_back(std::move(matrices));
                }
            }
#endif

            buff->setBuffer();
            buff->drawRange(LLRender::TRIANGLES, 0, buff->getNumVerts() - 1, buff->getNumIndices(), 0);
#if !LL_WINDOWS
            if(shader)localSourceTree.after(*face,*shader);
            firedodo_directional_shadow_capture::afterTree(*buff);
#endif
        }
    }

#if !LL_WINDOWS
    if(nativeTreeSubmissionPending())
    {
        const auto& snapshot=nativeTreeSnapshot();
        const bool complete=snapshot.ready() && native_view.valid(snapshot.draws().size());
        bool submitted=false;
#if LL_WINDOWS
        if(complete)
            submitted=FiredodoRenderBridge::getInstance().runNativeTreeDiagnostic(snapshot,native_view,
                capture_lighting?&nativeTreeLightingParameters():nullptr,
                capture_parity?&parity_reference:nullptr,capture_scene);
#endif
        std::uint64_t matrix_hash=1469598103934665603ull;
        for(const auto& matrices:native_view.matrices)
        {
            const auto* bytes=reinterpret_cast<const std::uint8_t*>(&matrices);
            for(std::size_t index=0;index<sizeof(matrices);++index)
                { matrix_hash^=bytes[index]; matrix_hash*=1099511628211ull; }
        }
        LL_INFOS("Firedodo") << "NativeTreeMatrices v1 complete=" << complete
            << " frame=" << LLFrameTimer::getFrameCount()
            << " draws=" << native_view.matrices.size()
            << " expectedDraws=" << snapshot.draws().size()
            << " viewport=" << native_view.width << 'x' << native_view.height
            << " matrixHash=0x" << std::hex << matrix_hash << std::dec
            << " lighting=" << capture_lighting
            << " parity=" << capture_parity
            << " composition=" << capture_scene
            << " nativeSubmission=" << submitted << LL_ENDL;
        nativeTreeSubmissionPending()=false;
        nativeTreeLightingPending()=false;
        nativeTreeParityPending()=false;
        nativeTreeScenePending()=false;
    }
#endif
}

void LLDrawPoolTree::captureNativeTreeGeometry()
{
#if !LL_WINDOWS
    static LLCachedControl<bool> capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTreeCaptureOnce", false);
    static LLCachedControl<bool> native_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTreeOnce", false);
    static LLCachedControl<bool> lighting_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTreeLightingOnce", false);
    static LLCachedControl<bool> parity_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTreeParityOnce", false);
    static LLCachedControl<bool> scene_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTreeSceneOnce", false);
    const bool main_view=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    const bool capture_requested=capture_once;
    const bool native_requested=native_once;
    const bool presentation_tree_requested=FiredodoRenderBridge::getInstance().
        nativeTerrainSkyPresentationIncludesTree();
    const bool lighting_requested=lighting_once || presentation_tree_requested;
    const bool parity_requested=parity_once;
    const bool scene_requested=scene_once;
    if((!capture_requested && !native_requested && !lighting_requested && !parity_requested &&
        !scene_requested) || !main_view ||
       mDrawFace.empty()) return;
    // LLCachedControl reflects setBOOL immediately. Preserve both one-shot requests
    // before resetting them so the native request cannot erase its own submission.
    if(capture_requested) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTreeCaptureOnce", false);
    if(native_requested) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTreeOnce", false);
    if(lighting_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTreeLightingOnce", false);
    if(parity_requested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTreeParityOnce", false);
    if(scene_requested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTreeSceneOnce", false);
    nativeTreeSubmissionPending()=native_requested || lighting_requested || parity_requested ||
        scene_requested;
    nativeTreeLightingPending()=lighting_requested || scene_requested;
    nativeTreeParityPending()=parity_requested;
    nativeTreeScenePending()=scene_requested;

    struct FaceStorage
    {
        std::vector<firedodo_native::TreeVertex> vertices;
        std::vector<std::uint32_t> indices;
        LLVertexBuffer* buffer=nullptr;
        LLViewerRegion* region=nullptr;
    };
    std::vector<FaceStorage> storage;
    storage.reserve(mDrawFace.size());
    auto check=firedodo_native::TreeCheck::Ready;
    try
    {
        for(LLFace* face:mDrawFace)
        {
            if(!face || !face->getDrawable() || !face->getDrawable()->getRegion() ||
               !face->getVertexBuffer())
            {
                check=firedodo_native::TreeCheck::Missing;
                break;
            }
            FaceStorage owned;
            owned.buffer=face->getVertexBuffer();
            owned.region=face->getDrawable()->getRegion();
            const U32 vertex_count=owned.buffer->getNumVerts();
            const U32 index_count=owned.buffer->getNumIndices();
            if(!vertex_count || !index_count)
            {
                check=firedodo_native::TreeCheck::Missing;
                break;
            }
            owned.vertices.resize(vertex_count);
            owned.indices.resize(index_count);
            LLStrider<LLVector3> position,normal;
            LLStrider<LLVector2> uv;
            LLStrider<U16> indices;
            const bool mapped=owned.buffer->getVertexStrider(position,0,vertex_count) &&
                owned.buffer->getNormalStrider(normal,0,vertex_count) &&
                owned.buffer->getTexCoord0Strider(uv,0,vertex_count) &&
                owned.buffer->getIndexStrider(indices,0,index_count);
            if(!mapped)
            {
                owned.buffer->unmapBuffer();
                check=firedodo_native::TreeCheck::Missing;
                break;
            }
            for(U32 vertex=0;vertex<vertex_count;++vertex)
            {
                auto& output=owned.vertices[vertex];
                output.position={{position[vertex].mV[0],position[vertex].mV[1],position[vertex].mV[2]}};
                output.normal={{normal[vertex].mV[0],normal[vertex].mV[1],normal[vertex].mV[2]}};
                output.uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
            }
            for(U32 index=0;index<index_count;++index) owned.indices[index]=indices[index];
            owned.buffer->unmapBuffer();
            storage.push_back(std::move(owned));
        }
    }
    catch(const std::exception&)
    {
        check=firedodo_native::TreeCheck::Limit;
    }

    auto& geometry_snapshot=nativeTreeGeometrySnapshot();
    auto& snapshot=nativeTreeSnapshot();
    static firedodo_native::Id epoch=0;
    const auto frame=static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount());
    if(check==firedodo_native::TreeCheck::Ready)
    {
        std::vector<firedodo_native::TreeDrawSource> sources;
        sources.reserve(storage.size());
        for(const auto& owned:storage)
        {
            firedodo_native::TreeDrawSource source;
            source.resource=static_cast<firedodo_native::Id>(
                reinterpret_cast<std::uintptr_t>(owned.buffer));
            source.revision=(static_cast<firedodo_native::Id>(owned.buffer->getTypeMask())<<32) ^
                (static_cast<firedodo_native::Id>(owned.buffer->getNumVerts())<<16) ^
                owned.buffer->getNumIndices();
            if(!source.revision) source.revision=1;
            source.vertices=owned.vertices.data(); source.vertexCount=owned.vertices.size();
            source.indices=owned.indices.data(); source.indexCount=owned.indices.size();
            std::array<float,16> gl_model;
            std::memcpy(gl_model.data(),owned.region->mRenderMatrix.mMatrix,sizeof(F32)*16);
            source.model=firedodo_native::treeMatrixFromOpenGL(gl_model);
            source.previousModel=source.model;
            sources.push_back(source);
        }
        firedodo_native::TreeIdentity identity;
        identity.frame=frame; identity.epoch=++epoch;
        identity.resource=static_cast<firedodo_native::Id>(reinterpret_cast<std::uintptr_t>(this));
        identity.revision=frame;
        try { check=geometry_snapshot.capture(identity,sources.data(),sources.size()); }
        catch(const std::exception&) { geometry_snapshot.clear(); check=firedodo_native::TreeCheck::Limit; }
    }
    else geometry_snapshot.clear();

    firedodo_native::SkyTextureCheck texture_check=firedodo_native::SkyTextureCheck::Missing;
    firedodo_native::SkyTextureSnapshot texture;
    firedodo_native::TreeMaterialState material;
    std::string texture_diagnostic="reason=geometry-not-ready";
    GLint binding=0,sampler=0;
    if(geometry_snapshot.ready() && shader && shader->mProgramObject)
    {
        GLint active=0,unit=-1,units=0;
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
        const GLint diffuse_location=glGetUniformLocation(shader->mProgramObject,"diffuseMap");
        if(diffuse_location>=0) glGetUniformiv(shader->mProgramObject,diffuse_location,&unit);
        if(unit>=0 && unit<units)
        {
            glActiveTexture(GL_TEXTURE0+unit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding);
            glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
            struct TextureApi
            {
                decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
            } api;
            try
            {
                texture_check=firedodo_native::captureSkyTexture2D(api,binding,sampler,
                    gGLManager.mHasAnisotropic,firedodo_native::SkyTextureRole::Environment,
                    static_cast<std::uint64_t>(binding),texture,&texture_diagnostic);
            }
            catch(const std::exception&)
            {
                texture_check=firedodo_native::SkyTextureCheck::Limit;
                texture_diagnostic="reason=capture-exception";
            }
            glActiveTexture(active);
        }
        else texture_diagnostic="reason=invalid-diffuse-unit";

        std::array<float,16> texture_gl{};
        const GLint texture_location=glGetUniformLocation(shader->mProgramObject,"texture_matrix0");
        const GLint alpha_location=glGetUniformLocation(shader->mProgramObject,"minimum_alpha");
        if(texture_location>=0 && alpha_location>=0)
        {
            glGetUniformfv(shader->mProgramObject,texture_location,texture_gl.data());
            glGetUniformfv(shader->mProgramObject,alpha_location,&material.alphaCutoff);
            material.textureMatrix=firedodo_native::treeMatrixFromOpenGL(texture_gl);
            if(glGetError()!=GL_NO_ERROR) material.alphaCutoff=-1.f;
        }
        else material.alphaCutoff=-1.f;

        if(texture_check==firedodo_native::SkyTextureCheck::Ready)
        {
            try { check=snapshot.capture(geometry_snapshot.identity(),material,texture,geometry_snapshot); }
            catch(const std::exception&) { snapshot.clear(); check=firedodo_native::TreeCheck::Limit; }
        }
        else
        {
            snapshot.clear();
            check=static_cast<firedodo_native::TreeCheck>(texture_check);
        }
    }
    else snapshot.clear();

    std::uint64_t hash=1469598103934665603ull;
    const auto hash_bytes=[&](const void* data,std::size_t count)
    {
        const auto* bytes=static_cast<const std::uint8_t*>(data);
        for(std::size_t index=0;index<count;++index)
            { hash^=bytes[index]; hash*=1099511628211ull; }
    };
    if(geometry_snapshot.ready())
    {
        hash_bytes(geometry_snapshot.vertices().data(),geometry_snapshot.vertices().size()*sizeof(geometry_snapshot.vertices()[0]));
        hash_bytes(geometry_snapshot.indices().data(),geometry_snapshot.indices().size()*sizeof(geometry_snapshot.indices()[0]));
    }
    std::uint64_t texture_hash=1469598103934665603ull;
    if(texture.validate()==firedodo_native::SkyTextureCheck::Ready)
        texture_hash=firedodo_native::skyTextureContentRevision(texture);
    LL_INFOS("Firedodo") << "NativeTreeCapture v2 complete=" << snapshot.ready()
        << " frame=" << frame << " check=" << static_cast<unsigned>(check)
        << " faces=" << geometry_snapshot.draws().size() << " vertices=" << geometry_snapshot.vertices().size()
        << " indices=" << geometry_snapshot.indices().size() << " hash=0x" << std::hex << hash
        << " textureHash=0x" << texture_hash << std::dec
        << " ownedGeometry=" << geometry_snapshot.ready()
        << " textureSnapshot=" << (texture_check==firedodo_native::SkyTextureCheck::Ready)
        << " textureCheck=" << static_cast<unsigned>(texture_check)
        << " texture=" << binding << " sampler=" << sampler
        << " alphaCutoff=" << material.alphaCutoff
        << " nativeSubmission=0 textureDiagnostic={" << texture_diagnostic << "}" << LL_ENDL;
#endif
}

void LLDrawPoolTree::endDeferredPass(S32 pass)
{
    LL_RECORD_BLOCK_TIME(FTM_RENDER_TREES);

    shader->unbind();
}

//============================================
// shadow implementation
//============================================
void LLDrawPoolTree::beginShadowPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED;

#if !LL_WINDOWS
    static LLCachedControl<F32> shadow_offset(gSavedSettings, "RenderDeferredTreeShadowOffset");
    static LLCachedControl<F32> shadow_bias(gSavedSettings, "RenderDeferredTreeShadowBias");
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
    if (!firedodoIsNativeD3D12ZeroGlModeActive() && !firedodoIsNativeD3D12UiPassScopeActive())
    {
        glPolygonOffset(shadow_offset(), shadow_bias());
    }
#endif

    LLEnvironment& environment = LLEnvironment::instance();

    gDeferredTreeShadowProgram.bind();
    gDeferredTreeShadowProgram.uniform1i(LLShaderMgr::SUN_UP_FACTOR, environment.getIsSunUp() ? 1 : 0);
    gDeferredTreeShadowProgram.setMinimumAlpha(0.5f);
}

void LLDrawPoolTree::renderShadow(S32 pass)
{
    renderDeferred(pass);
}

void LLDrawPoolTree::endShadowPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED;

#if !LL_WINDOWS
    // <FS:PP> Attempt to speed up things a little
    // glPolygonOffset(gSavedSettings.getF32("RenderDeferredSpotShadowOffset"),
    //                  gSavedSettings.getF32("RenderDeferredSpotShadowBias"));
    static LLCachedControl<F32> RenderDeferredSpotShadowOffset(gSavedSettings, "RenderDeferredSpotShadowOffset");
    static LLCachedControl<F32> RenderDeferredSpotShadowBias(gSavedSettings, "RenderDeferredSpotShadowBias");
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
    if (!firedodoIsNativeD3D12ZeroGlModeActive() && !firedodoIsNativeD3D12UiPassScopeActive())
    {
        glPolygonOffset(RenderDeferredSpotShadowOffset, RenderDeferredSpotShadowBias);
    }
    // </FS:PP>
#endif

    gDeferredTreeShadowProgram.unbind();
}

bool LLDrawPoolTree::verify() const
{
    return true;
}

LLViewerTexture *LLDrawPoolTree::getTexture()
{
    return mTexturep;
}

LLViewerTexture *LLDrawPoolTree::getDebugTexture()
{
    return mTexturep;
}


LLColor3 LLDrawPoolTree::getDebugColor() const
{
    return LLColor3(1.f, 0.f, 1.f);
}
