/**
 * @file lldrawpoolwater.cpp
 * @brief LLDrawPoolWater class implementation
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
#include "llfeaturemanager.h"
#include "lldrawpoolwater.h"

#include "llviewercontrol.h"
#include "lldir.h"
#include "llerror.h"
#include "m3math.h"
#include "llrender.h"

#include "llagent.h"        // for gAgent for getRegion for getWaterHeight
#include "llcubemap.h"
#include "lldrawable.h"
#include "llface.h"
#include "llsky.h"
#include "llviewertexturelist.h"
#include "llviewerregion.h"
#include "llvowater.h"
#include "llworld.h"
#include "pipeline.h"
#include "llviewershadermgr.h"
#include "llenvironment.h"
#include "llsettingssky.h"
#include "llsettingswater.h"
#include "llframetimer.h"
#include "firedodo_native_water.h"
#include "firedodo_native_water_lighting.h"
#include "firedodo_native_water_compare.h"
#include "firedodo_water_quad_request.h"
#include "firedodo_gl_water_probe_capture.h"
#include "firedodo_gl_water_lighting_capture.h"
#include "firedodo_native_tree.h"
#include "firedodo_render_bridge.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_gl_alpha_readback.h"
#include "firedodo_gl_water_scene_sampling.h"
#include "firedodo_gl_water_underwater_capture.h"
#include "firedodo_gl_water_normal_binding.h"
#include "firedodo_gl_water_term_replay.h"
#include "firedodo_water_reflection_probe_schedule.h"
#include "firedodo_gl_shader_depth_readback.h"
#include "firedodo_native_reflection_probe_viewer_capture.h"
#include "firedodo_gl_reflection_probe_water_capture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <limits>
#include <vector>

bool LLDrawPoolWater::sSkipScreenCopy = false;
bool LLDrawPoolWater::sNeedsReflectionUpdate = true;
bool LLDrawPoolWater::sNeedsDistortionUpdate = true;
F32 LLDrawPoolWater::sWaterFogEnd = 0.f;

extern bool gCubeSnapshot;

LLDrawPoolWater::LLDrawPoolWater() : LLFacePool(POOL_WATER)
{
    // <FS:Zi> Render speedup for water parameters
    gSavedSettings.getControl("RenderWaterMipNormal")->getCommitSignal()->connect(boost::bind(&LLDrawPoolWater::onRenderWaterMipNormalChanged, this));
    onRenderWaterMipNormalChanged();
    // </FS:Zi>
}

LLDrawPoolWater::~LLDrawPoolWater()
{
}

void LLDrawPoolWater::setTransparentTextures(const LLUUID& transparentTextureId, const LLUUID& nextTransparentTextureId)
{
    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();
    mWaterImagep[0] = LLViewerTextureManager::getFetchedTexture(!transparentTextureId.isNull() ? transparentTextureId : pwater->GetDefaultTransparentTextureAssetId());
    mWaterImagep[1] = LLViewerTextureManager::getFetchedTexture(!nextTransparentTextureId.isNull() ? nextTransparentTextureId : (!transparentTextureId.isNull() ? transparentTextureId : pwater->GetDefaultTransparentTextureAssetId()));
    mWaterImagep[0]->addTextureStats(1024.f*1024.f);
    mWaterImagep[1]->addTextureStats(1024.f*1024.f);
}

void LLDrawPoolWater::setOpaqueTexture(const LLUUID& opaqueTextureId)
{
    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();
    mOpaqueWaterImagep = LLViewerTextureManager::getFetchedTexture(opaqueTextureId);
    mOpaqueWaterImagep->addTextureStats(1024.f*1024.f);
}

void LLDrawPoolWater::setNormalMaps(const LLUUID& normalMapId, const LLUUID& nextNormalMapId)
{
    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();
    mWaterNormp[0] = LLViewerTextureManager::getFetchedTexture(!normalMapId.isNull() ? normalMapId : pwater->GetDefaultWaterNormalAssetId());
    mWaterNormp[1] = LLViewerTextureManager::getFetchedTexture(!nextNormalMapId.isNull() ? nextNormalMapId : (!normalMapId.isNull() ? normalMapId : pwater->GetDefaultWaterNormalAssetId()));
    mWaterNormp[0]->addTextureStats(1024.f*1024.f);
    mWaterNormp[1]->addTextureStats(1024.f*1024.f);
}

void LLDrawPoolWater::prerender()
{
    mShaderLevel = LLCubeMap::sUseCubeMaps ? LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_WATER) : 0;
}

S32 LLDrawPoolWater::getNumPostDeferredPasses()
{
    if (LLViewerCamera::getInstance()->getOrigin().mV[2] < 1024.f)
    {
        return 1;
    }

    return 0;
}

void LLDrawPoolWater::beginPostDeferredPass(S32 pass)
{
    LL_PROFILE_GPU_ZONE("water beginPostDeferredPass")
    gGL.setColorMask(true, true);

    if (LLPipeline::sRenderTransparentWater)
    {
        // copy framebuffer contents so far to a texture to be used for
        // reflections and refractions
        LLGLDepthTest depth(GL_TRUE, GL_TRUE, GL_ALWAYS);

        LLRenderTarget& src = gPipeline.mRT->screen;
        LLRenderTarget& depth_src = gPipeline.mRT->deferredScreen;
        LLRenderTarget& dst = gPipeline.mWaterDis;

        dst.bindTarget();
        gCopyDepthProgram.bind();

        S32 diff_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DIFFUSE_MAP);
        S32 depth_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DEFERRED_DEPTH);

        gGL.getTexUnit(diff_map)->bind(&src);
        gGL.getTexUnit(depth_map)->bind(&depth_src, true);

        gPipeline.mScreenTriangleVB->setBuffer();
        gPipeline.mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

#if !LL_WINDOWS
        if (gCubeSnapshot && firedodo_native::activeDefaultProbeViewerCapture().active())
            firedodo_native::captureReflectionProbeSourceWaterCopy(gCopyDepthProgram, src, depth_src, dst);
#endif

        dst.flush();
    }
}

void LLDrawPoolWater::renderPostDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLGLDisable blend(GL_BLEND);

    gGL.setColorMask(true, true);

    LLColor3 light_diffuse(0, 0, 0);

    LLEnvironment& environment = LLEnvironment::instance();
    LLSettingsWater::ptr_t pwater = environment.getCurrentWater();
    LLSettingsSky::ptr_t   psky   = environment.getCurrentSky();
    // <FS:Beq> FIRE-34590 - Bugsplat Crash typically in startup state, due to null water.
    if (!pwater || !psky)
    {
        LL_WARNS() << "LLDrawPoolWater::renderPostDeferred: water or sky settings not available" << LL_ENDL;
        return;
    }
    // </FS:Beq>
    LLVector3              light_dir       = environment.getLightDirection();
    bool                   sun_up          = environment.getIsSunUp();
    bool                   moon_up         = environment.getIsMoonUp();
    // <FS:Zi> Render speedup for water parameters
    //bool                   has_normal_mips = gSavedSettings.getBOOL("RenderWaterMipNormal");
    bool                   has_normal_mips = mRenderWaterMipNormal;
    bool                   underwater      = LLViewerCamera::getInstance()->cameraUnderWater();
    // LLColor4               fog_color       = LLColor4(pwater->getWaterFogColor(), 0.f); // <FS:Beq/> set but unused
    // LLColor3               fog_color_linear = linearColor3(fog_color); // <FS:Beq/> set but unused

    if (sun_up)
    {
        light_diffuse += psky->getSunlightColor();
    }
    // moonlight is several orders of magnitude less bright than sunlight,
    // so only use this color when the moon alone is showing
    else if (moon_up)
    {
        light_diffuse += psky->getMoonlightColor();
    }

    // Apply magic numbers translating light direction into intensities
    light_dir.normalize();
    F32 ground_proj_sq = light_dir.mV[0] * light_dir.mV[0] + light_dir.mV[1] * light_dir.mV[1];
    if (0.f < light_diffuse.normalize())  // Normalizing a color? Puzzling...
    {
        light_diffuse *= (1.5f + (6.f * ground_proj_sq));
    }

    LLTexUnit::eTextureFilterOptions filter_mode = has_normal_mips ? LLTexUnit::TFO_ANISOTROPIC : LLTexUnit::TFO_POINT;

    LLColor4      specular(sun_up ? psky->getSunlightColor() : psky->getMoonlightColor());
    F32           phase_time = (F32) LLFrameTimer::getElapsedSeconds() * 0.5f;
    LLGLSLShader *shader     = nullptr;

    // One pass, one of two shaders.  Void water and region water share state.
    // There isn't a good reason anymore to really have void water run in a separate pass.
    // It also just introduced a bunch of weird state consistency stuff that we really don't need.
    // Not to mention, re-binding the the same shader and state for that shader is kind of wasteful.
    // - Geenz 2025-02-11
    // select shader
    if (underwater)
    {
        shader = &gUnderWaterProgram;
    }
    else
    {
        shader = &gWaterProgram;
    }

    gPipeline.bindDeferredShader(*shader, nullptr, &gPipeline.mWaterDis);

    LLViewerTexture* tex_a = mWaterNormp[0];
    LLViewerTexture* tex_b = mWaterNormp[1];

    F32 blend_factor = (F32)pwater->getBlendFactor();

    if (tex_a && (!tex_b || (tex_a == tex_b)))
    {
        tex_a->setFilteringOption(filter_mode);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP, tex_a);
        blend_factor = 0; // only one tex provided, no blending
    }
    else if (tex_b && !tex_a)
    {
        tex_b->setFilteringOption(filter_mode);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP, tex_b);
        blend_factor = 0; // only one tex provided, no blending
    }
    else if (tex_b != tex_a)
    {
        tex_a->setFilteringOption(filter_mode);
        tex_b->setFilteringOption(filter_mode);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP, tex_a);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP2, tex_b);
    }

    shader->bindTexture(LLShaderMgr::WATER_EXCLUSIONTEX, &gPipeline.mWaterExclusionMask);

    shader->uniform1f(LLShaderMgr::BLEND_FACTOR, blend_factor);

    F32      fog_density = pwater->getModifiedWaterFogDensity(underwater);

    shader->bindTexture(LLShaderMgr::WATER_SCREENTEX, &gPipeline.mWaterDis);
    // <FS:Beq> set but unused "fog_color"
    // if (mShaderLevel == 1)
    // {
    //     fog_color.mV[VALPHA] = (F32)(log(fog_density) / log(2));
    // }
    // </FS:Beq>

    F32 water_height = environment.getWaterHeight();
    F32 camera_height = LLViewerCamera::getInstance()->getOrigin().mV[2];
    shader->uniform1f(LLShaderMgr::WATER_WATERHEIGHT, camera_height - water_height);
    shader->uniform1f(LLShaderMgr::WATER_TIME, phase_time);
    shader->uniform3fv(LLShaderMgr::WATER_EYEVEC, 1, LLViewerCamera::getInstance()->getOrigin().mV);

    shader->uniform3fv(LLShaderMgr::WATER_SPECULAR, 1, light_diffuse.mV);

    shader->uniform2fv(LLShaderMgr::WATER_WAVE_DIR1, 1, pwater->getWave1Dir().mV);
    shader->uniform2fv(LLShaderMgr::WATER_WAVE_DIR2, 1, pwater->getWave2Dir().mV);

    shader->uniform3fv(LLShaderMgr::WATER_LIGHT_DIR, 1, light_dir.mV);

    shader->uniform3fv(LLShaderMgr::WATER_NORM_SCALE, 1, pwater->getNormalScale().mV);
    shader->uniform1f(LLShaderMgr::WATER_FRESNEL_SCALE, pwater->getFresnelScale());
    shader->uniform1f(LLShaderMgr::WATER_FRESNEL_OFFSET, pwater->getFresnelOffset());
    shader->uniform1f(LLShaderMgr::WATER_BLUR_MULTIPLIER, fmaxf(0, pwater->getBlurMultiplier()) * 2);

    static LLStaticHashedString sUsePbrWaterFresnel("use_pbr_water_fresnel");
    shader->uniform1i(sUsePbrWaterFresnel, LLPipeline::RenderWaterPBRFresnel ? 1 : 0);
    static LLStaticHashedString sWaterTime("time");
    shader->uniform1f(sWaterTime, phase_time);

    static LLStaticHashedString s_exposure("exposure");
    static LLStaticHashedString tonemap_mix("tonemap_mix");
    static LLStaticHashedString tonemap_type("tonemap_type");

    static LLCachedControl<F32> exposure(gSavedSettings, "RenderExposure", 1.f);

    F32 e = llclamp(exposure(), 0.5f, 4.f);

    static LLCachedControl<bool> should_auto_adjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);

    shader->uniform1f(s_exposure, e);
    static LLCachedControl<U32> tonemap_type_setting(gSavedSettings, "RenderTonemapType", 0U);
    shader->uniform1i(tonemap_type, tonemap_type_setting);
    const F32 tonemap_mix_value=psky->getTonemapMix(should_auto_adjust());
    shader->uniform1f(tonemap_mix, tonemap_mix_value);

    F32 sunAngle = llmax(0.f, light_dir.mV[1]);
    F32 scaledAngle = 1.f - sunAngle;

    shader->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up ? 1 : 0);

    // SL-15861 This was changed from getRotatedLightNorm() as it was causing
    // lightnorm in shaders\class1\windlight\atmosphericsFuncs.glsl in have inconsistent additive lighting for 180 degrees of the FOV.
    LLVector4 rotated_light_direction = LLEnvironment::instance().getClampedLightNorm();
    shader->uniform3fv(LLViewerShaderMgr::LIGHTNORM, 1, rotated_light_direction.mV);

    shader->uniform3fv(LLShaderMgr::WL_CAMPOSLOCAL, 1, LLViewerCamera::getInstance()->getOrigin().mV);

    const F32 ref_scale=underwater?pwater->getScaleBelow():pwater->getScaleAbove();
    shader->uniform1f(LLShaderMgr::WATER_REFSCALE,ref_scale);


    LLGLDisable cullface(GL_CULL_FACE);

#if !LL_WINDOWS
    // The default cube collector has independent packet ownership. It neither
    // arms the main-view diagnostics nor imports any rendered image/probe.
    if(gCubeSnapshot && firedodo_native::activeDefaultProbeViewerCapture().active())
    {
        firedodo_native::WaterParameters sourceParameters;
        sourceParameters.underwater=underwater;
        sourceParameters.transparent=LLPipeline::sRenderTransparentWater;
        sourceParameters.normalMips=has_normal_mips;
        sourceParameters.pbrFresnel=LLPipeline::RenderWaterPBRFresnel;
        sourceParameters.productionOptics=true;
        sourceParameters.productionLighting=!underwater;
        sourceParameters.productionProbeSelection=!underwater;
        const auto& sourceCapture=firedodo_native::activeDefaultProbeViewerCapture();
        sourceParameters.productionProbeLevel=sourceCapture.sameLevelMode?sourceCapture.sameLevelDefault->config.probeLevel:0u;
        sourceParameters.comparisonColorPrecision=firedodo_native::WaterColorPrecision::Float16;
        sourceParameters.shorelineFade=(shader->mDefines.count("SHORELINE_FADE")!=0);
        sourceParameters.sunUp=sun_up;
        sourceParameters.blendFactor=blend_factor;
        sourceParameters.fogDensity=fog_density;
        sourceParameters.waterHeight=water_height;
        sourceParameters.cameraHeight=camera_height;
        sourceParameters.phaseTime=phase_time;
        sourceParameters.fresnelScale=pwater->getFresnelScale();
        sourceParameters.fresnelOffset=pwater->getFresnelOffset();
        sourceParameters.blurMultiplier=fmaxf(0,pwater->getBlurMultiplier())*2.f;
        sourceParameters.refScale=ref_scale;
        sourceParameters.exposure=e;
        sourceParameters.tonemapType=tonemap_type_setting;
        sourceParameters.tonemapMix=tonemap_mix_value;
        for(unsigned i=0;i<3;++i)
        {
            sourceParameters.eye[i]=LLViewerCamera::getInstance()->getOrigin().mV[i];
            sourceParameters.cameraLocal[i]=sourceParameters.eye[i];
            sourceParameters.lightDirection[i]=light_dir.mV[i];
            sourceParameters.specular[i]=light_diffuse.mV[i];
            sourceParameters.normalScale[i]=pwater->getNormalScale().mV[i];
            sourceParameters.lightNorm[i]=rotated_light_direction.mV[i];
        }
        for(unsigned i=0;i<2;++i)
        {
            sourceParameters.waveDirection1[i]=pwater->getWave1Dir().mV[i];
            sourceParameters.waveDirection2[i]=pwater->getWave2Dir().mV[i];
        }
        captureNativeReflectionProbeWater(sourceParameters,static_cast<std::uint32_t>(shader->mProgramObject));
    }
#endif
    pushWaterPlanes(0, true);
#if !LL_WINDOWS
    if(gCubeSnapshot && firedodo_native::activeDefaultProbeViewerCapture().active())
        firedodo_native::activeDefaultProbeViewerCapture().complete(firedodo_native::ReflectionProbeSourcePass::Water);

#endif

    // clean up
    gPipeline.unbindDeferredShader(*shader);

    gGL.setColorMask(true, false);
}

void LLDrawPoolWater::pushWaterPlanes(int pass, bool sourceWaterDraw)
{
    LLVOWater* water = nullptr;
    for (LLFace* const& face : mDrawFace)
    {
        water = static_cast<LLVOWater*>(face->getViewerObject());

        face->renderIndexed();
#if !LL_WINDOWS
        if(sourceWaterDraw && gCubeSnapshot)
            if(auto* source=firedodo_native::activeDefaultProbeViewerCapture().scene())
                if(face->getVertexBuffer() && face->getGeomCount() && face->getIndicesCount())
                    ++source->census.pass(firedodo_native::ReflectionProbeSourcePass::Water).drawn;
#else
        (void)sourceWaterDraw;
#endif

        // Note non-void water being drawn, updates required
        // Previously we had some logic to determine if this pass was also our water edge pass.
        // Now we only have one pass.  Check if we're doing a region water plane or void water plane.
        // - Geenz 2025-02-11
        if (!water->getIsEdgePatch())
        {
            sNeedsReflectionUpdate = true;
            sNeedsDistortionUpdate = true;
        }
    }
}

void LLDrawPoolWater::captureNativeReflectionProbeWater(
    const firedodo_native::WaterParameters& input,std::uint32_t shaderProgram)
{
#if !LL_WINDOWS
    using namespace firedodo_native;
    auto& capture=activeDefaultProbeViewerCapture();
    auto* scene=capture.scene();
    if(!gCubeSnapshot || !scene) return;
    auto& census=scene->census.pass(ReflectionProbeSourcePass::Water);
    census.observed=true;
    // An actual invocation with no faces is observed as empty; no artificial
    // WaterSnapshot is made ready. The display hook handles skipped invocations.
    if(mDrawFace.empty()) return;
    if(!capture.matchesFrame(static_cast<Id>(LLFrameTimer::getFrameCount())) ||
        mDrawFace.size()>WaterSnapshot::maxDraws || !scene->water.empty())
        { capture.fail("default-source-water-frame-draw-limit-or-duplicate"); return; }
    try
    {
        gGL.syncMatrices();
        struct SourceApi
        {
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
            decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
            decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
            decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
            decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
            decltype(&::glGetTexParameteriv) glGetTexParameteriv=&::glGetTexParameteriv;
            decltype(&::glGetTexParameterfv) glGetTexParameterfv=&::glGetTexParameterfv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
            decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(&::glGetError) glGetError=&::glGetError;
        } api;
        GLint viewport[4]{}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[0] || viewport[1] || viewport[2]<=0 || viewport[3]<=0 ||
            static_cast<unsigned>(viewport[2])!=scene->observation.extent.width ||
            static_cast<unsigned>(viewport[3])!=scene->observation.extent.height)
            { capture.fail("default-source-water-viewport"); return; }
        GLboolean depthWrite=GL_FALSE; GLint depthFunction=0;
        glGetBooleanv(GL_DEPTH_WRITEMASK,&depthWrite); glGetIntegerv(GL_DEPTH_FUNC,&depthFunction);
        if(glIsEnabled(GL_DEPTH_TEST)!=GL_TRUE || depthWrite!=GL_TRUE || depthFunction!=GL_LEQUAL ||
            glIsEnabled(GL_BLEND)!=GL_FALSE || glIsEnabled(GL_CULL_FACE)!=GL_FALSE)
            { capture.fail("default-source-water-raster-policy"); return; }
        ReflectionProbeSourceWaterBatch batch;
        WaterParameters parameters=input; WaterDrawMatrices matrices;
        std::string diagnostic;
        // Observe the actual linked water shader after its deferred scene/depth
        // and explicit screen/exclusion bindings, immediately before the draw.
        // Only sampler metadata is retained; these rendered images stay in GL.
        WaterSceneSampling sourceSampling;
        const std::array<std::uint32_t,3> sceneTextures{{gPipeline.mWaterDis.getTexture(),
            gPipeline.mWaterDis.getDepth(),gPipeline.mWaterExclusionMask.getTexture()}};
        const bool samplingCaptured=parameters.underwater?
            captureWaterUnderwaterSceneSampling(api,shaderProgram,sceneTextures,sourceSampling,diagnostic):
            captureWaterSceneSampling(api,shaderProgram,sceneTextures,sourceSampling,diagnostic);
        if(!samplingCaptured || !sourceSampling.captured || !sourceSampling.valid() ||
            sourceSampling.depthUnused!=parameters.underwater)
        {
            const auto reason=std::string("default-source-water-scene-sampling ")+diagnostic;
            capture.fail(reason.c_str()); return;
        }
        if(parameters.underwater)
        {
            if(!captureWaterUnderwaterDrawState(api,shaderProgram,parameters,matrices,diagnostic))
                { capture.fail(diagnostic.c_str()); return; }
        }
        else
        {
            const auto& defines=LLGLSLShader::sGlobalDefines;
            const auto level=defines.find("REFMAP_LEVEL"),samples=defines.find("REF_SAMPLE_COUNT");
            if(!gWaterProgram.mFeatures.hasReflectionProbes || level==defines.end() || samples==defines.end() ||
                level->second!=std::to_string(capture.sameLevelMode?capture.sameLevelDefault->config.probeLevel:0u) ||
                samples->second!="32" ||
                !captureReflectionProbeWaterDrawState(api,shaderProgram,parameters,matrices,diagnostic,capture.sameLevelMode))
                { capture.fail(diagnostic.empty()?"default-source-water-linked-class3-level0":diagnostic.c_str()); return; }
            std::array<float,16> actualProjectionGL{};
            const auto& currentProjection=gGL.getProjectionMatrix();
            std::memcpy(actualProjectionGL.data(),glm::value_ptr(currentProjection),sizeof(float)*16);
            const bool inactiveProjectionProven=parameters.transparent &&
                gWaterProgram.mDefines.count("TRANSPARENT_WATER")!=0 && !gWaterProgram.mFeatures.hasShadows &&
                gWaterProgram.mDefines.count("HAS_SUN_SHADOW")==0;
            if(!captureReflectionProbeWaterCamera(api,shaderProgram,scene->observation.frame,capture.ticket.serial,
                actualProjectionGL,inactiveProjectionProven,batch.camera,diagnostic) ||
                !batch.camera.matchesProjectionGL(scene->observation.projection) ||
                !batch.camera.matchesDraw(matrices.modelView,matrices.glModelViewProjection))
                {capture.fail(diagnostic.empty()?"default-source-water-camera-observation":diagnostic.c_str());return;}
            const auto& lightingCensus=scene->census.pass(ReflectionProbeSourcePass::Lighting);
            if(!lightingCensus.observed || !lightingCensus.complete || lightingCensus.captured!=1 ||
                !scene->lighting.valid() || !std::isfinite(scene->baseDefaultAmbiance) || scene->baseDefaultAmbiance<0)
                { capture.fail("default-source-water-soften-witness-missing"); return; }
            auto lighting=scene->lighting;
            WaterAtmosphereParameters atmosphere;
            if(!captureProductionWaterLighting(api,shaderProgram,lighting,atmosphere,diagnostic))
                { capture.fail(diagnostic.c_str()); return; }
            WaterReflectionPolicy policy;
            policy.enabled=true; policy.radianceAvailable=gPipeline.mReflectionMapManager.firedodoRadianceAvailable();
            policy.irradianceAvailable=gPipeline.mReflectionMapManager.firedodoIrradianceAvailable();
            policy.autoAdjustLegacy=gSavedSettings.getBOOL("RenderSkyAutoAdjustLegacy");
            policy.level=capture.sameLevelMode?capture.sameLevelDefault->config.probeLevel:0u;
            policy.detail=static_cast<std::uint32_t>(std::max(0,gSavedSettings.getS32("RenderReflectionProbeDetail")));
            policy.resolution=gPipeline.mReflectionMapManager.firedodoProbeResolution();
            policy.configuredCapacity=gSavedSettings.getU32("RenderReflectionProbeCount");
            policy.activeMaps=gPipeline.mReflectionMapManager.firedodoActiveMapCount();
            policy.ambiance=scene->baseDefaultAmbiance;
            policy.maxProbeLod=gPipeline.mReflectionMapManager.firedodoMaxProbeLOD();
            policy.maxLocalLightAmbiance=gSavedSettings.getF32("RenderReflectionProbeMaxLocalLightAmbiance");
            if(batch.lighting.capture(scene->observation.frame,capture.ticket.serial,lighting,policy,
                &parameters.environmentTransform,&atmosphere)!=WaterLightingCheck::Ready)
                { capture.fail("default-source-water-lighting-packet"); return; }
        }
        struct OwnedDraw
        {
            LLVertexBuffer* buffer=nullptr;
            std::vector<WaterVertex> vertices;
            std::vector<std::uint32_t> indices;
            bool edge=false;
        };
        if(!capture.reserveSource(mDrawFace.size(),3*sizeof(OwnedDraw)+sizeof(WaterDrawSource)+
            sizeof(WaterDraw)+sizeof(WaterDrawMatrices)))return;
        std::vector<OwnedDraw> geometry; geometry.reserve(mDrawFace.size());
        std::size_t vertices=0,indices=0;
        for(LLFace* face:mDrawFace)
        {
            if(!face || !face->getVertexBuffer() || !face->getViewerObject() ||
                !face->getGeomCount() || !face->getIndicesCount())
                { capture.fail("default-source-water-geometry-missing"); return; }
            const U32 first=face->getGeomIndex(),count=face->getGeomCount(),indexCount=face->getIndicesCount();
            if(count>WaterSnapshot::maxVertices-vertices || indexCount>WaterSnapshot::maxIndices-indices || indexCount%3)
                { capture.fail("default-source-water-geometry-limit"); return; }
            const U32 offset=static_cast<U32>(face->getIndicesStart());
            if(capture.boundedSource() && (first>face->getVertexBuffer()->getNumVerts() ||
                count>face->getVertexBuffer()->getNumVerts()-first || offset>face->getVertexBuffer()->getNumIndices() ||
                indexCount>face->getVertexBuffer()->getNumIndices()-offset))
                {capture.fail("same-level-default-water-original-range");return;}
            if(!capture.reserveSource(count,3*sizeof(WaterVertex)) ||
                !capture.reserveSource(indexCount,3*sizeof(std::uint32_t)))return;
            OwnedDraw owned; owned.buffer=face->getVertexBuffer();
            owned.edge=static_cast<const LLVOWater*>(face->getViewerObject())->getIsEdgePatch();
            owned.vertices.resize(count); owned.indices.resize(indexCount);
            LLStrider<LLVector3> position,normal; LLStrider<LLVector2> uv; LLStrider<U16> element;
            const bool mapped=owned.buffer->getVertexStrider(position,first,count) &&
                owned.buffer->getNormalStrider(normal,first,count) &&
                owned.buffer->getTexCoord0Strider(uv,first,count) &&
                owned.buffer->getIndexStrider(element,face->getIndicesStart(),indexCount);
            if(!mapped)
                { owned.buffer->unmapBuffer(); capture.fail("default-source-water-geometry-map"); return; }
            for(U32 vertex=0;vertex<count;++vertex)
            {
                owned.vertices[vertex].position={{position[vertex].mV[0],position[vertex].mV[1],position[vertex].mV[2]}};
                owned.vertices[vertex].normal={{normal[vertex].mV[0],normal[vertex].mV[1],normal[vertex].mV[2]}};
                owned.vertices[vertex].uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
            }
            bool valid=true;
            for(U32 index=0;index<indexCount;++index)
            {
                const U32 value=element[index];
                if(value<first || value-first>=count) { valid=false; break; }
                owned.indices[index]=value-first;
            }
            owned.buffer->unmapBuffer();
            if(!valid) { capture.fail("default-source-water-index-domain"); return; }
            vertices+=count; indices+=indexCount; geometry.push_back(std::move(owned));
        }
        std::vector<SkyTextureSnapshot> normals;
        std::vector<GLuint> names;
        // Only fetched normal assets are read. Underwater consumes bumpMap
        // alone; the inactive second binding must never be guessed or queried.
        for(unsigned slot=0;slot<2;++slot)
        {
            const auto& image=mWaterNormp[slot];
            if(image.isNull()) continue;
            const GLuint name=image->getTexName();
            if(!name) { capture.fail("default-source-water-normal-asset-missing"); return; }
            if(std::find(names.begin(),names.end(),name)!=names.end()) continue;
            const char* uniform=names.empty()?"bumpMap":"bumpMap2";
            if(parameters.underwater && !names.empty()) break;
            SkyTextureSnapshot normal;
            if(!capture.reserveSource(28,sizeof(SkyTextureMip)) ||
                !capture.reserveSource(2,sizeof(SkyTextureSnapshot)))return;
            if(!resolveWaterNormalBinding(api,shaderProgram,uniform,name,diagnostic) ||
                captureSkyTexture2D(api,name,0,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,
                    static_cast<std::uint64_t>(name),normal,&diagnostic,nullptr,
                    capture.sameLevelMode?capture.remainingSource()/2:SkyTextureSnapshot::maxBytes)!=SkyTextureCheck::Ready)
                { capture.fail(diagnostic.c_str()); return; }
            for(const auto& mip:normal.mips)if(!capture.reserveSource(mip.bytes.size(),2))return;
            names.push_back(name); normals.push_back(std::move(normal));
        }
        std::vector<WaterDrawSource> draws; draws.reserve(geometry.size());
        for(const auto& owned:geometry)
        {
            WaterDrawSource draw;
            draw.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(owned.buffer));
            draw.revision=capture.ticket.serial;
            draw.vertices=owned.vertices.data(); draw.vertexCount=owned.vertices.size();
            draw.indices=owned.indices.data(); draw.indexCount=owned.indices.size(); draw.edge=owned.edge;
            draws.push_back(draw);
        }
        const WaterIdentity identity{scene->observation.frame,capture.ticket.serial,
            static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),capture.ticket.serial};
        if(batch.snapshot.capture(identity,draws.data(),draws.size(),normals.data(),normals.size(),parameters)!=WaterCheck::Ready)
            { capture.fail("default-source-water-snapshot-invalid"); return; }
        batch.view.width=static_cast<std::uint32_t>(viewport[2]); batch.view.height=static_cast<std::uint32_t>(viewport[3]);
        batch.view.matrices.assign(draws.size(),matrices);
        if(!batch.view.valid(draws.size())) { capture.fail("default-source-water-view-invalid"); return; }
        const auto count=batch.snapshot.draws().size();
        scene->water.push_back(std::move(batch));
        scene->waterSampling=sourceSampling; census.captured+=count;
        LL_INFOS("Firedodo") << "NativeDefaultProbeSource WATER_SAMPLING frame=" << scene->observation.frame
            << " underwater=" << parameters.underwater << " captured=" << sourceSampling.captured
            << " depthUnused=" << sourceSampling.depthUnused << " draws=" << count
            << " sourceImageImports=0" << LL_ENDL;
    }
    catch(...) { capture.fail("default-source-water-ownership-exception"); }
#else
    (void)input; (void)shaderProgram;
#endif
}

LLViewerTexture *LLDrawPoolWater::getDebugTexture()
{
    return LLViewerTextureManager::getFetchedTexture(IMG_SMOKE);
}

LLColor3 LLDrawPoolWater::getDebugColor() const
{
    return LLColor3(0.f, 1.f, 1.f);
}

// <FS:Zi> Render speedup for water parameters
void LLDrawPoolWater::onRenderWaterMipNormalChanged()
{
    mRenderWaterMipNormal = (bool)gSavedSettings.getBOOL("RenderWaterMipNormal");
}
// </FS:Zi>
