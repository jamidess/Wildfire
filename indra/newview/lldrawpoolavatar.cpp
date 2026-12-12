/**
 * @file lldrawpoolavatar.cpp
 * @brief LLDrawPoolAvatar class implementation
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

#include "lldrawpoolavatar.h"
#include "llskinningutil.h"
#include "llrender.h"

#include "llvoavatar.h"
#include "m3math.h"
#include "llmatrix4a.h"

#include "llagent.h" //for gAgent.needsRenderAvatar()
#include "lldrawable.h"
#include "lldrawpoolbump.h"
#include "llface.h"
#include "llmeshrepository.h"
#include "llsky.h"
#include "llviewercamera.h"
#include "llviewerregion.h"
#include "noise.h"
#include "pipeline.h"
#include "llviewershadermgr.h"
#include "llvovolume.h"
#include "llvolume.h"
#include "llappviewer.h"
#include "llrendersphere.h"
#include "llviewerpartsim.h"
#include "llviewercontrol.h" // for gSavedSettings
#include "llviewertexturelist.h"
#include "firedodo_render_bridge.h"
#include "firedodo_avatar_capture.h"
#include "firedodo_avatar_alpha_capture.h"
#include "firedodo_gl_impostor_avatar_targets.h"
#include "firedodo_gl_impostor_contact_depth.h"
#include "firedodo_impostor_viewer_capture.h"
#include "firedodo_avatar_cloth_inputs.h"
#include "llframetimer.h"

// <FS:Zi> Add avatar hitbox debug
#include "llviewercontrol.h"
// (See *NOTE: in renderAvatars why this forward declatation is commented out)
// void drawBoxOutline(const LLVector3& pos,const LLVector3& size); // llspatialpartition.cpp
// </FS:Zi>
#include "llnetmap.h"


static U32 sShaderLevel = 0;

LLGLSLShader* LLDrawPoolAvatar::sVertexProgram = NULL;
bool    LLDrawPoolAvatar::sSkipOpaque = false;
bool    LLDrawPoolAvatar::sSkipTransparent = false;
S32     LLDrawPoolAvatar::sShadowPass = -1;
S32 LLDrawPoolAvatar::sDiffuseChannel = 0;
F32 LLDrawPoolAvatar::sMinimumAlpha = 0.2f;

static bool is_deferred_render = false;
static bool is_post_deferred_render = false;

namespace
{
#if !LL_WINDOWS
struct FiredodoImpostorAvatarTargetApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(::glDrawBuffers) glDrawBuffers=::glDrawBuffers;
    decltype(&::glGetError) glGetError=&::glGetError;
};
thread_local firedodo_native::ImpostorAvatarDrawBufferScope firedodoImpostorAvatarTargetScope;
thread_local bool firedodoImpostorAvatarTargetsRequested=false;
thread_local bool firedodoImpostorAvatarTargetsReady=false;
struct FiredodoImpostorContactDepthApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetError) glGetError=&::glGetError;
    decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
    decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
    decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
    decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
    decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
    decltype(&::glBindTexture) glBindTexture=&::glBindTexture;
    decltype(::glGetNamedFramebufferAttachmentParameteriv) glGetNamedFramebufferAttachmentParameteriv=::glGetNamedFramebufferAttachmentParameteriv;
    decltype(::glCheckNamedFramebufferStatus) glCheckNamedFramebufferStatus=::glCheckNamedFramebufferStatus;
    decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
    decltype(::glCreateTextures) glCreateTextures=::glCreateTextures;
    decltype(::glTextureStorage2D) glTextureStorage2D=::glTextureStorage2D;
    decltype(::glTextureParameteri) glTextureParameteri=::glTextureParameteri;
    decltype(::glCopyImageSubData) glCopyImageSubData=::glCopyImageSubData;
    decltype(&::glDeleteTextures) glDeleteTextures=&::glDeleteTextures;
};
thread_local firedodo_native::ImpostorContactDepthScope firedodoImpostorContactDepthScope;
thread_local bool firedodoImpostorContactDepthRequested=false;
thread_local bool firedodoImpostorContactDepthReady=false;
#endif
thread_local bool firedodoImpostorContactDepthFailed=false;
thread_local bool firedodoImpostorContactDepthEligible=false;
}

void firedodo_native::beginImpostorContactDepthGeneration(bool eligible) noexcept
{
    firedodoImpostorContactDepthFailed=false;
    firedodoImpostorContactDepthEligible=eligible;
}

bool firedodo_native::impostorContactDepthGenerationFailed() noexcept
{
    return firedodoImpostorContactDepthFailed;
}

bool firedodo_native::currentImpostorContactDepthProof(ImpostorContactDepthProof& output) noexcept
{
#if !LL_WINDOWS
    output=firedodoImpostorContactDepthEligible?firedodoImpostorContactDepthScope.proof():ImpostorContactDepthProof{};
    return output.valid();
#else
    output={};
    return false;
#endif
}

void firedodo_native::discardImpostorAvatarTargetScope()
{
    firedodo_native::discardImpostorFullbrightTargetScope();
    firedodo_native::discardImpostorAlphaTargetScope();
#if !LL_WINDOWS
    FiredodoImpostorContactDepthApi contactApi;
    if(!firedodoImpostorContactDepthScope.release(contactApi))
        LL_WARNS("Firedodo") << "#Firedodo# ImpostorContactDepth RELEASE_FAIL "
            << firedodoImpostorContactDepthScope.diagnostic() << LL_ENDL;
    firedodoImpostorContactDepthRequested=false;
    firedodoImpostorContactDepthReady=false;
#endif
    firedodoImpostorContactDepthFailed=false;
    firedodoImpostorContactDepthEligible=false;
#if !LL_WINDOWS
    firedodoImpostorAvatarTargetScope.discardForDestroyedTargets();
    firedodoImpostorAvatarTargetsRequested=false;
    firedodoImpostorAvatarTargetsReady=false;
#endif
}

extern bool gUseGLPick;

F32 CLOTHING_GRAVITY_EFFECT = 0.7f;
F32 CLOTHING_ACCEL_FORCE_FACTOR = 0.2f;

// Format for gAGPVertices
// vertex format for bumpmapping:
//  vertices   12
//  pad         4
//  normals    12
//  pad         4
//  texcoords0  8
//  texcoords1  8
// total       48
//
// for no bumpmapping
//  vertices       12
//  texcoords   8
//  normals    12
// total       32
//

S32 AVATAR_OFFSET_POS = 0;
S32 AVATAR_OFFSET_NORMAL = 16;
S32 AVATAR_OFFSET_TEX0 = 32;
S32 AVATAR_OFFSET_TEX1 = 40;
S32 AVATAR_VERTEX_BYTES = 48;

bool gAvatarEmbossBumpMap = false;
static bool sRenderingSkinned = false;
S32 normal_channel = -1;
S32 specular_channel = -1;
S32 impostor_emissive_channel = -1;
S32 cube_channel = -1;

LLDrawPoolAvatar::LLDrawPoolAvatar(U32 type) :
    LLFacePool(type)
{
}

LLDrawPoolAvatar::~LLDrawPoolAvatar()
{
    if (!isDead())
    {
        LL_WARNS() << "Destroying avatar drawpool that still contains faces" << LL_ENDL;
    }
}

// virtual
bool LLDrawPoolAvatar::isDead()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (!LLFacePool::isDead())
    {
        return false;
    }

    return true;
}

S32 LLDrawPoolAvatar::getShaderLevel() const
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    return (S32) LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_AVATAR);
}

void LLDrawPoolAvatar::prerender()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    mShaderLevel = LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_AVATAR);

    sShaderLevel = mShaderLevel;
}

LLMatrix4& LLDrawPoolAvatar::getModelView()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    static LLMatrix4 ret;

    ret.initRows(LLVector4(gGLModelView+0),
                 LLVector4(gGLModelView+4),
                 LLVector4(gGLModelView+8),
                 LLVector4(gGLModelView+12));

    return ret;
}

//-----------------------------------------------------------------------------
// render()
//-----------------------------------------------------------------------------



void LLDrawPoolAvatar::beginDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    sSkipTransparent = true;
    is_deferred_render = true;

    if (LLPipeline::sImpostorRender)
    { //impostor pass does not have impostor rendering
        ++pass;
    }

#if !LL_WINDOWS
    if(pass==1) firedodoBeginAvatarCapture(getType()==POOL_AVATAR);
#endif

    switch (pass)
    {
    case 0:
        beginDeferredImpostor();
#if !LL_WINDOWS
        if(getType()==POOL_AVATAR && !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender)
            FiredodoRenderBridge::getInstance().nativeImpostorMainCaptureContext();
#endif
        break;
    case 1:
        beginDeferredRigid();
        break;
    case 2:
        beginDeferredSkinned();
        break;
    }
#if !LL_WINDOWS
    if(LLPipeline::sImpostorRender && getType()==POOL_AVATAR)
    {
        using Pass=firedodo_native::ImpostorGenerationCapturePass;
        if(pass>=1 && pass<=3)
            firedodoImpostorViewerPhaseBegin(pass==1?Pass::DeferredRigid:(pass==2?Pass::DeferredBody:Pass::DeferredNoop));
        else firedodoImpostorViewerUnsupported(1,"unexpected-deferred-avatar-pass");
    }
#endif
}

void LLDrawPoolAvatar::endDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    sSkipTransparent = false;
    is_deferred_render = false;

    if (LLPipeline::sImpostorRender)
    {
        ++pass;
    }

#if !LL_WINDOWS
    if(pass==0 && getType()==POOL_AVATAR && !LLPipeline::sImpostorRender && !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender)
        FiredodoRenderBridge::getInstance().finishNativeImpostorMainCapture();
    if(pass==2) firedodoEndAvatarCapture(getType()==POOL_AVATAR);
    if(LLPipeline::sImpostorRender && getType()==POOL_AVATAR) firedodoImpostorViewerPhaseEnd();
#endif

    switch (pass)
    {
    case 0:
        endDeferredImpostor();
        break;
    case 1:
        endDeferredRigid();
        break;
    case 2:
        endDeferredSkinned();
        break;
    }
}

void LLDrawPoolAvatar::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    render(pass);
}

S32 LLDrawPoolAvatar::getNumPostDeferredPasses()
{
    return 1;
}

void LLDrawPoolAvatar::beginPostDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

#if !LL_WINDOWS
    const bool witnessedEmptyPost=LLPipeline::sImpostorRender && LLPipeline::sRenderDeferred;
    firedodoImpostorAvatarTargetsRequested=witnessedEmptyPost;
    firedodoImpostorAvatarTargetsReady=!firedodoImpostorAvatarTargetsRequested;
    if(firedodoImpostorAvatarTargetsRequested)
    {
        // alphaF writes one color. Keep the generated specular/normal planes
        // out of its draw-buffer routing instead of relying on unwritten FS
        // outputs. This also applies to the repeated alpha-depth invocation.
        gGL.flush(); FiredodoImpostorAvatarTargetApi targetApi;
        // A previous end failure retains its ticket. Retry against the current
        // framebuffer before capturing a new one; end refuses cross-FBO writes.
        const bool recovered=!firedodoImpostorAvatarTargetScope.active() ||
            firedodoImpostorAvatarTargetScope.end(targetApi);
        if(!recovered)
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorAvatarTargets RECOVERY_FAIL "
                << firedodoImpostorAvatarTargetScope.diagnostic() << LL_ENDL;
        else
        {
            firedodoImpostorAvatarTargetsReady=firedodoImpostorAvatarTargetScope.begin(targetApi);
            if(!firedodoImpostorAvatarTargetsReady)
                LL_WARNS("Firedodo") << "#Firedodo# ImpostorAvatarTargets BEGIN_FAIL "
                    << firedodoImpostorAvatarTargetScope.diagnostic() << LL_ENDL;
        }
    }
#endif

    sSkipOpaque = true;
    sShaderLevel = mShaderLevel;
    sVertexProgram = &gDeferredAvatarAlphaProgram;
    sRenderingSkinned = true;

    gPipeline.bindDeferredShader(*sVertexProgram);
#if !LL_WINDOWS
    if(LLPipeline::sImpostorRender && firedodoImpostorContactDepthEligible && !witnessedEmptyPost)
    {
        // Capture observes linked uniforms before the first eye draw. Make
        // inv_proj/projection_matrix reflect this atlas camera immediately.
        gGL.flush(); gGL.syncMatrices();
    }

    // The custom SSCS projection belongs to this avatar atlas. World depth
    // from bindDeferredShader is unrelated; copy the actual atlas D24 into a
    // distinct immutable input before EACH color/depth post invocation.
    firedodoImpostorContactDepthRequested=!witnessedEmptyPost && firedodoImpostorContactDepthEligible &&
        LLPipeline::sImpostorRender && LLPipeline::sRenderDeferred &&
        LLPipeline::RenderRTXContactShadows && sVertexProgram->mDefines.find("HAS_SUN_SHADOW")!=sVertexProgram->mDefines.end();
    firedodoImpostorContactDepthReady=!firedodoImpostorContactDepthRequested;
    if(firedodoImpostorContactDepthRequested)
    {
        gGL.flush(); FiredodoImpostorContactDepthApi contactApi;
        const bool recovered=!firedodoImpostorContactDepthScope.active() || firedodoImpostorContactDepthScope.end(contactApi);
        if(recovered)
            firedodoImpostorContactDepthReady=firedodoImpostorContactDepthScope.begin(contactApi,
                sVertexProgram->mProgramObject,LLFrameTimer::getFrameCount(),LLPipeline::sImpostorRenderAlphaDepthPass?1:0);
        if(!firedodoImpostorContactDepthReady)
        {
            firedodoImpostorContactDepthFailed=true;
            firedodoImpostorViewerUnsupported(1,"impostor-contact-depth-snapshot-unavailable");
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorContactDepth BEGIN_FAIL "
                << firedodoImpostorContactDepthScope.diagnostic() << LL_ENDL;
        }
    }
#endif

    sVertexProgram->setMinimumAlpha(LLDrawPoolAvatar::sMinimumAlpha);

    sDiffuseChannel = sVertexProgram->enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
#if !LL_WINDOWS
    firedodoBeginAvatarAlphaCapture(getType()==POOL_AVATAR);
    if(LLPipeline::sImpostorRender && getType()==POOL_AVATAR)
    {
        using Pass=firedodo_native::ImpostorGenerationCapturePass;
        firedodoImpostorViewerPhaseBegin(LLPipeline::sImpostorRenderAlphaDepthPass?Pass::Post1:Pass::Post0,
            firedodoImpostorAvatarTargetsReady,witnessedEmptyPost);
    }
#endif
}

void LLDrawPoolAvatar::endPostDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;
#if !LL_WINDOWS
    firedodoEndAvatarAlphaCapture(getType()==POOL_AVATAR);
    if(LLPipeline::sImpostorRender && getType()==POOL_AVATAR) firedodoImpostorViewerPhaseEnd();
    if(firedodoImpostorContactDepthRequested && firedodoImpostorContactDepthScope.active())
    {
        gGL.flush(); FiredodoImpostorContactDepthApi contactApi;
        if(!firedodoImpostorContactDepthScope.end(contactApi))
        {
            firedodoImpostorContactDepthFailed=true;
            firedodoImpostorViewerUnsupported(1,"impostor-contact-depth-restore-failed");
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorContactDepth END_FAIL "
                << firedodoImpostorContactDepthScope.diagnostic() << LL_ENDL;
        }
    }
    firedodoImpostorContactDepthRequested=false;
    firedodoImpostorContactDepthReady=false;
    if(firedodoImpostorAvatarTargetsRequested && firedodoImpostorAvatarTargetScope.active())
    {
        gGL.flush(); FiredodoImpostorAvatarTargetApi targetApi;
        if(!firedodoImpostorAvatarTargetScope.end(targetApi))
        {
            firedodoImpostorViewerUnsupported(1,"post-target-routing-restore-failed");
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorAvatarTargets END_FAIL "
                << firedodoImpostorAvatarTargetScope.diagnostic() << LL_ENDL;
        }
    }
    firedodoImpostorAvatarTargetsRequested=false;
    firedodoImpostorAvatarTargetsReady=false;
#endif
    // if we're in software-blending, remember to set the fence _after_ we draw so we wait till this rendering is done
    sRenderingSkinned = false;
    sSkipOpaque = false;

    gPipeline.unbindDeferredShader(*sVertexProgram);
    sDiffuseChannel = 0;
    sShaderLevel = mShaderLevel;
}

void LLDrawPoolAvatar::renderPostDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

#if !LL_WINDOWS
    // A failed correction must not draw into undefined extra MRT outputs.
    // Main-view rendering never enters this generation-only gate.
    if(firedodoImpostorAvatarTargetsRequested && !firedodoImpostorAvatarTargetsReady)
    {
        firedodoImpostorViewerUnsupported(1,"post-target-routing-skipped-source");
        return;
    }
    if(firedodoImpostorContactDepthRequested && !firedodoImpostorContactDepthReady)
    {
        firedodoImpostorViewerUnsupported(1,"impostor-contact-depth-skipped-source");
        return;
    }
#endif

    // Deferred generation already owns rigid eyes and masked transparent
    // body families in all material MRTs. render(0) below would dispatch the
    // rigid eyes AGAIN under the skinned avatar-alpha program, whose retained
    // palette does not represent their rigid transform. Those RGB/D24 writes
    // can create a detached footprint with clear specular/normal, which the
    // final coverage mask then makes opaque. Keep both observed post phases,
    // with no avatar draws; other pools and ordinary main alpha are unchanged.
    if (LLPipeline::sImpostorRender && LLPipeline::sRenderDeferred)
    {
        return;
    }

    is_post_deferred_render = true;
    if (LLPipeline::sImpostorRender)
    { //HACK for impostors so actual pass ends up being proper pass
        render(0);
    }
    else
    {
        render(2);
    }
    is_post_deferred_render = false;
}


S32 LLDrawPoolAvatar::getNumShadowPasses()
{
    // avatars opaque, avatar alpha, avatar alpha mask, alpha attachments, alpha mask attachments, opaque attachments...
    return NUM_SHADOW_PASSES;
}

void LLDrawPoolAvatar::beginShadowPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (pass == SHADOW_PASS_AVATAR_OPAQUE)
    {
        sVertexProgram = &gDeferredAvatarShadowProgram;

        if ((sShaderLevel > 0))  // for hardware blending
        {
            sRenderingSkinned = true;
            sVertexProgram->bind();
        }

        gGL.diffuseColor4f(1, 1, 1, 1);
    }
    else if (pass == SHADOW_PASS_AVATAR_ALPHA_BLEND)
    {
        sVertexProgram = &gDeferredAvatarAlphaShadowProgram;

        // bind diffuse tex so we can reference the alpha channel...
        S32 loc = sVertexProgram->getUniformLocation(LLViewerShaderMgr::DIFFUSE_MAP);
        sDiffuseChannel = 0;
        if (loc != -1)
        {
            sDiffuseChannel = sVertexProgram->enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
        }

        if ((sShaderLevel > 0))  // for hardware blending
        {
            sRenderingSkinned = true;
            sVertexProgram->bind();
        }

        gGL.diffuseColor4f(1, 1, 1, 1);
    }
    else if (pass == SHADOW_PASS_AVATAR_ALPHA_MASK)
    {
        sVertexProgram = &gDeferredAvatarAlphaMaskShadowProgram;

        // bind diffuse tex so we can reference the alpha channel...
        S32 loc = sVertexProgram->getUniformLocation(LLViewerShaderMgr::DIFFUSE_MAP);
        sDiffuseChannel = 0;
        if (loc != -1)
        {
            sDiffuseChannel = sVertexProgram->enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
        }

        if ((sShaderLevel > 0))  // for hardware blending
        {
            sRenderingSkinned = true;
            sVertexProgram->bind();
        }

        gGL.diffuseColor4f(1, 1, 1, 1);
    }
}

void LLDrawPoolAvatar::endShadowPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (sShaderLevel > 0)
    {
        sVertexProgram->unbind();
    }
    sVertexProgram = NULL;
    sRenderingSkinned = false;
    LLDrawPoolAvatar::sShadowPass = -1;
}

void LLDrawPoolAvatar::renderShadow(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (mDrawFace.empty())
    {
        return;
    }

    const LLFace *facep = mDrawFace[0];
    if (!facep->getDrawable())
    {
        return;
    }
    LLVOAvatar *avatarp = (LLVOAvatar *)facep->getDrawable()->getVObj().get();

    if (avatarp->isDead() || avatarp->isUIAvatar() || avatarp->mDrawable.isNull())
    {
        return;
    }

    static LLCachedControl<bool> friends_only(gSavedSettings, "RenderAvatarFriendsOnly", false);
    if (friends_only()
        && !avatarp->isControlAvatar()
        && !avatarp->isSelf()
        && !avatarp->isBuddy())
    {
        return;
    }

    LLVOAvatar::AvatarOverallAppearance oa = avatarp->getOverallAppearance();
    bool impostor = !LLPipeline::sImpostorRender && avatarp->isImpostor();
    // no shadows if the shadows are causing this avatar to breach the limit.
    if (avatarp->isTooSlow() || impostor || (oa == LLVOAvatar::AOA_INVISIBLE))
    {
        // No shadows for impostored (including jellydolled) or invisible avs.
        return;
    }

    LLDrawPoolAvatar::sShadowPass = pass;

    if (pass == SHADOW_PASS_AVATAR_OPAQUE)
    {
        LLDrawPoolAvatar::sSkipTransparent = true;
        avatarp->renderSkinned();
        LLDrawPoolAvatar::sSkipTransparent = false;
    }
    else if (pass == SHADOW_PASS_AVATAR_ALPHA_BLEND)
    {
        LLDrawPoolAvatar::sSkipOpaque = true;
        avatarp->renderSkinned();
        LLDrawPoolAvatar::sSkipOpaque = false;
    }
    else if (pass == SHADOW_PASS_AVATAR_ALPHA_MASK)
    {
        LLDrawPoolAvatar::sSkipOpaque = true;
        avatarp->renderSkinned();
        LLDrawPoolAvatar::sSkipOpaque = false;
    }
}

S32 LLDrawPoolAvatar::getNumPasses()
{
    return 3;
}


S32 LLDrawPoolAvatar::getNumDeferredPasses()
{
    return 3;
}


void LLDrawPoolAvatar::render(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;
    if (LLPipeline::sImpostorRender)
    {
        renderAvatars(NULL, ++pass);
        return;
    }

    renderAvatars(NULL, pass); // render all avatars
}

void LLDrawPoolAvatar::beginRenderPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;
    //reset vertex buffer mappings
    LLVertexBuffer::unbind();

    if (LLPipeline::sImpostorRender)
    { //impostor render does not have impostors or rigid rendering
        ++pass;
    }

    switch (pass)
    {
    case 0:
        beginImpostor();
        break;
    case 1:
        beginRigid();
        break;
    case 2:
        beginSkinned();
        break;
    }

    if (pass == 0)
    { //make sure no stale colors are left over from a previous render
        gGL.diffuseColor4f(1,1,1,1);
    }
}

void LLDrawPoolAvatar::endRenderPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (LLPipeline::sImpostorRender)
    {
        ++pass;
    }

    switch (pass)
    {
    case 0:
        endImpostor();
        break;
    case 1:
        endRigid();
        break;
    case 2:
        endSkinned();
        break;
    }
}

void LLDrawPoolAvatar::beginImpostor()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (!LLPipeline::sReflectionRender)
    {
        LLVOAvatar::sNumVisibleAvatars = 0;
    }

        gImpostorProgram.bind();
        gImpostorProgram.setMinimumAlpha(0.01f);

    gPipeline.enableLightsFullbright();
    sDiffuseChannel = 0;
}

void LLDrawPoolAvatar::endImpostor()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

        gImpostorProgram.unbind();
    gPipeline.enableLightsDynamic();
}

void LLDrawPoolAvatar::beginRigid()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (gPipeline.shadersLoaded())
    {
        sVertexProgram = &gObjectAlphaMaskNoColorProgram;

        if (sVertexProgram != NULL)
        {   //eyeballs render with the specular shader
            sVertexProgram->bind();
            sVertexProgram->setMinimumAlpha(LLDrawPoolAvatar::sMinimumAlpha);
        }
    }
    else
    {
        sVertexProgram = NULL;
    }
}

void LLDrawPoolAvatar::endRigid()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    sShaderLevel = mShaderLevel;
    if (sVertexProgram != NULL)
    {
        sVertexProgram->unbind();
    }
}

void LLDrawPoolAvatar::beginDeferredImpostor()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (!LLPipeline::sReflectionRender)
    {
        LLVOAvatar::sNumVisibleAvatars = 0;
    }

    sVertexProgram = &gDeferredImpostorProgram;
    specular_channel = sVertexProgram->enableTexture(LLViewerShaderMgr::SPECULAR_MAP);
    normal_channel = sVertexProgram->enableTexture(LLViewerShaderMgr::NORMAL_MAP);
    impostor_emissive_channel = sVertexProgram->enableTexture(LLViewerShaderMgr::EMISSIVE_MAP);
    sDiffuseChannel = sVertexProgram->enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    sVertexProgram->bind();
    sVertexProgram->setMinimumAlpha(0.01f);
    sVertexProgram->uniform1f(LLStaticHashedString("impostor_pbr_materials"),0.f);
}

void LLDrawPoolAvatar::endDeferredImpostor()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    sShaderLevel = mShaderLevel;
    sVertexProgram->disableTexture(LLViewerShaderMgr::NORMAL_MAP);
    sVertexProgram->disableTexture(LLViewerShaderMgr::EMISSIVE_MAP);
    sVertexProgram->disableTexture(LLViewerShaderMgr::SPECULAR_MAP);
    sVertexProgram->disableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    gPipeline.unbindDeferredShader(*sVertexProgram);
   sVertexProgram = NULL;
   sDiffuseChannel = 0;
}

void LLDrawPoolAvatar::beginDeferredRigid()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    sVertexProgram = &gDeferredNonIndexedDiffuseAlphaMaskNoColorProgram;
    sDiffuseChannel = sVertexProgram->enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    sVertexProgram->bind();
    sVertexProgram->setMinimumAlpha(LLDrawPoolAvatar::sMinimumAlpha);
}

void LLDrawPoolAvatar::endDeferredRigid()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    sShaderLevel = mShaderLevel;
    sVertexProgram->disableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    sVertexProgram->unbind();
    gGL.getTexUnit(0)->activate();
}


void LLDrawPoolAvatar::beginSkinned()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    // Used for preview only, like LLVisualParamHint
    // Uses deprecated logic!!!
    if (!gAvatarProgram.isComplete())
    {
        llassert(false); // Avatar shader shouldn't have failed if deferred shader loaded
        sVertexProgram = nullptr;
        LLGLSLShader::unbind();
        return;
    }

    sVertexProgram = &gAvatarProgram;

    sRenderingSkinned = true;

    sVertexProgram->bind();
    sVertexProgram->setMinimumAlpha(LLDrawPoolAvatar::sMinimumAlpha);
    sDiffuseChannel = sVertexProgram->enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
}

void LLDrawPoolAvatar::endSkinned()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (sVertexProgram == nullptr)
    {
        return;
    }

    // if we're in software-blending, remember to set the fence _after_ we draw so we wait till this rendering is done
    sRenderingSkinned = false;
    sVertexProgram->disableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    sVertexProgram->disableTexture(LLViewerShaderMgr::BUMP_MAP);
    gGL.getTexUnit(0)->activate();
    sVertexProgram->unbind();
    sShaderLevel = mShaderLevel;

    gGL.getTexUnit(0)->activate();
}

void LLDrawPoolAvatar::beginDeferredSkinned()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    sShaderLevel = mShaderLevel;
    sVertexProgram = &gDeferredAvatarProgram;
    sRenderingSkinned = true;

    sVertexProgram->bind();
    sVertexProgram->setMinimumAlpha(LLDrawPoolAvatar::sMinimumAlpha);
    sDiffuseChannel = sVertexProgram->enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    gGL.getTexUnit(0)->activate();
}

void LLDrawPoolAvatar::endDeferredSkinned()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    // if we're in software-blending, remember to set the fence _after_ we draw so we wait till this rendering is done
    sRenderingSkinned = false;
    sVertexProgram->unbind();

    sVertexProgram->disableTexture(LLViewerShaderMgr::DIFFUSE_MAP);

    sShaderLevel = mShaderLevel;

    gGL.getTexUnit(0)->activate();
}

void LLDrawPoolAvatar::renderAvatars(LLVOAvatar* single_avatar, S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR; //LL_RECORD_BLOCK_TIME(FTM_RENDER_CHARACTERS);

    if (pass == -1)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("pass -1"); // <FS:Beq/> Tracy markup
        for (S32 i = 1; i < getNumPasses(); i++)
        { //skip impostor pass
            prerender();
            beginRenderPass(i);
            renderAvatars(single_avatar, i);
            endRenderPass(i);
        }

        return;
    }


    if (mDrawFace.empty() && !single_avatar)
    {
        return;
    }

    LLVOAvatar *avatarp { nullptr };

    if (single_avatar)
    {
        avatarp = single_avatar;
    }
    else
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("Find avatarp"); // <FS:Beq/> Tracy markup
        const LLFace *facep = mDrawFace[0];
        if (!facep || !facep->getDrawable()) // <FS:Beq/> trap possible null dereference
        {
            return;
        }
        avatarp = (LLVOAvatar *)facep->getDrawable()->getVObj().get();
    }

    if (!avatarp || avatarp->isDead() || avatarp->mDrawable.isNull()) // <FS:Beq/> trap possible null dereference
    {
        return;
    }

    // <FS:Zi> Add avatar hitbox debug
    static LLCachedControl<bool> render_hitbox(gSavedSettings, "DebugRenderHitboxes", false);
    if (render_hitbox && pass == 2 && !avatarp->isControlAvatar())
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("render_hitbox");

        // load the debug output shader
        LLGLSLShader* current_shader_program = LLGLSLShader::sCurBoundShaderPtr;
        gDebugProgram.bind();

        // set up drawing mode and remove any textures used
        LLGLEnable blend(GL_BLEND);
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

        LLColor4 avatar_color = LLNetMap::getAvatarColor(avatarp->getID());
        gGL.diffuseColor4f(avatar_color.mV[VRED], avatar_color.mV[VGREEN], avatar_color.mV[VBLUE], avatar_color.mV[VALPHA]);
        gGL.setLineWidth(2.0f);

        const LLQuaternion& rot = avatarp->getRotationRegion();
        const LLVector3& pos = avatarp->getPositionAgent();
        const LLVector3& size = avatarp->getScale();

        // drawBoxOutline partly copied from llspatialpartition.cpp below

        // set up and rotate hitbox to avatar orientation, half the avatar scale in either direction
        LLVector3 v1 = size.scaledVec(LLVector3( 0.5f, 0.5f, 0.5f)) * rot;
        LLVector3 v2 = size.scaledVec(LLVector3(-0.5f, 0.5f, 0.5f)) * rot;
        LLVector3 v3 = size.scaledVec(LLVector3(-0.5f,-0.5f, 0.5f)) * rot;
        LLVector3 v4 = size.scaledVec(LLVector3( 0.5f,-0.5f, 0.5f)) * rot;

        // render the box
        gGL.begin(LLRender::LINES);

        //top
        gGL.vertex3fv((pos + v1).mV);
        gGL.vertex3fv((pos + v2).mV);
        gGL.vertex3fv((pos + v2).mV);
        gGL.vertex3fv((pos + v3).mV);
        gGL.vertex3fv((pos + v3).mV);
        gGL.vertex3fv((pos + v4).mV);
        gGL.vertex3fv((pos + v4).mV);
        gGL.vertex3fv((pos + v1).mV);

        //bottom
        gGL.vertex3fv((pos - v1).mV);
        gGL.vertex3fv((pos - v2).mV);
        gGL.vertex3fv((pos - v2).mV);
        gGL.vertex3fv((pos - v3).mV);
        gGL.vertex3fv((pos - v3).mV);
        gGL.vertex3fv((pos - v4).mV);
        gGL.vertex3fv((pos - v4).mV);
        gGL.vertex3fv((pos - v1).mV);

        //right
        gGL.vertex3fv((pos + v1).mV);
        gGL.vertex3fv((pos - v3).mV);

        gGL.vertex3fv((pos + v4).mV);
        gGL.vertex3fv((pos - v2).mV);

        //left
        gGL.vertex3fv((pos + v2).mV);
        gGL.vertex3fv((pos - v4).mV);

        gGL.vertex3fv((pos + v3).mV);
        gGL.vertex3fv((pos - v1).mV);

        gGL.end();

        // unload debug shader
        gDebugProgram.unbind();
        if (current_shader_program)
        {
            current_shader_program->bind();
        }
    }
    // </FS:Zi>
// <FS:Beq> rendertime Tracy annotations
{
    LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("check fully_loaded");
// </FS:Beq>
    if (!single_avatar && !LLPipeline::sImpostorRender && !avatarp->isFullyLoaded() )
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("avatar not loaded"); // <FS:Beq/> Tracy markup
        if (pass==0 && (!gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_PARTICLES) || LLViewerPartSim::getMaxPartCount() <= 0))
        {
            // debug code to draw a sphere in place of avatar
            gGL.getTexUnit(0)->bind(LLViewerFetchedTexture::sWhiteImagep);
            gGL.setColorMask(true, true);
            LLVector3 pos = avatarp->getPositionAgent();
            gGL.color4f(1.0f, 1.0f, 1.0f, 0.7f);

            gGL.pushMatrix();
            gGL.translatef((F32)(pos.mV[VX]),
                           (F32)(pos.mV[VY]),
                            (F32)(pos.mV[VZ]));
             gGL.scalef(0.15f, 0.15f, 0.3f);

             gSphere.renderGGL();

             gGL.popMatrix();
             gGL.setColorMask(true, false);
        }
        // don't render please
        return;
    }
}// <FS:Beq/> rendertime Tracy annotations

    static LLCachedControl<bool> friends_only(gSavedSettings, "RenderAvatarFriendsOnly", false);
    if (!single_avatar
        && friends_only()
        && !avatarp->isUIAvatar()
        && !avatarp->isControlAvatar()
        && !avatarp->isSelf()
        && !avatarp->isBuddy())
    {
        return;
    }

    const bool nativeSelfImpostor=FiredodoRenderBridge::getInstance().
        nativeImpostorSelfSceneOverride(avatarp->getID(),avatarp);
    bool impostor = !LLPipeline::sImpostorRender && (avatarp->isImpostor() || nativeSelfImpostor) && !single_avatar;

// <FS:Beq> rendertime Tracy annotations
{
    LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("check appearance");
// </FS:Beq>
    if (( /*avatarp->isInMuteList() // <FS:Ansariel> Partially undo MAINT-5700: Draw imposter for muted avatars
          ||*/ impostor
          || (LLVOAvatar::AOA_NORMAL != avatarp->getOverallAppearance() && !avatarp->needsImpostorUpdate()) ) && pass != 0)
