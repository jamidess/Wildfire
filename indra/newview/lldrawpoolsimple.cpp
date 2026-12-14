/**
 * @file lldrawpoolsimple.cpp
 * @brief LLDrawPoolSimple class implementation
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

#include "lldrawpoolsimple.h"

#include "llviewercamera.h"
#include "lldrawable.h"
#include "llface.h"
#include "llsky.h"
#include "pipeline.h"
#include "llspatialpartition.h"
#include "llviewershadermgr.h"
#include "llviewercontrol.h"
#include "llviewertexture.h"
#include "llvoavatar.h"
#include "llframetimer.h"
#include "llrender.h"
#include "gltfscenemanager.h"
#include "firedodo_native_grass.h"
#include "firedodo_native_simple.h"
#include "firedodo_native_world_object_registry.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_native_avatar_pool_diagnostic.h"
#include "firedodo_native_tree.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_gl_simple_texture_capture.h"
#include "firedodo_render_bridge.h"
#include "firedodo_gl_impostor_avatar_targets.h"
#include "firedodo_probe_environment_geometry_capture.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

extern bool gCubeSnapshot;

namespace
{
#if !LL_WINDOWS
struct FiredodoImpostorFullbrightTargetApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(::glDrawBuffers) glDrawBuffers=::glDrawBuffers;
    decltype(&::glGetError) glGetError=&::glGetError;
};
thread_local firedodo_native::ImpostorAvatarDrawBufferScope firedodoImpostorFullbrightTargets;

// Fullbright has a single fragment output. Keep every other source material
// plane out of GL's undefined unwritten-output routing, including post sweep1.
class FiredodoImpostorFullbrightTargetScope
{
    bool mRequested=false,mReady=true;
public:
    FiredodoImpostorFullbrightTargetScope(const FiredodoImpostorFullbrightTargetScope&)=delete;
    FiredodoImpostorFullbrightTargetScope& operator=(const FiredodoImpostorFullbrightTargetScope&)=delete;
    FiredodoImpostorFullbrightTargetScope()
    {
        mRequested=LLPipeline::sImpostorRender && LLPipeline::sRenderDeferred;
        if(!mRequested) return;
        gGL.flush(); FiredodoImpostorFullbrightTargetApi api;
        const bool recovered=!firedodoImpostorFullbrightTargets.active() ||
            firedodoImpostorFullbrightTargets.end(api);
        mReady=recovered && firedodoImpostorFullbrightTargets.begin(api);
        if(!mReady)
        {
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorFullbrightTargets BEGIN_FAIL "
                << firedodoImpostorFullbrightTargets.diagnostic() << LL_ENDL;
        }
    }
    ~FiredodoImpostorFullbrightTargetScope()
    {
        if(!mRequested || !firedodoImpostorFullbrightTargets.active()) return;
        gGL.flush(); FiredodoImpostorFullbrightTargetApi api;
        if(!firedodoImpostorFullbrightTargets.end(api))
        {
            // Keep the ticket for an explicit retry or source-target teardown.
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorFullbrightTargets END_FAIL "
                << firedodoImpostorFullbrightTargets.diagnostic() << LL_ENDL;
        }
    }
    bool ready() const { return mReady; }
};
#endif
}

void firedodo_native::discardImpostorFullbrightTargetScope()
{
#if !LL_WINDOWS
    firedodoImpostorFullbrightTargets.discardForDestroyedTargets();
#endif
}

static LLTrace::BlockTimerStatHandle FTM_RENDER_SIMPLE_DEFERRED("Deferred Simple");
static LLTrace::BlockTimerStatHandle FTM_RENDER_GRASS_DEFERRED("Deferred Grass");


void LLDrawPoolGlow::renderPostDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLGLSLShader* shader = &gDeferredEmissiveProgram;

    LLGLEnable blend(GL_BLEND);
    gGL.flush();
    /// Get rid of z-fighting with non-glow pass.
    LLGLEnable polyOffset(GL_POLYGON_OFFSET_FILL);
#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
    if (!firedodoIsNativeD3D12ZeroGlModeActive() && !firedodoIsNativeD3D12UiPassScopeActive())
    {
        glPolygonOffset(-1.0f, -1.0f);
    }
#endif
    gGL.setSceneBlendType(LLRender::BT_ADD);

    LLGLDepthTest depth(GL_TRUE, GL_FALSE);
    gGL.setColorMask(false, true);

    {
        //first pass -- static objects
        shader->bind();
        pushBatches(LLRenderPass::PASS_GLOW, true, true);

        // second pass -- rigged objects
        shader = shader->mRiggedVariant;
        shader->bind();
        pushRiggedBatches(LLRenderPass::PASS_GLOW_RIGGED, true, true);
    }

    gGL.setColorMask(true, false);
    gGL.setSceneBlendType(LLRender::BT_ALPHA);
}

LLDrawPoolSimple::LLDrawPoolSimple() :
    LLRenderPass(POOL_SIMPLE)
{
}

static LLTrace::BlockTimerStatHandle FTM_RENDER_ALPHA_MASK("Alpha Mask");

LLDrawPoolAlphaMask::LLDrawPoolAlphaMask() :
    LLRenderPass(POOL_ALPHA_MASK)
{
}

LLDrawPoolFullbrightAlphaMask::LLDrawPoolFullbrightAlphaMask() :
    LLRenderPass(POOL_FULLBRIGHT_ALPHA_MASK)
{
}

//===============================
//DEFERRED IMPLEMENTATION
//===============================

S32 LLDrawPoolSimple::getNumDeferredPasses()
{
    return 1;
}

#if !LL_WINDOWS
static void captureNativeTexturedMeshGeometry(LLRenderPass& pool,
    const std::vector<LLDrawInfo*>& draws,const firedodo_native::GrassFrameView& view,
    const std::vector<std::vector<U32>>& textureBindings,
    bool alphaMask,bool sourceCapture=false,std::size_t paletteSkips=0);

static void renderCapturedTexturedMesh(LLRenderPass& pool,LLGLSLShader& shader,bool alphaMask,
    bool sourceCapture=false)
{
    std::vector<LLDrawInfo*> draws;
    std::vector<std::vector<U32>> textureBindings;
    firedodo_native::GrassFrameView view;
    std::size_t paletteSkips=0,sourceReserved=0;
    std::size_t sourceBudget=0;
    bool sourceReady=true;
    if(sourceCapture)
    {
        const auto& sink=firedodo_native::probePbrViewerCapture();const auto* face=sink.current();
        sourceReady=face && face->payloadBytes<=sink.byteLimit();
        if(sourceReady)sourceBudget=sink.remainingPayloadBytes();
    }
    const auto reserveSource=[&](std::size_t bytes) {
        if(!sourceCapture)return true;
        if(!sourceReady || bytes>sourceBudget-sourceReserved){sourceReady=false;return false;}
        sourceReserved+=bytes;return true;
    };
    GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
    if(viewport[2]>0 && viewport[3]>0)
    {
        view.width=static_cast<std::uint32_t>(viewport[2]);
        view.height=static_cast<std::uint32_t>(viewport[3]);
    }
    const auto renderCaptured=[&](U32 type,bool rigged)
    {
        auto* begin=gPipeline.beginRenderMap(type);
        auto* end=gPipeline.endRenderMap(type);
        for(auto iterator=begin;iterator!=end;)
        {
            LLDrawInfo* draw=*iterator; LLCullResult::increment_iterator(iterator,end);
            if(!draw || !draw->mCount) continue; // pushBatch also skips empty draw ranges.
            if(!draw->mVertexBuffer)
            {
                if(sourceCapture)sourceReady=false;
                pool.pushBatch(*draw,true,true); // Preserve the original missing-buffer diagnostic.
                continue;
            }
            if(rigged && (!draw->mAvatar || !draw->mSkinInfo || !LLRenderPass::uploadMatrixPalette(*draw)))
            {
                ++paletteSkips;
                continue; // The original rigged pass also waits for a loaded palette.
            }
            bool drew=false;
            try
            {
            if(alphaMask) LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(draw->mAlphaMaskCutoff);
            const std::size_t bindingsCount=draw->mTextureList.size()>1?draw->mTextureList.size():1;
            if(sourceCapture && (draws.size()>=firedodo_native::GrassSnapshot::maxDraws ||
                bindingsCount>firedodo_native::GrassSnapshot::maxCaptureTextures ||
                !reserveSource(sizeof(firedodo_native::GrassDrawMatrices)+sizeof(LLDrawInfo*)+
                    sizeof(std::vector<U32>)+bindingsCount*sizeof(U32))))
            {
                sourceReady=false;pool.pushBatch(*draw,true,true);continue;
            }
            if(sourceCapture)
            {
                GLint cullMode=GL_BACK,frontFace=GL_CCW;
                glGetIntegerv(GL_CULL_FACE_MODE,&cullMode);glGetIntegerv(GL_FRONT_FACE,&frontFace);
                if(!glIsEnabled(GL_CULL_FACE) || cullMode!=GL_BACK || frontFace!=GL_CCW || glGetError()!=GL_NO_ERROR)
                {sourceReady=false;pool.pushBatch(*draw,true,true);continue;}
            }
            firedodo_native::GrassDrawMatrices capturedMatrices;
            bool matricesReady=false;
            LLRenderPass::applyModelMatrix(*draw); gGL.syncMatrices();
            const GLuint program=LLGLSLShader::sCurBoundShaderPtr->mProgramObject;
            const GLint clipLocation=glGetUniformLocation(program,
                rigged?"projection_matrix":"modelview_projection_matrix");
            const GLint modelViewLocation=glGetUniformLocation(program,"modelview_matrix");
            const GLint normalLocation=rigged?-1:glGetUniformLocation(program,"normal_matrix");
            if(clipLocation>=0 && modelViewLocation>=0 && (rigged || normalLocation>=0))
            {
                std::array<float,16> clip{},modelView{}; std::array<float,9> normal{};
                glGetUniformfv(program,clipLocation,clip.data());
                glGetUniformfv(program,modelViewLocation,modelView.data());
                auto& matrices=capturedMatrices;
                matrices.modelViewProjection=firedodo_native::treeClipFromOpenGL(clip);
                matrices.modelView=firedodo_native::treeMatrixFromOpenGL(modelView);
                if(rigged)
                {
                    static_assert(firedodo_native::SkinPalette::maxJoints==LL_MAX_JOINTS_PER_MESH_OBJECT,
                        "Native joint bound must match the object skinning shader");
                    const auto& palette=draw->mAvatar->updateSkinInfoMatrixPalette(draw->mSkinInfo);
                    const auto count=palette.mMatrixPalette.size();
                    if(count && count<=firedodo_native::SkinPalette::maxJoints && palette.mGLMp.size()==count*12)
                    {
                        if(!reserveSource(count*sizeof(std::array<float,12>)))
                        {pool.pushBatch(*draw,true,true);continue;}
                        matrices.skin.joints.resize(count);
                        for(std::size_t joint=0;joint<count;++joint)
                        {
                            std::array<float,12> glJoint{};
                            std::copy_n(palette.mGLMp.data()+joint*12,12,glJoint.begin());
                            matrices.skin.joints[joint]=firedodo_native::skinJointFromOpenGL(glJoint);
                        }
                        matricesReady=true;
                    }
                }
                else
                {
                    glGetUniformfv(program,normalLocation,normal.data());
                    matrices.normalTransform=firedodo_native::treeNormalFromOpenGL(normal);
                    matricesReady=true;
                }
            }
            drew=true;pool.pushBatch(*draw,true,true);
            draws.push_back(draw);
            if(matricesReady) view.matrices.push_back(std::move(capturedMatrices));
            // bindFast may select a default image while the requested texture
            // is still loading; a null texture selects the white GL texture.
            // Capture what this draw actually sampled before another batch binds.
            struct BindingApi
            {
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
            } bindingApi;
            std::vector<U32> bindings;
            firedodo_native::captureSimpleTextureBindings(bindingApi,
                draw->mTextureList.size()>1?draw->mTextureList.size():1,bindings);
            extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
            if(sourceCapture && !firedodoIsNativeD3D12ZeroGlModeActive())
            {
                GLint active=0;glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
                for(std::size_t unit=0;unit<bindings.size();++unit)
                {
                    glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
                    GLint sampler=0;glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
                    if(sampler)sourceReady=false;
                }
                glActiveTexture(static_cast<GLenum>(active));
                if(glGetError()!=GL_NO_ERROR)sourceReady=false;
            }
            else if(sourceCapture)
            {
                sourceReady=false;
            }
            textureBindings.push_back(std::move(bindings));
            }
            catch(...)
            {
                if(!sourceCapture)throw;
                sourceReady=false;
                if(!drew)pool.pushBatch(*draw,true,true);
            }
        }
    };
    shader.bind(); renderCaptured(alphaMask?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE,false);
    shader.bind(true); renderCaptured(alphaMask?LLRenderPass::PASS_ALPHA_MASK_RIGGED:LLRenderPass::PASS_SIMPLE_RIGGED,true);
    if(sourceCapture)
    {
        auto& sink=firedodo_native::probePbrViewerCapture();
        const auto mode=alphaMask?firedodo_native::TexturedMeshMode::AlphaMask:
            firedodo_native::TexturedMeshMode::OpaqueSimple;
        if(!sourceReady)
            sink.fail(firedodo_native::PbrMeshMode::Opaque,"local-simple-source-metadata-or-read-budget");
        else if(draws.empty())sink.emptySimple(mode,paletteSkips);
        else captureNativeTexturedMeshGeometry(pool,draws,view,textureBindings,alphaMask,true,paletteSkips);
        return;
    }
}
#endif

void LLDrawPoolSimple::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLGLDisable blend(GL_BLEND);
#if !LL_WINDOWS
    const bool sourceCapture=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
        firedodo_native::probePbrViewerCapture().active() && firedodo_native::probePbrViewerCapture().capturesSimple();
    if(sourceCapture)
    {
        renderCapturedTexturedMesh(*this,gDeferredDiffuseProgram,false,true);
        return;
    }
#endif
    gDeferredDiffuseProgram.bind();
    pushBatches(LLRenderPass::PASS_SIMPLE,true,true);
    gDeferredDiffuseProgram.bind(true);
    pushRiggedBatches(LLRenderPass::PASS_SIMPLE_RIGGED,true,true);
}

#if !LL_WINDOWS
static void captureNativeTexturedMeshGeometry(LLRenderPass& pool,const std::vector<LLDrawInfo*>& sourceDraws,
    const firedodo_native::GrassFrameView& sourceView,
    const std::vector<std::vector<U32>>& sourceBindings,
    bool alphaMask,bool sourceCapture,std::size_t paletteSkips)
{
    using namespace firedodo_native;
    const auto& draws=sourceDraws;
    const auto& textureBindings=sourceBindings;
    const auto& inputView=sourceView;
    struct OwnedDraw
    {
        SimpleTextureBatch geometry;
        GrassDrawSource source;
        std::size_t texture=0;
        std::size_t originalDraw=0;
    };
    GrassSnapshot snapshot;
    GrassFrameView view;view.width=inputView.width;view.height=inputView.height;view.clear=inputView.clear;
    auto check=inputView.valid(draws.size()) && textureBindings.size()==draws.size()?
        GrassCheck::Ready:GrassCheck::InvalidData;
    const char* stage="draw-matrices-or-bindings";
    std::size_t sourceDraw=0,defaultTextures=0;
    const std::size_t textureLimit=alphaMask?GrassSnapshot::maxTextures:
        SimpleTextureCaptureLimits::maxTextures;
    const std::uint64_t textureByteLimit=alphaMask?(std::numeric_limits<std::uint64_t>::max)():
        SimpleTextureCaptureLimits::maxTextureBytes;
    std::uint64_t capturedTextureBytes=0;
    std::size_t sourceBudget=0,sourceReserved=0;
    if(sourceCapture)
    {
        const auto& sink=probePbrViewerCapture();const auto* face=sink.current();
        if(!face || face->payloadBytes>sink.byteLimit())
            {check=GrassCheck::Limit;stage="source-payload-scope";}
        else sourceBudget=sink.remainingPayloadBytes();
    }
    const auto reserveSource=[&](std::size_t bytes) {
        if(!sourceCapture)return true;
        if(bytes>sourceBudget-sourceReserved)return false;
        sourceReserved+=bytes;return true;
    };
    SimpleNormalRepairStats normalRepairs;
    SimpleUVRecoveryStats uvRepairs;
    std::vector<OwnedDraw> owned;
    std::vector<SkyTextureSnapshot> textures;
    std::vector<GLuint> textureNames;
    ViewerWorldCaptureBucketCounter registryBuckets;
    std::size_t registryResolvedDraws=0,registryContentUpdates=0;
    const auto registryFrame=static_cast<Id>(LLFrameTimer::getFrameCount());
    const auto registryDomain=sourceCapture?
        (alphaMask?ViewerWorldDrawDomain::AlphaMaskProbeSource:ViewerWorldDrawDomain::SimpleProbeSource):
        (alphaMask?ViewerWorldDrawDomain::SimpleAlphaMask:ViewerWorldDrawDomain::SimpleOpaque);
    const auto toRegistryUuid=[](const LLUUID& id)
    {
        WorldObjectRegistryUuid bytes{};
        std::memcpy(bytes.data(),id.mData,bytes.size());
        return bytes;
    };
    try
    {
        for(std::size_t drawIndex=0;check==GrassCheck::Ready && drawIndex<draws.size();++drawIndex)
        {
            sourceDraw=drawIndex; stage="source-draw";
            const auto* draw=draws[drawIndex];
            if(!draw || !draw->mVertexBuffer || !draw->mCount || draw->mEnd<draw->mStart)
                { check=GrassCheck::Missing; break; }
            auto* buffer=draw->mVertexBuffer.get();
            const U32 first=draw->mStart,count=U32(draw->mEnd)-first+1;
            stage="buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               draw->mOffset>buffer->getNumIndices() || draw->mCount>buffer->getNumIndices()-draw->mOffset)
                { check=GrassCheck::InvalidData; break; }
            if(count>GrassSnapshot::maxVertices || draw->mCount>GrassSnapshot::maxIndices)
                { check=GrassCheck::Limit; break; }
            const bool indexed=draw->mTextureList.size()>1;
            if(sourceCapture)
            {
                // Budget the original ranges and texture splitting before
                // mapping/copying any source geometry or pose. GL draws have
                // already executed; failure rejects only this capture.
                // Non-indexed draws have one texture group (groupCount=1) and
                // copy each source vertex at most once; multi-texture draws
                // budget worst-case A,B,A triangle runs.
                const auto poseBytes=inputView.matrices[drawIndex].skin.joints.size()*sizeof(std::array<float,12>);
                constexpr std::size_t perGroupFixedBytes=
                    sizeof(OwnedDraw)+sizeof(GrassDraw)+sizeof(GrassDrawSource)+sizeof(GrassDrawMatrices);
                std::size_t drawReserveBytes=0;
                if(!simpleSourceDrawReserveBytes(indexed,static_cast<std::size_t>(count),
                    static_cast<std::size_t>(draw->mCount),perGroupFixedBytes,poseBytes,drawReserveBytes) ||
                    !reserveSource(drawReserveBytes))
                    {stage="source-geometry-read-budget";check=GrassCheck::Limit;break;}
            }
            std::vector<GrassVertex> vertices(count);
            std::vector<std::uint32_t> textureIndices(count),indices(draw->mCount);
            LLStrider<LLVector4a> position;
            LLStrider<LLVector3> normal;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> color;
            LLStrider<LLVector4a> weights;
            LLStrider<U16> element;
            const bool rigged=!inputView.matrices[drawIndex].skin.joints.empty();
            stage="vertex-and-index-map";
            const bool mapped=buffer->getVertexStrider(position,first,count) &&
                buffer->getNormalStrider(normal,first,count) && buffer->getTexCoord0Strider(uv,first,count) &&
                buffer->getColorStrider(color,first,count) &&
                (!rigged || buffer->getWeight4Strider(weights,first,count)) &&
                buffer->getIndexStrider(element,draw->mOffset,draw->mCount);
            if(!mapped) { buffer->unmapBuffer(); check=GrassCheck::Missing; break; }
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr();
                vertices[vertex].position={{p[0],p[1],p[2]}};
                vertices[vertex].normal={{normal[vertex].mV[0],normal[vertex].mV[1],normal[vertex].mV[2]}};
                vertices[vertex].uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                vertices[vertex].color={{color[vertex].mV[0],color[vertex].mV[1],
                    color[vertex].mV[2],color[vertex].mV[3]}};
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,vertices[vertex].weights.begin());
                // The fourth lane contains integer bits, not a float conversion.
                if(indexed) std::memcpy(&textureIndices[vertex],p+3,sizeof(std::uint32_t));
            }
            for(U32 index=0;index<draw->mCount;++index)
            {
                if(element[index]<first || element[index]>draw->mEnd)
                    { check=GrassCheck::InvalidData; break; }
                indices[index]=element[index]-first;
            }
            buffer->unmapBuffer();
            if(check!=GrassCheck::Ready) break;
            std::vector<SimpleTextureBatch> groups;
            stage="texture-index-split";
            check=splitSimpleTextureBatch(vertices,indices,textureIndices,
                indexed?draw->mTextureList.size():1,groups);
            if(check!=GrassCheck::Ready) break;
            const auto* primaryTexture=draw->mTexture.notNull()?draw->mTexture.get():
                ((indexed && !draw->mTextureList.empty())?draw->mTextureList[0].get():nullptr);
            const GLuint primaryTexName=!textureBindings[drawIndex].empty()?textureBindings[drawIndex][0]:0u;
            ViewerWorldDrawIdentityDescriptor drawBaseDesc{};
            drawBaseDesc.domain=registryDomain;
            drawBaseDesc.frame=registryFrame;
            if(draw->mFiredodoOwnerID.notNull()) drawBaseDesc.ownerUuid=toRegistryUuid(draw->mFiredodoOwnerID);
            else if(draw->mAvatar.notNull() && draw->mAvatar->getID().notNull())
                drawBaseDesc.ownerUuid=toRegistryUuid(draw->mAvatar->getID());
            if(draw->mSkinInfo.notNull())
                drawBaseDesc.ownerLifetimeCookie=reinterpret_cast<std::uintptr_t>(draw->mSkinInfo.get()) ^
                    reinterpret_cast<std::uintptr_t>(draw->mAvatar.get());
            else if(draw->mAvatar.notNull())
                drawBaseDesc.ownerLifetimeCookie=reinterpret_cast<std::uintptr_t>(draw->mAvatar.get());
            else drawBaseDesc.ownerLifetimeCookie=reinterpret_cast<std::uintptr_t>(&pool);
            drawBaseDesc.exclusiveOwnerCookie=false;
            drawBaseDesc.skinHash=draw->mSkinInfo.notNull()?static_cast<std::uint64_t>(draw->mSkinInfo->mHash):0ull;
            drawBaseDesc.faceMask=draw->mFiredodoFaceMask!=0?static_cast<std::uint64_t>(draw->mFiredodoFaceMask):
                ((static_cast<std::uint64_t>(draw->mShaderMask)<<16) |
                 (static_cast<std::uint64_t>(draw->mBump)<<8) |
                 (static_cast<std::uint64_t>(draw->mShiny)<<2) |
                 (draw->mFullbright?2ull:0ull) | (draw->mHasGlow?1ull:0ull));
            if(draw->mMaterialID.notNull()) drawBaseDesc.materialUuid=toRegistryUuid(draw->mMaterialID);
            if(primaryTexture && primaryTexture->getID().notNull())
                drawBaseDesc.textureUuid=toRegistryUuid(primaryTexture->getID());
            drawBaseDesc.textureResourceId=(primaryTexture && primaryTexture->getNativeCopyTextureResource())?
                primaryTexture->getNativeCopyTextureResource():static_cast<std::uint64_t>(primaryTexName);
            drawBaseDesc.bufferLifetimeCookie=reinterpret_cast<std::uintptr_t>(buffer);
            drawBaseDesc.viewerMetadataCookie=(static_cast<std::uint64_t>(buffer->getTypeMask())<<32) ^
                (static_cast<std::uint64_t>(buffer->getNumVerts())<<16) ^
                static_cast<std::uint64_t>(buffer->getNumIndices());
            drawBaseDesc.bucketDrawOrdinal=registryBuckets.nextOrdinal(drawBaseDesc);
            for(std::size_t groupIndex=0;groupIndex<groups.size();++groupIndex)
            {
                auto& group=groups[groupIndex];
                stage="invalid-uv-recovery";
                GrassCaptureDiagnostic firstInvalidUV;
                bool hasInvalidUV=false;
                for(std::size_t vertex=0;vertex<group.vertices.size() && !hasInvalidUV;++vertex)
                {
                    for(std::size_t component=0;component<group.vertices[vertex].uv.size();++component)
                        if(!std::isfinite(group.vertices[vertex].uv[component]))
                        {
                            firstInvalidUV={drawIndex,vertex,component,"uv",group.vertices[vertex].uv[component]};
                            hasInvalidUV=true;
                            break;
                        }
                }
                SimpleUVRecoveryStats repairedUV;
                GrassCaptureDiagnostic uvDiagnostic;
                check=recoverSimpleInvalidUVs(group.vertices,group.indices,repairedUV,&uvDiagnostic);
                if(check!=GrassCheck::Ready)
                {
                    LL_WARNS("Firedodo") << (alphaMask?"NativeAlphaMaskUVRecovery ":"NativeSimpleUVRecovery ")
                        << "sourceDraw=" << drawIndex << " element=" << uvDiagnostic.element
                        << " attribute=" << uvDiagnostic.attribute << " component=" << uvDiagnostic.component
                        << " value=" << uvDiagnostic.value << " skinned=" << rigged << LL_ENDL;
                    break;
                }
                uvRepairs.repairedVertices+=repairedUV.repairedVertices;
                uvRepairs.repairedComponents+=repairedUV.repairedComponents;
                uvRepairs.neighborComponents+=repairedUV.neighborComponents;
                uvRepairs.zeroFallbackComponents+=repairedUV.zeroFallbackComponents;
                if(repairedUV.repairedComponents)
                {
                    const auto& first=group.vertices[firstInvalidUV.element];
                    LL_INFOS("Firedodo") << (alphaMask?"NativeAlphaMaskUVRecovery PASS ":"NativeSimpleUVRecovery PASS ")
                        << "sourceDraw=" << drawIndex << " textureGroup=" << groupIndex
                        << " textureIndex=" << group.textureIndex
                        << " sourceStart=" << draw->mStart << " sourceEnd=" << draw->mEnd
                        << " sourceOffset=" << draw->mOffset << " sourceCount=" << draw->mCount
                        << " bufferId=" << reinterpret_cast<std::uintptr_t>(buffer)
                        << " element=" << firstInvalidUV.element << " component=" << firstInvalidUV.component
                        << " sourceValue=" << firstInvalidUV.value
                        << " recoveredValue=" << first.uv[firstInvalidUV.component]
                        << " position=" << first.position[0] << ',' << first.position[1] << ',' << first.position[2]
                        << " skinned=" << rigged
                        << " repairedVertices=" << repairedUV.repairedVertices
                        << " repairedComponents=" << repairedUV.repairedComponents
                        << " neighborComponents=" << repairedUV.neighborComponents
                        << " zeroFallbackComponents=" << repairedUV.zeroFallbackComponents
                        << " policy=original-finite-incident-edge-mean-or-zero undefinedUVParity=0" << LL_ENDL;
                }
                stage="normal-reconstruction";
                SimpleNormalRepairStats repaired;
                check=repairSimpleNormals(group.vertices,group.indices,repaired);
                if(check!=GrassCheck::Ready) break;
                normalRepairs.repaired+=repaired.repaired;
                normalRepairs.fallback+=repaired.fallback;
                stage="effective-texture-binding";
                auto* texture=indexed?draw->mTextureList[group.textureIndex].get():draw->mTexture.get();
                const auto unit=indexed?group.textureIndex:0u;
                if(unit>=textureBindings[drawIndex].size()) { check=GrassCheck::Missing; break; }
                const GLuint name=textureBindings[drawIndex][unit];
                if(!name) { check=GrassCheck::Missing; break; }
                if(!texture || !texture->getTexName()) ++defaultTextures;
                std::size_t textureIndex=0;
                for(;textureIndex<textureNames.size();++textureIndex) if(textureNames[textureIndex]==name) break;
                if(textureIndex==textures.size())
                {
                    if(textures.size()>=textureLimit)
                        { stage="unique-texture-limit"; check=GrassCheck::Limit; break; }
                    struct Api
                    {
                        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                    } api;
                    SkyTextureSnapshot captured; std::string diagnostics;
                    stage="texture-readback";
                    auto* cache=sourceCapture?probePbrViewerCapture().textureCache():nullptr;
                    std::uint64_t newlyReadBytes=0;
                    const auto textureCheck=captureCachedSkyTexture2D(cache,api,name,0,gGLManager.mHasAnisotropic,
                            SkyTextureRole::Environment,name,captured,&diagnostics,nullptr,
                            textureByteLimit-capturedTextureBytes,
                            sourceCapture?static_cast<std::uint64_t>(sourceBudget-sourceReserved):SkyTextureSnapshot::maxBytes,
                            &newlyReadBytes);
                    if(textureCheck!=SkyTextureCheck::Ready)
                    {
                        LL_WARNS("Firedodo") << (alphaMask?"NativeAlphaMaskTextureCapture ":"NativeSimpleTextureCapture ") << "sourceDraw=" << drawIndex
                            << " unit=" << unit << " texture=" << name
                            << " check=" << static_cast<unsigned>(textureCheck)
                            << " " << diagnostics << LL_ENDL;
                        check=textureCheck==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported;
                        break;
                    }
                    const auto fullTextureBytes=skyTextureMipBytes(captured);
                    if(fullTextureBytes>textureByteLimit-capturedTextureBytes ||
                        newlyReadBytes>(std::numeric_limits<std::size_t>::max)() ||
                        !reserveSource(static_cast<std::size_t>(newlyReadBytes)))
                        {check=GrassCheck::Limit;break;}
                    capturedTextureBytes+=fullTextureBytes;
                    if(cache)cache->markCharged(name);
                    textureNames.push_back(name); textures.push_back(std::move(captured));
                }
                OwnedDraw output; output.geometry=std::move(group); output.texture=textureIndex;
                output.originalDraw=drawIndex;
                output.source.skinned=rigged;
                if(alphaMask) output.source.alphaCutoff=draw->mAlphaMaskCutoff;




                if(draw->mModelMatrix)
                {
                    std::array<float,16> gl{}; std::memcpy(gl.data(),draw->mModelMatrix->mMatrix,sizeof(gl));
                    output.source.model=treeMatrixFromOpenGL(gl);
                }
                if(draw->mTextureMatrix && !indexed)
                {
                    std::array<float,16> gl{}; std::memcpy(gl.data(),draw->mTextureMatrix->mMatrix,sizeof(gl));
                    output.source.textureMatrix=treeMatrixFromOpenGL(gl);
                }
                stage="world-object-registry";
                auto groupDesc=drawBaseDesc;
                groupDesc.groupOrdinal=static_cast<std::uint32_t>(groupIndex);
                groupDesc.textureUnitIndex=static_cast<std::uint32_t>(unit);
                if(validWorldObjectRegistryUuid(groupDesc.ownerUuid) || groups.size()==1)
                {
                    groupDesc.textureUuid=(texture && texture->getID().notNull())?
                        toRegistryUuid(texture->getID()):WorldObjectRegistryUuid{};
                    groupDesc.textureResourceId=(texture && texture->getNativeCopyTextureResource())?
                        texture->getNativeCopyTextureResource():static_cast<std::uint64_t>(name);
                }
                WorldObjectRegistryMutationReceipt registryReceipt{};
                if(!FiredodoRenderBridge::getInstance().resolveNativeWorldDrawGeometry(
                    groupDesc,
                    output.geometry.vertices,output.geometry.indices,
                    output.source.model,output.source.textureMatrix,
                    &inputView.matrices[drawIndex].skin.joints,
                    output.source.alphaCutoff,rigged,





                    output.source.resource,output.source.revision,&registryReceipt))
                {
                    check=GrassCheck::InvalidData; break;
                }
                ++registryResolvedDraws;
                if(registryReceipt.geometryBufferUpdated) ++registryContentUpdates;
                owned.push_back(std::move(output)); view.matrices.push_back(inputView.matrices[drawIndex]);
                if(owned.size()>GrassSnapshot::maxDraws) { check=GrassCheck::Limit; break; }
            }
        }
        if(check==GrassCheck::Ready)
        {
            stage="owned-snapshot";
            std::vector<GrassDrawSource> sources;
            for(auto& draw:owned)
            {
                draw.source.vertices=draw.geometry.vertices.data(); draw.source.vertexCount=draw.geometry.vertices.size();
                draw.source.indices=draw.geometry.indices.data(); draw.source.indexCount=draw.geometry.indices.size();
                draw.source.texture=&textures[draw.texture]; sources.push_back(draw.source);
            }
            static Id epoch=0;
            const auto frame=static_cast<Id>(LLFrameTimer::getFrameCount());
            GrassCaptureDiagnostic diagnostics;
            const auto captureEpoch=++epoch;
            check=snapshot.capture({frame,captureEpoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(&pool)),frame},
                sources.data(),sources.size(),&diagnostics,textureLimit,textureByteLimit);
            if(check==GrassCheck::InvalidData)
            {
                LL_WARNS("Firedodo") << (alphaMask?"NativeAlphaMaskDataCapture ":"NativeSimpleDataCapture ") << "sourceDraw="
                    << (diagnostics.sourceDraw<owned.size()?owned[diagnostics.sourceDraw].originalDraw:0)
                    << " nativeDraw=" << diagnostics.sourceDraw << " element=" << diagnostics.element
                    << " attribute=" << diagnostics.attribute << " component=" << diagnostics.component
                    << " value=" << diagnostics.value << LL_ENDL;
                if(diagnostics.sourceDraw<owned.size() &&
                   diagnostics.element<owned[diagnostics.sourceDraw].geometry.vertices.size())
                {
                    const auto& vertex=owned[diagnostics.sourceDraw].geometry.vertices[diagnostics.element];
                    LL_WARNS("Firedodo") << (alphaMask?"NativeAlphaMaskDataVertex ":"NativeSimpleDataVertex ") << "weights=" << vertex.weights[0]
                        << ',' << vertex.weights[1] << ',' << vertex.weights[2] << ',' << vertex.weights[3]
                        << " jointCount=" << view.matrices[diagnostics.sourceDraw].skin.joints.size()
                        << " skinned=" << owned[diagnostics.sourceDraw].source.skinned << LL_ENDL;
                }
            }
        }
    }
    catch(const std::exception&) { snapshot.clear(); check=GrassCheck::Limit; }
    if(sourceCapture)
    {
        auto& sink=probePbrViewerCapture();
        const auto mode=alphaMask?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple;
        const auto capturedDraws=snapshot.draws().size();
        const auto rigged=static_cast<std::size_t>(std::count_if(snapshot.draws().begin(),snapshot.draws().end(),
            [](const GrassDraw& draw){return draw.skinned;}));
        const bool captured=check==GrassCheck::Ready && sink.captureSimple(mode,std::move(snapshot),std::move(view),
            capturedDraws,capturedDraws-rigged,rigged,paletteSkips);
        if(!captured)sink.fail(PbrMeshMode::Opaque,stage,draws.size(),capturedDraws);
        LL_INFOS("Firedodo") << "NativeBoundedSimpleSourceCapture " << (captured?"CAPTURED":"FAIL")
            << " alphaMask=" << alphaMask << " check=" << static_cast<unsigned>(check) << " stage=" << stage
            << " sourceDraws=" << draws.size() << " capturedDraws=" << capturedDraws
            << " riggedDraws=" << rigged << " riggedUnloadedPaletteSkips=" << paletteSkips
            << " reservedSourceBytes=" << sourceReserved << " sourceReadBudget=" << sourceBudget
            << " fullSceneComplete=0 nativeSubmission=0 sourceImageImports=0 probeImageImports=0" << LL_ENDL;
        return;
    }
}
#endif

static LLTrace::BlockTimerStatHandle FTM_RENDER_ALPHA_MASK_DEFERRED("Deferred Alpha Mask");


void LLDrawPoolAlphaMask::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_ALPHA_MASK_DEFERRED);
    LLGLDisable blend(GL_BLEND);
#if !LL_WINDOWS
    const bool sourceCapture=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
        firedodo_native::probePbrViewerCapture().active() && firedodo_native::probePbrViewerCapture().capturesSimple();
    if(sourceCapture)
    {
        renderCapturedTexturedMesh(*this,gDeferredDiffuseAlphaMaskProgram,true,true);
        return;
    }
#endif
    gDeferredDiffuseAlphaMaskProgram.bind();
    pushMaskBatches(LLRenderPass::PASS_ALPHA_MASK,true,true);
    gDeferredDiffuseAlphaMaskProgram.bind(true);
    pushRiggedMaskBatches(LLRenderPass::PASS_ALPHA_MASK_RIGGED,true,true);
}

// grass drawpool
LLDrawPoolGrass::LLDrawPoolGrass() :
 LLRenderPass(POOL_GRASS)
{

}

void LLDrawPoolGrass::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
#if !LL_WINDOWS
    firedodo_probe_environment_capture::Grass localSourceGrass(this);
#endif
    {
        gDeferredNonIndexedDiffuseAlphaMaskProgram.bind();
        gDeferredNonIndexedDiffuseAlphaMaskProgram.setMinimumAlpha(0.5f);
        auto* begin=gPipeline.beginRenderMap(LLRenderPass::PASS_GRASS);
        auto* end=gPipeline.endRenderMap(LLRenderPass::PASS_GRASS);
        for(auto iterator=begin;iterator!=end;)
        {
            LLDrawInfo* draw=*iterator;
            LLCullResult::increment_iterator(iterator,end);
            if(draw) pushBatch(*draw,true);
        }
    }
}


// Fullbright drawpool
LLDrawPoolFullbright::LLDrawPoolFullbright() :
    LLRenderPass(POOL_FULLBRIGHT)
{
}

void LLDrawPoolFullbright::renderPostDeferred(S32 pass)
{
    renderPostDeferred(pass, nullptr);
}

void LLDrawPoolFullbright::renderPostDeferred(S32 pass,
    [[maybe_unused]] const FiredodoMorphFullbrightPreviewInputs* preview)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_FULLBRIGHT);

    LLGLSLShader* shader = nullptr;
    if (LLPipeline::sRenderingHUDs)
    {
        shader = &gHUDFullbrightProgram;
    }
    else
    {
        shader = &gDeferredFullbrightProgram;
    }

    gGL.setSceneBlendType(LLRender::BT_ALPHA);
#if !LL_WINDOWS
    FiredodoImpostorFullbrightTargetScope sourceTargets;
    if(!sourceTargets.ready()) return;

    // render static
    shader->bind();
    pushBatches(LLRenderPass::PASS_FULLBRIGHT, true, true);

    if (!LLPipeline::sRenderingHUDs)
    {
        // render rigged
        shader->bind(true);
        pushRiggedBatches(LLRenderPass::PASS_FULLBRIGHT_RIGGED, true, true);
    }
#else
    shader->bind();
    auto* proof = preview ? preview->proof : nullptr;
    if (preview && preview->owns && preview->ready)
    {
        if (proof) ++proof->ownedReads;
        for (LLDrawInfo* draw : preview->fullbright)
        {
            if (proof) ++proof->ownedBatchCalls;
            pushBatch(*draw, true, true);
        }
    }
    else
    {
        if (proof) ++proof->legacyReads;
        pushBatches(LLRenderPass::PASS_FULLBRIGHT, true, true);
    }
    if (!LLPipeline::sRenderingHUDs)
    {
        shader->bind(true);
        pushRiggedBatches(LLRenderPass::PASS_FULLBRIGHT_RIGGED, true, true);
    }
#endif
}

void LLDrawPoolFullbrightAlphaMask::renderPostDeferred(S32 pass)
{
    renderPostDeferred(pass, nullptr);
}

void LLDrawPoolFullbrightAlphaMask::renderPostDeferred(S32 pass,
    [[maybe_unused]] const FiredodoMorphFullbrightPreviewInputs* preview)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_FULLBRIGHT);

    // render unrigged unlit GLTF
    LL::GLTFSceneManager::instance().render(true, false, true);
    LL::GLTFSceneManager::instance().render(true, true, true);

    LLGLSLShader* shader = nullptr;
    if (LLPipeline::sRenderingHUDs)
    {
        shader = &gHUDFullbrightAlphaMaskProgram;
    }
    else
    {
        shader = &gDeferredFullbrightAlphaMaskProgram;
    }

    LLGLDisable blend(GL_BLEND);
#if !LL_WINDOWS
    FiredodoImpostorFullbrightTargetScope sourceTargets;
    if(!sourceTargets.ready()) return;

    // render static
    shader->bind();
    pushMaskBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK, true, true);

    if (!LLPipeline::sRenderingHUDs)
    {
        // render rigged
        shader->bind(true);
        pushRiggedMaskBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED, true, true);
    }
#else
    shader->bind();
    auto* proof = preview ? preview->maskProof : nullptr;
    if (preview && preview->ownsMask && preview->maskReady)
    {
        if (proof) ++proof->ownedReads;
        for (LLDrawInfo* draw : preview->fullbrightMask)
        {
            if (proof) ++proof->ownedBatchCalls;
            pushMaskBatch(*draw, true, true);
        }
    }
    else
    {
        if (proof) ++proof->legacyReads;
        pushMaskBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK, true, true);
    }
    if (!LLPipeline::sRenderingHUDs)
    {
        shader->bind(true);
        auto* riggedProof = preview ? preview->riggedMaskProof : nullptr;
        if (preview && preview->ownsRiggedMask && preview->riggedMaskReady)
        {
            if (riggedProof) ++riggedProof->route.ownedReads;
            const LLVOAvatar* lastAvatar = nullptr;
            U64 lastMeshId = 0;
            bool skipLastSkin = false;
            for (LLDrawInfo* draw : preview->fullbrightRiggedMask)
            {
                llassert(draw);
                const bool ready = pushRiggedMaskBatch(*draw, true, true, lastAvatar, lastMeshId, skipLastSkin);
                if (riggedProof) riggedProof->notePalette(*draw, ready, true);
            }
        }
        else
        {
            if (riggedProof) ++riggedProof->route.legacyReads;
            pushRiggedMaskBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED, true, true, riggedProof);
        }
    }
#endif
}
