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

    renderAlpha(getVertexDataMask() | LLVertexBuffer::MAP_TEXTURE_INDEX | LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_TEXCOORD2, false, rigged, hudAlpha);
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
    }
}

void LLDrawPoolAlpha::renderAlpha(U32 mask, bool depth_only, bool rigged,
                                  const FiredodoHudAlphaInput* hudAlpha)
{
    FiredodoRenderBridge::getInstance().cancelLiveScenePrefetch();
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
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
}