//        || (LLVOAvatar::AV_DO_NOT_RENDER == avatarp->getVisualMuteSettings() && !avatarp->needsImpostorUpdate()) ) && pass != 0)
    { //don't draw anything but the impostor for impostored avatars
        if(getType()==POOL_AVATAR && !single_avatar && avatarp->isImpostor())
        {
            auto& bridge=FiredodoRenderBridge::getInstance();
            if(is_post_deferred_render && pass==2)
                bridge.observeNativeImpostorWorldAvatarRoute(avatarp->getID(),avatarp,2,true);
            else if(is_deferred_render && (pass==1 || pass==2))
                bridge.observeNativeImpostorWorldAvatarRoute(avatarp->getID(),avatarp,pass==1?0u:1u,true);
        }
        return;
    }
}// <FS:Beq/> rendertime Tracy annotations

    if (pass == 0 && !impostor && LLPipeline::sUnderWaterRender)
    { //don't draw foot shadows under water
        return;
    }

    LLVOAvatar *attached_av = avatarp->getAttachedAvatar();
    if (attached_av && (LLVOAvatar::AOA_NORMAL != attached_av->getOverallAppearance() || !gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_AVATAR)))
    {
        // Animesh attachment of a jellydolled or invisible parent - don't show
        return;
    }

    if (pass == 0)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("pass 0"); // <FS:Beq/> Tracy markup
        if (!LLPipeline::sReflectionRender)
        {
            LLVOAvatar::sNumVisibleAvatars++;
        }

//      if (impostor || (LLVOAvatar::AV_DO_NOT_RENDER == avatarp->getVisualMuteSettings() && !avatarp->needsImpostorUpdate()))
        if (impostor || (LLVOAvatar::AOA_NORMAL != avatarp->getOverallAppearance() && !avatarp->needsImpostorUpdate()))
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("render impostor"); // <FS:Beq/> Tracy markup
            if (LLPipeline::sRenderDeferred && !LLPipeline::sReflectionRender && avatarp->mImpostor.isComplete())
            {
                // <FS:Ansariel> FIRE-9179: Crash fix
                //if (normal_channel > -1)
                U32 num_tex = avatarp->mImpostor.getNumTextures();
                sVertexProgram->uniform1f(LLStaticHashedString("impostor_pbr_materials"),num_tex==4?1.f:0.f);
                if(impostor_emissive_channel>=0 && num_tex==4)
                    avatarp->mImpostor.bindTexture(3,impostor_emissive_channel);
                if (normal_channel > -1 && num_tex >= 3)
                // </FS:Ansariel>
                {
                    avatarp->mImpostor.bindTexture(2, normal_channel);
                }
                // <FS:Ansariel> FIRE-9179: Crash fix
                //if (specular_channel > -1)
                if (specular_channel > -1 && num_tex >= 2)
                // </FS:Ansariel>
                {
                    avatarp->mImpostor.bindTexture(1, specular_channel);
                }
            }
            avatarp->renderImpostor(avatarp->getMutedAVColor(), sDiffuseChannel);
        }
        return;
    }

    if (pass == 1)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("render rigid meshes (eyeballs)"); // <FS:Beq/> Tracy markup
        // render rigid meshes (eyeballs) first
        avatarp->renderRigid();
        return;
    }

    if (LLPipeline::RenderAvatarCloth ||
        (LLPipeline::sImpostorRender && FiredodoRenderBridge::getInstance().
            nativeImpostorSelfSceneSourceActive(avatarp->getID(),avatarp)))
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("shader level > CLOTH"); // <FS:Beq/> Tracy markup
        const auto cloth=firedodoBuildAvatarClothInputs(avatarp->mWindVec,avatarp->mRipplePhase,
            LLPipeline::RenderAvatarCloth,CLOTHING_GRAVITY_EFFECT);
        sVertexProgram->uniform4fv(LLViewerShaderMgr::AVATAR_WIND,1,cloth.wind.data());
        sVertexProgram->uniform4fv(LLViewerShaderMgr::AVATAR_SINWAVE,1,cloth.sine.data());
        sVertexProgram->uniform4fv(LLViewerShaderMgr::AVATAR_GRAVITY,1,cloth.gravity.data());
    }

    if( !single_avatar || (avatarp == single_avatar) )
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_AVATAR("renderSkinned"); // <FS:Beq/> Tracy markup

        avatarp->renderSkinned();
    }
}

static LLTrace::BlockTimerStatHandle FTM_RIGGED_VBO("Rigged VBO");

//-----------------------------------------------------------------------------
// getDebugTexture()
//-----------------------------------------------------------------------------
LLViewerTexture *LLDrawPoolAvatar::getDebugTexture()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (mReferences.empty())
    {
        return NULL;
    }
    LLFace *face = mReferences[0];
    if (!face->getDrawable())
    {
        return NULL;
    }
    const LLViewerObject *objectp = face->getDrawable()->getVObj();

    // Avatar should always have at least 1 (maybe 3?) TE's.
    return objectp->getTEImage(0);
}


LLColor3 LLDrawPoolAvatar::getDebugColor() const
{
    return LLColor3(0.f, 1.f, 0.f);
}


