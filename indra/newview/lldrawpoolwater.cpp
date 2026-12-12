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
#include "firedodo_water_exclusion_capture.h"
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

#if !LL_WINDOWS
    static LLCachedControl<bool> native_water_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterCaptureOnce",false);
    static LLCachedControl<bool> native_water_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterOnce",false);
    static LLCachedControl<bool> native_water_scene_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterSceneCaptureOnce",false);
    static LLCachedControl<bool> native_water_scene_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterSceneOnce",false);
    static LLCachedControl<bool> native_water_optics_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterOpticsOnce",false);
    static LLCachedControl<bool> native_water_lighting_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterLightingCaptureOnce",false);
    static LLCachedControl<bool> native_water_lighting_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterLightingOnce",false);
    static LLCachedControl<bool> native_water_probe_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterProbeCaptureOnce",false);
    static LLCachedControl<bool> native_water_probe_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterProbeOnce",false);
    static LLCachedControl<bool> native_water_probe_volume_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterProbeVolumeCaptureOnce",false);
    static LLCachedControl<bool> native_water_local_probe_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterLocalProbeCaptureOnce",false);
    static LLCachedControl<bool> native_water_local_probe_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterLocalProbeOnce",false);
    static LLCachedControl<bool> native_water_probe_selection_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterProbeSelectionOnce",false);
    static LLCachedControl<bool> native_water_probe_parallax_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterProbeParallaxOnce",false);
    static LLCachedControl<bool> native_water_irradiance_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterIrradianceCaptureOnce",false);
    static LLCachedControl<bool> native_water_irradiance_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterIrradianceOnce",false);
    static LLCachedControl<bool> native_water_shadow_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterShadowCaptureOnce",false);
    static LLCachedControl<bool> native_water_shadow_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterShadowOnce",false);
    static LLCachedControl<bool> native_water_contact_shadow_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterContactShadowOnce",false);
    static LLCachedControl<bool> native_water_compare_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterCompareOnce",false);
    static LLCachedControl<bool> native_water_wave_uv_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterWaveUvOnce",false);
    static LLCachedControl<bool> native_water_normal_quad_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterNormalQuadOnce",false);
    static LLCachedControl<bool> native_water_normal_survey_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterNormalSurveyOnce",false);
    static LLCachedControl<bool> native_water_normal_frame_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterNormalFrameOnce",false);
    static LLCachedControl<bool> native_water_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterPresentOnce",false);
    const bool main_view=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    static firedodo_native::WaterQuadRequestGate normal_quad_gate;
    static firedodo_native::WaterQuadRequestGate normal_survey_gate;
    static bool next_normal_survey_odd=true; // session-only, toggles only at actual capture start
    static firedodo_native::WaterQuadRequestGate normal_frame_gate;
    static bool next_normal_frame_odd=true;
    firedodo_native::WaterQuadRequestGate::Result quad_request;
    firedodo_native::WaterQuadRequestGate::Result survey_request;
    firedodo_native::WaterQuadRequestGate::Result frame_request;
    if(main_view) {
        GLint quad_viewport[4]={};
        if(native_water_normal_quad_once || native_water_normal_survey_once || native_water_normal_frame_once)glGetIntegerv(GL_VIEWPORT,quad_viewport);
        const bool eligible=!underwater && LLPipeline::sRenderTransparentWater &&
            gSavedSettings.getU32("RenderDLSSMode")==0 && !native_water_compare_once && !native_water_wave_uv_once;
        quad_request=normal_quad_gate.poll(native_water_normal_quad_once,eligible && !native_water_normal_survey_once && !native_water_normal_frame_once,
            quad_viewport[2]>0?static_cast<unsigned>(quad_viewport[2]):0,
            quad_viewport[3]>0?static_cast<unsigned>(quad_viewport[3]):0,LLTimer::getTotalSeconds());
        if(quad_request.newlyArmed)LL_INFOS("Firedodo") << "NativeWaterNormalQuadArmed v1 frame="
            << LLFrameTimer::getFrameCount() << " width=" << quad_viewport[2] << " height=" << quad_viewport[3]
            << " waitingForStableOddHeight=1 stableSeconds=1 eligible=" << eligible
            << " requiresDLSSDisabled=1 otherOnceFlagsMustBeFalse=1 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
        if(quad_request.ready) {
            gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterNormalQuadOnce",false);
            LL_INFOS("Firedodo") << "NativeWaterNormalQuadRequest v1 frame=" << LLFrameTimer::getFrameCount()
                << " width=" << quad_viewport[2] << " height=" << quad_viewport[3]
                << " oddHeight=1 stableSeconds=1 detailedNormalPath=1 laterMatrixSkipped=1 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
        }
        survey_request=normal_survey_gate.poll(native_water_normal_survey_once,eligible && !native_water_normal_quad_once && !native_water_normal_frame_once,
            quad_viewport[2]>0?static_cast<unsigned>(quad_viewport[2]):0,
            quad_viewport[3]>0?static_cast<unsigned>(quad_viewport[3]):0,LLTimer::getTotalSeconds(),next_normal_survey_odd);
        if(survey_request.newlyArmed)LL_INFOS("Firedodo") << "NativeWaterNormalSurveyArmed v1 frame="
            << LLFrameTimer::getFrameCount() << " width=" << quad_viewport[2] << " height=" << quad_viewport[3]
            << " requiredOddHeight=" << next_normal_survey_odd << " stableSeconds=1 eligible=" << eligible
            << " pointBound=3 requiresDLSSDisabled=1 otherOnceFlagsMustBeFalse=1 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
        if(survey_request.ready) {
            gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterNormalSurveyOnce",false);
            LL_INFOS("Firedodo") << "NativeWaterNormalSurveyRequest v1 frame=" << LLFrameTimer::getFrameCount()
                << " width=" << quad_viewport[2] << " height=" << quad_viewport[3]
                << " oddHeight=" << (quad_viewport[3]%2==1) << " requiredOddHeight=" << next_normal_survey_odd
                << " stableSeconds=1 pointBound=3 laterMatrixSkipped=1 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
            next_normal_survey_odd=!next_normal_survey_odd;
        }
        const bool frame_eligible=eligible && !native_water_normal_quad_once && !native_water_normal_survey_once &&
            !FiredodoRenderBridge::getInstance().nativeWaterNormalFrameBusy() &&
            quad_viewport[2]>0 && quad_viewport[3]>0 && std::uint64_t(quad_viewport[2])*quad_viewport[3]<=4194304;
        frame_request=normal_frame_gate.poll(native_water_normal_frame_once,frame_eligible,
            quad_viewport[2]>0?static_cast<unsigned>(quad_viewport[2]):0,
            quad_viewport[3]>0?static_cast<unsigned>(quad_viewport[3]):0,LLTimer::getTotalSeconds(),next_normal_frame_odd);
        if(frame_request.newlyArmed)LL_INFOS("Firedodo") << "NativeWaterNormalFrameArmed v1 frame=" << LLFrameTimer::getFrameCount()
            << " width=" << quad_viewport[2] << " height=" << quad_viewport[3] << " requiredOddHeight=" << next_normal_frame_odd
            << " stableSeconds=1 pixelBound=4194304 eligible=" << frame_eligible << " requiresDLSSDisabled=1 diagnosticOnly=1" << LL_ENDL;
        if(frame_request.ready) {
            gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterNormalFrameOnce",false);
            LL_INFOS("Firedodo") << "NativeWaterNormalFrameRequest v1 frame=" << LLFrameTimer::getFrameCount()
                << " width=" << quad_viewport[2] << " height=" << quad_viewport[3] << " oddHeight=" << (quad_viewport[3]%2==1)
                << " requiredOddHeight=" << next_normal_frame_odd << " stableSeconds=1 pixelBound=4194304 drawBound=32"
                << " phaseBound=21 witnessPhaseBound=5 opticsWitnessPlanes=5 additionalGpuPasses=0 refractionPhaseBound=3 refractionAdditionalGpuPasses=3 observerDriftPointBound=8 observerDriftAdditionalGpuPasses=0 splitNormalSampling=1 noExtraWindow=1 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
            next_normal_frame_odd=!next_normal_frame_odd;
        }
    }
    const bool normal_frame_requested=frame_request.ready;
    const bool normal_survey_requested=survey_request.ready;
    const bool normal_quad_requested=quad_request.ready || normal_survey_requested;
    const bool compact_wave_uv_armed=native_water_wave_uv_once && main_view;
    const bool compare_armed=(native_water_compare_once || compact_wave_uv_armed || normal_quad_requested || normal_frame_requested) && main_view;
    if(compare_armed) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterCompareOnce",false);
    if(compact_wave_uv_armed) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterWaveUvOnce",false);
    if(compact_wave_uv_armed) LL_INFOS("Firedodo") << "NativeWaterOriginalWaveUvRequest v1 frame=" << LLFrameTimer::getFrameCount()
        << " model=compact-anchored-delta-v3 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
    const bool compare_requested=compare_armed && !underwater && LLPipeline::sRenderTransparentWater;
    const bool compact_wave_uv_requested=compact_wave_uv_armed && compare_requested;
    if(compare_armed && !compare_requested)
        LL_WARNS("Firedodo") << "NativeWaterCompareOnce requires above-water transparent production water."
            << LL_ENDL;
    const bool present_armed=native_water_present_once && main_view;
    if(present_armed) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterPresentOnce",false);
    const bool present_requested=present_armed && !underwater && LLPipeline::sRenderTransparentWater;
    if(present_armed && !present_requested)
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce requires above-water transparent production water."
            << LL_ENDL;
    const bool multi_layer_water_requested=FiredodoRenderBridge::getInstance().
        nativeTerrainSkyPresentationIncludesWater() && main_view && LLPipeline::sRenderTransparentWater;
    const bool multi_layer_above_water_requested=multi_layer_water_requested && !underwater;
    const bool above_diagnostic_view=main_view && !(multi_layer_water_requested && underwater);
    firedodo_native::WaterColorReference water_color_reference;
    const bool native_requested=native_water_once && main_view;
    const bool scene_native_requested=native_water_scene_once && main_view;
    const bool optics_requested=native_water_optics_once && main_view;
    const bool lighting_native_requested=native_water_lighting_once && above_diagnostic_view;
    const bool probe_native_requested=native_water_probe_once && above_diagnostic_view;
    const bool local_probe_native_requested=native_water_local_probe_once && above_diagnostic_view;
    const bool probe_selection_native_requested=native_water_probe_selection_once && above_diagnostic_view;
    const bool probe_parallax_native_requested=native_water_probe_parallax_once && above_diagnostic_view;
    const bool irradiance_capture_requested=native_water_irradiance_capture_once && above_diagnostic_view;
    const bool irradiance_native_requested=native_water_irradiance_once && above_diagnostic_view;
    const bool shadow_native_requested=(native_water_shadow_once || compare_requested || present_requested || multi_layer_above_water_requested) && above_diagnostic_view;
    const bool contact_shadow_native_requested=(native_water_contact_shadow_once ||
        ((compare_requested || present_requested || multi_layer_above_water_requested) && gSavedSettings.getBOOL("RenderRTXContactShadows"))) && above_diagnostic_view;
    const bool shadow_capture_requested=(native_water_shadow_capture_once ||
        shadow_native_requested || contact_shadow_native_requested) && above_diagnostic_view;
    const bool local_probe_capture_requested=(native_water_local_probe_capture_once ||
        local_probe_native_requested || probe_selection_native_requested ||
        probe_parallax_native_requested || irradiance_native_requested ||
        shadow_native_requested || contact_shadow_native_requested) && above_diagnostic_view;
    const bool probe_volume_capture_requested=(native_water_probe_volume_capture_once ||
        local_probe_capture_requested || irradiance_capture_requested ||
        irradiance_native_requested || shadow_native_requested ||
        contact_shadow_native_requested) && above_diagnostic_view;
    const bool lighting_capture_requested=(native_water_lighting_capture_once ||
        lighting_native_requested || probe_native_requested || local_probe_native_requested ||
        probe_selection_native_requested || probe_parallax_native_requested ||
        irradiance_native_requested || shadow_capture_requested) && above_diagnostic_view;
    const bool probe_capture_requested=(native_water_probe_capture_once ||
        probe_native_requested || local_probe_native_requested ||
        probe_selection_native_requested || probe_parallax_native_requested ||
        irradiance_native_requested || shadow_native_requested ||
        contact_shadow_native_requested) && above_diagnostic_view;
    const bool matrix_requested=native_requested || scene_native_requested || optics_requested ||
        lighting_native_requested || probe_native_requested || local_probe_native_requested ||
        probe_selection_native_requested || probe_parallax_native_requested ||
        irradiance_native_requested || shadow_capture_requested || multi_layer_water_requested;
    const bool scene_capture_requested=(native_water_scene_capture_once || scene_native_requested ||
        optics_requested || lighting_native_requested || probe_native_requested ||
        local_probe_native_requested || probe_selection_native_requested ||
        probe_parallax_native_requested || irradiance_native_requested ||
        shadow_capture_requested || multi_layer_water_requested) && main_view;
    if((native_water_capture_once || matrix_requested || scene_capture_requested ||
       lighting_capture_requested || probe_capture_requested ||
       probe_volume_capture_requested || shadow_capture_requested) && main_view)
    {
        firedodo_native::WaterParameters parameters;
        parameters.underwater=underwater;
        parameters.transparent=LLPipeline::sRenderTransparentWater;
        parameters.normalMips=has_normal_mips;
        parameters.pbrFresnel=LLPipeline::RenderWaterPBRFresnel;
        parameters.productionOptics=compare_requested || present_requested || multi_layer_water_requested;
        parameters.productionLighting=compare_requested || present_requested || multi_layer_above_water_requested;
        parameters.productionProbeSelection=parameters.productionLighting;
        if(present_requested || multi_layer_water_requested)
        {
            parameters.comparisonColorPrecision=firedodo_native::WaterColorPrecision::Float16;
        }
        if(parameters.productionProbeSelection)
        {
            // The attached reflectionProbeF module is compiled in loadBasicShaders
            // with these shared defines, not the water program's local mDefines.
            // Viewer shader reloads update this map and the attached modules together.
            const auto& defines=LLGLSLShader::sGlobalDefines;
            const auto level=defines.find("REFMAP_LEVEL");
            const auto samples=defines.find("REF_SAMPLE_COUNT");
            parameters.productionProbeLevel=4; // reject unsupported/missing class3 permutation
            if(shader->mFeatures.hasReflectionProbes && level!=defines.end() && samples!=defines.end() &&
               samples->second=="32" && level->second.size()==1 &&
               level->second[0]>='0' && level->second[0]<='3')
                parameters.productionProbeLevel=static_cast<std::uint32_t>(level->second[0]-'0');
        }
        // Match the linked water permutation. Presentation must not introduce
        // a depth-based fade across pre-water alpha planes that GL does not use.
        parameters.shorelineFade=(shader->mDefines.count("SHORELINE_FADE")!=0);
        parameters.sunUp=sun_up;
        parameters.blendFactor=blend_factor;
        parameters.fogDensity=fog_density;
        parameters.waterHeight=water_height;
        parameters.cameraHeight=camera_height;
        parameters.phaseTime=phase_time;
        parameters.fresnelScale=pwater->getFresnelScale();
        parameters.fresnelOffset=pwater->getFresnelOffset();
        parameters.blurMultiplier=fmaxf(0,pwater->getBlurMultiplier())*2.f;
        parameters.refScale=ref_scale;
        parameters.exposure=e;
        parameters.tonemapType=tonemap_type_setting;
        parameters.tonemapMix=tonemap_mix_value;
        for(unsigned i=0;i<3;++i)
        {
            parameters.eye[i]=LLViewerCamera::getInstance()->getOrigin().mV[i];
            parameters.lightDirection[i]=light_dir.mV[i];
            parameters.specular[i]=light_diffuse.mV[i];
            parameters.normalScale[i]=pwater->getNormalScale().mV[i];
            parameters.lightNorm[i]=rotated_light_direction.mV[i];
            parameters.cameraLocal[i]=LLViewerCamera::getInstance()->getOrigin().mV[i];
        }
        for(unsigned i=0;i<2;++i)
        {
            parameters.waveDirection1[i]=pwater->getWave1Dir().mV[i];
            parameters.waveDirection2[i]=pwater->getWave2Dir().mV[i];
        }
        if(!underwater)
        {
            if(const GLuint program=shader->mProgramObject)
            {
                const GLint environmentLocation=glGetUniformLocation(program,"env_mat");
                if(environmentLocation>=0)
                {
                    std::array<float,9> environmentGl{};
                    glGetUniformfv(program,environmentLocation,environmentGl.data());
                    for(unsigned row=0;row<3;++row)
                        for(unsigned column=0;column<3;++column)
                            parameters.environmentTransform[row*3+column]=environmentGl[column*3+row];
                }
            }
        }
        firedodo_native::WaterFrameView nativeView;
        bool capture_inputs_ready=true;
        if(matrix_requested)
        {
            GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
            if(viewport[2]>0 && viewport[3]>0)
            {
                nativeView.width=static_cast<std::uint32_t>(viewport[2]);
                nativeView.height=static_cast<std::uint32_t>(viewport[3]);
                gGL.syncMatrices();
                const GLuint program=shader->mProgramObject;
                if(multi_layer_water_requested && underwater)
                {
                    struct UnderwaterApi {
                        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
                        decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
                        decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
                        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                        decltype(&::glGetError) glGetError=&::glGetError;
                    } api;
                    firedodo_native::WaterDrawMatrices matrices;
                    std::string diagnostic;
                    if(!firedodo_native::captureWaterUnderwaterDrawState(api,program,parameters,matrices,diagnostic))
                    {
                        LL_WARNS("Firedodo") << "NativeWaterUnderwaterCapture FAIL frame=" << LLFrameTimer::getFrameCount()
                            << " diagnostic=" << diagnostic << " sceneImageReadbacks=0" << LL_ENDL;
                        FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(
                            "invalid-linked-underwater-water-inputs");
                        capture_inputs_ready=false;
                    }
                    else
                    {
                        nativeView.matrices.assign(mDrawFace.size(),matrices);
                        LL_INFOS("Firedodo") << "NativeWaterUnderwaterCapture PASS frame=" << LLFrameTimer::getFrameCount()
                            << " fogDensity=" << parameters.underwaterFog.density
                            << " fogKS=" << parameters.underwaterFog.ks << " refScale=" << parameters.refScale
                            << " linkedProgram=" << program << " sceneImageReadbacks=0" << LL_ENDL;
                    }
                }
                else
                {
                    const GLint clipLocation=program?glGetUniformLocation(program,"modelview_projection_matrix"):-1;
                    const GLint modelViewLocation=program?glGetUniformLocation(program,"modelview_matrix"):-1;
                    const GLint normalLocation=program?glGetUniformLocation(program,"normal_matrix"):-1;
                    if(clipLocation>=0 && modelViewLocation>=0 && normalLocation>=0)
                    {
                        std::array<float,16> clipGl{},modelViewGl{};
                        std::array<float,9> normalGl{};
                        glGetUniformfv(program,clipLocation,clipGl.data());
                        glGetUniformfv(program,modelViewLocation,modelViewGl.data());
                        glGetUniformfv(program,normalLocation,normalGl.data());
                        firedodo_native::WaterDrawMatrices matrices;
                        matrices.modelViewProjection=firedodo_native::treeClipFromOpenGL(clipGl);
                        matrices.glModelViewProjection=firedodo_native::treeMatrixFromOpenGL(clipGl);
                        matrices.glClipCaptured=true;
                        matrices.modelView=firedodo_native::treeMatrixFromOpenGL(modelViewGl);
                        matrices.normalTransform=firedodo_native::treeNormalFromOpenGL(normalGl);
                        nativeView.matrices.assign(mDrawFace.size(),matrices);
                    }
                }
            }
        }
        if(compare_requested)
        {
            FiredodoRenderBridge::getInstance().captureNativeWaterColorReference(water_color_reference);
            parameters.comparisonColorPrecision=firedodo_native::waterColorPrecisionFromGL(
                water_color_reference.internalFormat);
        }
        if(capture_inputs_ready && (!compare_requested || water_color_reference.valid()))
            captureNativeWaterSnapshot(parameters,matrix_requested?&nativeView:nullptr,
            static_cast<std::uint32_t>(shader->mProgramObject),
            native_requested,scene_capture_requested,scene_native_requested,optics_requested,
            lighting_capture_requested,lighting_native_requested,probe_capture_requested,
            probe_native_requested,probe_volume_capture_requested,local_probe_capture_requested,
            local_probe_native_requested,probe_selection_native_requested,
            probe_parallax_native_requested,
            irradiance_capture_requested || irradiance_native_requested ||
            shadow_native_requested || contact_shadow_native_requested,
            irradiance_native_requested || shadow_native_requested ||
            contact_shadow_native_requested,shadow_capture_requested,shadow_native_requested,
            contact_shadow_native_requested,
            present_requested,
            multi_layer_water_requested);
    }
#endif

    LLGLDisable cullface(GL_CULL_FACE);

#if !LL_WINDOWS
    struct ReplayApi
    {
#define FIREDODO_WATER_REPLAY_ENTRY(type,name) decltype(::name) name=::name;
        FIREDODO_WATER_REPLAY_GL(FIREDODO_WATER_REPLAY_ENTRY)
#undef FIREDODO_WATER_REPLAY_ENTRY
    } replayApi;
    std::unique_ptr<firedodo_native::WaterGLTermReplay<ReplayApi>> termReplay;
    if(compare_requested && water_color_reference.valid() && !normal_frame_requested)
    {
        gGL.flush(); gGL.syncMatrices();
        std::string replayStage="allocation-exception";
        try {
            termReplay=std::make_unique<firedodo_native::WaterGLTermReplay<ReplayApi>>(replayApi);
            const bool ready=termReplay->prepare(compact_wave_uv_requested); replayStage=termReplay->stage();
            if(!ready) termReplay.reset();
        } catch(const std::exception&) { termReplay.reset(); }
        LL_INFOS("Firedodo") << "NativeWaterProductionReplay v1 frame=" << water_color_reference.frame
            << " prepared=" << static_cast<bool>(termReplay)
            << " refractionOnly=" << compact_wave_uv_requested
            << " stage=" << replayStage
            << " reconstructionPrepared=" << (termReplay && termReplay->reconstructionReady())
            << " reconstructionStage=" << (termReplay?termReplay->reconstructionStage():"base-rejected")
            << " rawRasterPrepared=" << (termReplay && termReplay->rawRasterReady())
            << " rawRasterStage=" << (termReplay?termReplay->rawRasterStage():"base-rejected")
            << " ownershipPrepared=" << (termReplay && termReplay->ownershipReady())
            << " ownershipStage=" << (termReplay?termReplay->ownershipStage():"base-rejected")
            << " reflectionPrepared=" << (termReplay && termReplay->reflectionReady())
            << " reflectionStage=" << (termReplay?termReplay->reflectionStage():"base-rejected")
            << " shadowPrepared=" << (termReplay && termReplay->shadowReady())
            << " shadowStage=" << (termReplay?termReplay->shadowStage():"base-rejected")
            << " vertexPrepared=" << (termReplay && termReplay->vertexReady())
            << " vertexStage=" << (termReplay?termReplay->vertexStage():"base-rejected")
            << " source=active-linked-water-program depth=private-pre-water-snapshot"
            << " productionShaderUnmodified=1 no-replacement no-present" << LL_ENDL;
    }

    // Only push the water planes once.
    // Previously we did this twice: once for void water and one for region water.
    // However, the void water and region water shaders are the same exact shader.
    // They also had the same exact state with the sole exception setting an edge water flag.
    // That flag was not actually used anywhere in the shaders.
    // - Geenz 2025-02-11
    const GLuint compactDepthTexture=compact_wave_uv_requested?gPipeline.mWaterDis.getDepth():0;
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

    if(compact_wave_uv_requested && water_color_reference.valid()) {
        const auto observeRefraction=[&](const firedodo_native::WaterColorErrorPixel& point,
            firedodo_native::WaterRefractionObservation& observation){
            if(!termReplay)return false;
            const auto draw=[&]{for(LLFace* face:mDrawFace)if(face && face->getVertexBuffer() && face->getGeomCount()){
                face->getVertexBuffer()->setBuffer();
                face->getVertexBuffer()->drawRangeFast(LLRender::TRIANGLES,face->getGeomIndex(),
                    face->getGeomIndex()+face->getGeomCount()-1,face->getIndicesCount(),face->getIndicesStart());
            }};
            return termReplay->observeRefraction(point.x,point.y,draw,observation);
        };
        const auto observeProjection=[&](const firedodo_native::WaterColorErrorPixel& point,
            firedodo_native::WaterRefractionProjectionObservation& observation){
            if(!termReplay){observation={};observation.stage=firedodo_native::WaterRefractionProjectionStage::ProviderUnavailable;return false;}
            const auto draw=[&]{for(LLFace* face:mDrawFace)if(face && face->getVertexBuffer() && face->getGeomCount()){
                face->getVertexBuffer()->setBuffer();
                face->getVertexBuffer()->drawRangeFast(LLRender::TRIANGLES,face->getGeomIndex(),
                    face->getGeomIndex()+face->getGeomCount()-1,face->getIndicesCount(),face->getIndicesStart());
            }};
            return termReplay->observeRefractionProjection(point.x,point.y,draw,observation);
        };
        const auto observeSharedDepth=[&](const firedodo_native::WaterColorErrorPixel& point,
            firedodo_native::WaterSharedDepthObservation& observation){
            if(!termReplay || gPipeline.mWaterDis.getDepth()!=compactDepthTexture){observation={};observation.stage="source-rejected";return false;}
            const auto draw=[&]{for(LLFace* face:mDrawFace)if(face && face->getVertexBuffer() && face->getGeomCount()){
                face->getVertexBuffer()->setBuffer();
                face->getVertexBuffer()->drawRangeFast(LLRender::TRIANGLES,face->getGeomIndex(),
                    face->getGeomIndex()+face->getGeomCount()-1,face->getIndicesCount(),face->getIndicesStart());
            }};
            return termReplay->observeSharedDepth(point.x,point.y,draw,observation,compactDepthTexture);
        };
        FiredodoRenderBridge::getInstance().compareNativeWaterColor(water_color_reference,{}, {}, {},true,observeRefraction,observeProjection,observeSharedDepth);
    }
    else if(normal_frame_requested && compare_requested && water_color_reference.valid()) {
        FiredodoRenderBridge::getInstance().compareNativeWaterColor(water_color_reference,
            {}, {}, {},false,{}, {}, {},false,false,true);
    }
    else if(compare_requested && water_color_reference.valid())
    {
        const auto drawReplay=[&] {
            // Both private observations share the original geometry without
            // syncing through the original LLGLSLShader program cache.
            for(LLFace* face:mDrawFace) if(face && face->getVertexBuffer() && face->getGeomCount()) {
                face->getVertexBuffer()->setBuffer();
                face->getVertexBuffer()->drawRangeFast(LLRender::TRIANGLES,face->getGeomIndex(),
                    face->getGeomIndex()+face->getGeomCount()-1,
                    face->getIndicesCount(),face->getIndicesStart());
            }
        };
        std::vector<firedodo_native::WaterVertexObservation> vertexObservations;
        std::size_t expectedVertices=0,rejectedDrawVertices=0; bool vertexCountValid=true;
        const char* vertexCountReason="ready";
        for(LLFace* face:mDrawFace) if(face && face->getVertexBuffer() && face->getGeomCount()) {
            const std::size_t count=face->getIndicesCount();
            if(!count || count%3 || count>firedodo_native::waterVertexProbeBound-expectedVertices) {
                vertexCountValid=false; rejectedDrawVertices=count;
                vertexCountReason=(!count || count%3)?"invalid-triangle-topology":"index-budget-exceeded"; break; }
            expectedVertices+=count;
        }
        bool vertexCaptured=false;
        std::vector<firedodo_native::WaterDraw> ownershipRanges;
        std::size_t ownershipIndices=0;
        bool ownershipRangesValid=true;
        // Snapshot capture uses every face in this exact order, and rejects
        // missing/empty faces instead of silently compacting the draw mapping.
        for(LLFace* face:mDrawFace) {
            if(!face || !face->getVertexBuffer() || !face->getGeomCount() ||
               !face->getIndicesCount() || face->getIndicesCount()%3 ||
               face->getIndicesCount()>firedodo_native::WaterSnapshot::maxIndices-ownershipIndices ||
               ownershipRanges.size()>=firedodo_native::WaterSnapshot::maxDraws) {
                ownershipRangesValid=false; break;
            }
            firedodo_native::WaterDraw range;
            range.firstIndex=static_cast<std::uint32_t>(ownershipIndices);
            range.indexCount=face->getIndicesCount(); ownershipIndices+=range.indexCount;
            ownershipRanges.push_back(range);
        }
        ownershipRangesValid=ownershipRangesValid && firedodo_native::validWaterGLDrawRanges(ownershipRanges);
        const auto drawOwnership=[&](const auto& bindRange) {
            if(!ownershipRangesValid || mDrawFace.size()!=ownershipRanges.size()) return false;
            std::size_t drawIndex=0;
            for(LLFace* face:mDrawFace) {
                if(!face || !face->getVertexBuffer() || !face->getGeomCount() ||
                   face->getIndicesCount()!=ownershipRanges[drawIndex].indexCount || !bindRange(drawIndex)) return false;
                face->getVertexBuffer()->setBuffer();
                face->getVertexBuffer()->drawRangeFast(LLRender::TRIANGLES,face->getGeomIndex(),
                    face->getGeomIndex()+face->getGeomCount()-1,
                    face->getIndicesCount(),face->getIndicesStart());
                ++drawIndex;
            }
            return true;
        };
        try { vertexCaptured=termReplay && vertexCountValid &&
            termReplay->captureVertices(expectedVertices,drawReplay,vertexObservations); }
        catch(const std::exception&) { vertexObservations.clear(); }
        GLint subpixelBits=0; glGetIntegerv(GL_SUBPIXEL_BITS,&subpixelBits);
        LL_INFOS("Firedodo") << "NativeWaterVertexCapture v1 frame=" << water_color_reference.frame
            << " countValid=" << vertexCountValid << " expectedVertices=" << expectedVertices
            << " countReason=" << vertexCountReason << " rejectedDrawVertices=" << rejectedDrawVertices
            << " complete=" << vertexCaptured << " emittedVertices=" << vertexObservations.size()
            << " reportedSubpixelBits=" << subpixelBits << " bound=" << firedodo_native::waterVertexProbeBound
            << " source=private-linked-original-vertex-shaders compilerPerturbationNotExcluded=1"
            << " productionProgramUnmodified=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
        firedodo_native::WaterReflectionProbeSchedule reflectionSchedule;
        const auto observe=[&](const firedodo_native::WaterColorErrorPixel& point,int region,
            firedodo_native::WaterProductionTermObservation& observation)
        {
            if(!termReplay) return false;
            const bool reflectionAttempt=reflectionSchedule.begin(region,point.x,point.y);
            const bool observed=termReplay->observe(point.x,point.y,drawReplay,observation);
            if(observed) termReplay->observeRawRaster(point.x,point.y,drawReplay,observation.rawRaster);
            if(observed && ownershipRangesValid)
                termReplay->observeOwnership(point.x,point.y,ownershipRanges,drawOwnership,observation.glOwnership);
            if(observed) {
                firedodo_native::WaterFragmentOwnership glOwner;
                const bool admitted=firedodo_native::admitWaterGLFragmentOwnership(observation.glOwnership,
                    observation.rawRaster,observation.color,point.x,point.y,glOwner);
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterGLFragmentOwnership v1 frame=" << water_color_reference.frame
                    << " pixel=" << point.x << ',' << point.y
                    << " mappingValid=" << ownershipRangesValid << " complete=" << observation.glOwnership.complete
                    << " accepted=" << admitted << " globalPrimitive=" << glOwner.primitive
                    << " draw=" << glOwner.draw << " localPrimitive=" << glOwner.localPrimitive
                    << " packet=" << observation.glOwnership.packet[0] << ',' << observation.glOwnership.packet[1]
                    << ',' << observation.glOwnership.packet[2] << ',' << observation.glOwnership.packet[3]
                    << " storageFormat=" << observation.glOwnership.storageFormat
                    << " storedCloneRGBA=" << observation.glOwnership.storedColor[0] << ',' << observation.glOwnership.storedColor[1]
                    << ',' << observation.glOwnership.storedColor[2] << ',' << observation.glOwnership.storedColor[3]
                    << " originalRGBA=" << observation.glOwnership.originalColor[0] << ',' << observation.glOwnership.originalColor[1]
                    << ',' << observation.glOwnership.originalColor[2] << ',' << observation.glOwnership.originalColor[3]
                    << " passes=4 exactCloneRGBAReferencePositionGated=1"
                    << " exactOriginalStoredRGBAGated=1 storageConversion=private-one-pixel-GPU-blit"
                    << " source=private-fragment-gl_PrimitiveID drawMapping=original-indexed-triangle-order"
                    << " originalGLExecutionUnobserved=1 compilerPerturbationNotExcluded=1"
                    << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            }
            if(observed) termReplay->observeInterpolation(point.x,point.y,drawReplay,observation.interpolation);
            if(observed && reflectionAttempt) {
                termReplay->observeReflection(point.x,point.y,drawReplay,observation.reflection);
            }
            if(firedodo_native::waterReflectionProbeSlot(region)>=0)
                LL_INFOS("Firedodo") << "NativeWaterReflectionGLSchedule v2 frame=" << water_color_reference.frame
                    << " region=" << region << " pixel=" << point.x << ',' << point.y
                    << " scheduled=" << reflectionAttempt << " baseObserved=" << observed
                    << " providerComplete=" << observation.reflection.valid()
                    << " attempts=" << reflectionSchedule.attempts()
                    << " pointBound=2 glPassesPerPoint=15 nativePassesPerPoint=3 fixedWorstResidualRoles=1 failedSlotNotReplaced=1"
                    << " diagnosticOnly=1 productionAccepted=0 no-replacement no-present" << LL_ENDL;
            if(observed) termReplay->observeReconstruction(point.x,point.y,drawReplay,observation.reconstruction);
            if(observed) {
                LLRenderTarget* shadowTarget=gPipeline.getSunShadowTarget(0);
                termReplay->observeShadow(point.x,point.y,drawReplay,observation.shadow,
                    shadowTarget?shadowTarget->getDepth():0,shadowTarget?shadowTarget->getWidth():0,
                    shadowTarget?shadowTarget->getHeight():0);
            }
            if(observed && vertexCaptured && observation.reconstruction.coordinatesComplete) {
                std::array<float,4> cloneColor{},cloneReference{};
                const bool cloneComplete=termReplay->observeVertexClone(point.x,point.y,drawReplay,cloneColor,cloneReference);
                float colorError=0,referenceError=0;
                for(unsigned c=0;c<3;++c) {
                    colorError=std::max(colorError,std::abs(cloneColor[c]-observation.color[c]));
                    referenceError=std::max(referenceError,
                        std::abs(cloneReference[c]-observation.reconstruction.coordinates[0][c])); }
                const bool cloneAccepted=cloneComplete && colorError==0 && referenceError==0;
                bool rasterValid=observation.reconstruction.valid() && observation.reconstruction.rasterPositionComplete;
                for(unsigned c=0;c<3;++c)
                    rasterValid=rasterValid && observation.reconstruction.color[c]==observation.color[c];
                LL_INFOS("Firedodo") << "NativeWaterVertexCloneGate v1 frame=" << water_color_reference.frame
                    << " pixel=" << point.x << ',' << point.y << " complete=" << cloneComplete
                    << " colorError=" << colorError << " referenceError=" << referenceError << " accepted=" << cloneAccepted
                    << " originalProgramVertexValuesUnobserved=1 failedProbeIsNotAgreement=1 diagnosticOnly=1" << LL_ENDL;
                std::size_t loggedPrimitive=std::numeric_limits<std::size_t>::max();
                const int bitModels[3]={-1,8,subpixelBits};
                if(cloneAccepted) for(unsigned modelIndex=0;modelIndex<3;++modelIndex) {
                    if(modelIndex==2 && subpixelBits==8) continue;
                    const int bits=bitModels[modelIndex];
                    const auto model=firedodo_native::waterVertexInterpolationModel(vertexObservations,
                        water_color_reference.width,water_color_reference.height,point.x,point.y,bits);
                    double refError=0,uvError=0;
                    if(model.complete) {
                        if(modelIndex==1 && loggedPrimitive==model.primitive) {
                            observation.vertexTriangle.primitive=model.primitive;
                            observation.vertexTriangle.emittedCount=vertexObservations.size();
                            for(unsigned v=0;v<3;++v) observation.vertexTriangle.vertices[v]=vertexObservations[model.primitive*3+v];
                            observation.vertexTriangle.complete=true;
                        }
                        for(unsigned c=0;c<3;++c) refError=std::max(refError,
                            std::abs(model.reference[c]-double(cloneReference[c])));
                        for(unsigned c=0;c<2;++c) uvError=std::max(uvError,
                            std::abs(model.uv[c]-double(observation.reconstruction.coordinates[1][c+2])));
                        if(loggedPrimitive!=model.primitive) {
                            loggedPrimitive=model.primitive;
                            for(unsigned vertex=0;vertex<3;++vertex) {
                                const auto& value=vertexObservations[model.primitive*3+vertex];
                                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterVertexValue v1 frame="
                                    << water_color_reference.frame << " pixel=" << point.x << ',' << point.y
                                    << " primitive=" << model.primitive << " vertex=" << vertex << " clip="
                                    << value.clip[0] << ',' << value.clip[1] << ',' << value.clip[2] << ',' << value.clip[3]
                                    << " reference=" << value.reference[0] << ',' << value.reference[1] << ','
                                    << value.reference[2] << ',' << value.reference[3]
                                    << " source=private-feedback-link originalProgramVertexValuesUnobserved=1 diagnosticOnly=1"
                                    << std::setprecision(6) << LL_ENDL;
                            }
                        }
                    }
                    LL_INFOS("Firedodo") << std::setprecision(12) << "NativeWaterVertexRasterModel v1 frame="
                        << water_color_reference.frame << " pixel=" << point.x << ',' << point.y
                        << " fractionalBits=" << bits << " complete=" << model.complete << " matches=" << model.matches
                        << " primitive=" << model.primitive << " reference=" << model.reference[0] << ','
                        << model.reference[1] << ',' << model.reference[2] << " uv=" << model.uv[0] << ',' << model.uv[1]
                        << " maxReferenceError=" << refError << " maxUvError=" << uvError << " errorsValid=" << model.complete
                        << " modelReciprocalW=" << model.reciprocalW
                        << " observedGLReciprocalW=" << observation.reconstruction.rasterPosition[3]
                        << " rasterPositionValid=" << observation.reconstruction.rasterPositionComplete
                        << " denominatorErrorValid=" << (model.complete && rasterValid)
                        << " reciprocalWModelMinusGL=" << (model.reciprocalW-double(observation.reconstruction.rasterPosition[3]))
                        << " unsupportedIsNotAgreement=1 cpuHypothesisNotHardwareOracle=1 reportedBitsNotExactSetup=1"
                        << " nativeVertexOutputsUnobserved=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
            return observed;
        };
        const auto depth=[&](const firedodo_native::WaterColorErrorPixel& point,
            firedodo_native::WaterLiteralDepthObservation& observation) {
            return termReplay && termReplay->observeLiteralDepth(point.x,point.y,drawReplay,observation);
        };
        const auto normal=[&](const firedodo_native::WaterColorErrorPixel& point,
            const firedodo_native::WaterNormalControlSource& source,const firedodo_native::WaterExplicitInputs& inputs,
            firedodo_native::WaterExplicitSamples& samples) {
            return termReplay && termReplay->observeLiteralNormal(point.x,point.y,drawReplay,source,inputs,samples);
        };
        if(termReplay) FiredodoRenderBridge::getInstance().compareNativeWaterColor(water_color_reference,
            observe,depth,normal,false,{}, {}, {},normal_quad_requested,normal_survey_requested);
        else FiredodoRenderBridge::getInstance().compareNativeWaterColor(water_color_reference,
            {}, {}, {},false,{}, {}, {},normal_quad_requested,normal_survey_requested);
    }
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
        firedodo_water_exclusion_capture::afterFace(*face);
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

void LLDrawPoolWater::captureNativeWaterSnapshot(
    const firedodo_native::WaterParameters& parameters,
    const firedodo_native::WaterFrameView* view,std::uint32_t shaderProgram,
    bool nativeRequested,
    bool sceneCaptureRequested,bool sceneNativeRequested,bool opticsRequested,
    bool lightingCaptureRequested,bool lightingNativeRequested,bool probeCaptureRequested,
    bool probeNativeRequested,bool probeVolumeCaptureRequested,bool localProbeCaptureRequested,
    bool localProbeNativeRequested,bool probeSelectionNativeRequested,
    bool probeParallaxNativeRequested,bool irradianceCaptureRequested,
    bool irradianceNativeRequested,bool shadowCaptureRequested,bool shadowNativeRequested,
    bool contactShadowNativeRequested,
    bool presentRequested,
    bool multiLayerWaterRequested)
{
#if !LL_WINDOWS
    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterCaptureOnce",false);
    firedodo_native::GLCaptureErrors captureErrors(parameters.productionOptics &&
        parameters.comparisonColorPrecision!=firedodo_native::WaterColorPrecision::Unspecified);
    const auto glBoundary=[&](const char* stage,const char* operation) {
        return captureErrors.checkpoint(stage,operation,[]{return glGetError();});
    };
    glBoundary("capture","entry-pending");
    if(nativeRequested) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterOnce",false);
    if(sceneCaptureRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterSceneCaptureOnce",false);
    if(sceneNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterSceneOnce",false);
    if(opticsRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterOpticsOnce",false);
    if(lightingCaptureRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterLightingCaptureOnce",false);
    if(lightingNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterLightingOnce",false);
    if(probeCaptureRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterProbeCaptureOnce",false);
    if(probeNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterProbeOnce",false);
    if(probeVolumeCaptureRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterProbeVolumeCaptureOnce",false);
    if(localProbeCaptureRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterLocalProbeCaptureOnce",false);
    if(localProbeNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterLocalProbeOnce",false);
    if(probeSelectionNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterProbeSelectionOnce",false);
    if(probeParallaxNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterProbeParallaxOnce",false);
    if(irradianceCaptureRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterIrradianceCaptureOnce",false);
    if(irradianceNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterIrradianceOnce",false);
    if(shadowCaptureRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterShadowCaptureOnce",false);
    if(shadowNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterShadowOnce",false);
    if(contactShadowNativeRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterContactShadowOnce",false);
    if(presentRequested)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeWaterPresentOnce",false);
    if(multiLayerWaterRequested)
    {
        GLboolean depthWrite=GL_FALSE;
        GLint depthFunction=0;
        const GLboolean depthEnabled=glIsEnabled(GL_DEPTH_TEST);
        const GLboolean blendEnabled=glIsEnabled(GL_BLEND);
        glGetBooleanv(GL_DEPTH_WRITEMASK,&depthWrite);
        glGetIntegerv(GL_DEPTH_FUNC,&depthFunction);
        if(!glBoundary("raster-policy","effective-water-depth-and-blend") ||
           depthEnabled!=GL_TRUE || depthWrite!=GL_TRUE || depthFunction!=GL_LEQUAL ||
           blendEnabled!=GL_FALSE)
        {
            const char* reason="unsupported-effective-water-depth-or-blend-policy";
            LL_WARNS("Firedodo") << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce water rejected reason="
                << reason << " depthEnabled=" << unsigned(depthEnabled)
                << " depthWrite=" << unsigned(depthWrite) << " depthFunction=" << depthFunction
                << " blendEnabled=" << unsigned(blendEnabled) << LL_ENDL;
            FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(reason);
            return;
        }
    }
    struct DrawStorage
    {
        std::vector<firedodo_native::WaterVertex> vertices;
        std::vector<std::uint32_t> indices;
        LLVertexBuffer* buffer=nullptr;
        bool edge=false;
    };
    std::vector<DrawStorage> storage;
    std::vector<firedodo_native::SkyTextureSnapshot> normalTextures;
    auto check=firedodo_native::WaterCheck::Ready;
    try
    {
        storage.reserve(mDrawFace.size());
        for(LLFace* face:mDrawFace)
        {
            if(!face || !face->getVertexBuffer() || !face->getGeomCount() ||
               !face->getIndicesCount())
            {
                check=firedodo_native::WaterCheck::Missing; break;
            }
            DrawStorage owned;
            owned.buffer=face->getVertexBuffer();
            const auto* water=static_cast<const LLVOWater*>(face->getViewerObject());
            owned.edge=water && water->getIsEdgePatch();
            const U32 firstVertex=face->getGeomIndex();
            const U32 vertexCount=face->getGeomCount();
            const U32 indexCount=face->getIndicesCount();
            owned.vertices.resize(vertexCount); owned.indices.resize(indexCount);
            LLStrider<LLVector3> position,normal;
            LLStrider<LLVector2> uv;
            LLStrider<U16> indices;
            const bool mapped=owned.buffer->getVertexStrider(position,firstVertex,vertexCount) &&
                owned.buffer->getNormalStrider(normal,firstVertex,vertexCount) &&
                owned.buffer->getTexCoord0Strider(uv,firstVertex,vertexCount) &&
                owned.buffer->getIndexStrider(indices,face->getIndicesStart(),indexCount);
            if(!mapped)
            {
                owned.buffer->unmapBuffer(); check=firedodo_native::WaterCheck::Missing; break;
            }
            for(U32 vertex=0;vertex<vertexCount;++vertex)
            {
                auto& output=owned.vertices[vertex];
                output.position={{position[vertex].mV[0],position[vertex].mV[1],
                    position[vertex].mV[2]}};
                output.normal={{normal[vertex].mV[0],normal[vertex].mV[1],
                    normal[vertex].mV[2]}};
                output.uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
            }
            for(U32 index=0;index<indexCount;++index)
            {
                const U32 value=indices[index];
                if(value<firstVertex || value>=firstVertex+vertexCount)
                {
                    check=firedodo_native::WaterCheck::InvalidData; break;
                }
                owned.indices[index]=value-firstVertex;
            }
            owned.buffer->unmapBuffer();
            if(check!=firedodo_native::WaterCheck::Ready) break;
            storage.push_back(std::move(owned));
        }

        std::vector<GLuint> names;
        names.reserve(2); normalTextures.reserve(2);
        const unsigned normalCount=parameters.underwater?1u:2u;
        for(unsigned imageIndex=0;imageIndex<normalCount;++imageIndex)
        {
            const auto& image=mWaterNormp[imageIndex];
            if(image.isNull()) continue;
            const GLuint name=image->getTexName();
            if(!name) { check=firedodo_native::WaterCheck::Missing; break; }
            if(std::find(names.begin(),names.end(),name)!=names.end()) continue;
            struct TextureApi
            {
                decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                void glGetIntegerv(GLenum query,GLint* value) { ::glGetIntegerv(query,value); }
                void glActiveTexture(GLenum value) { ::glActiveTexture(value); }
                GLint glGetUniformLocation(GLuint program,const char* uniform) { return ::glGetUniformLocation(program,uniform); }
                void glGetUniformiv(GLuint program,GLint location,GLint* value) { ::glGetUniformiv(program,location,value); }
                GLenum glGetError() { return ::glGetError(); }
            } api;
            firedodo_native::SkyTextureSnapshot texture;
            std::string diagnostic,bindingDiagnostic;
            const char* role=names.empty()?"bumpMap":"bumpMap2";
            const bool bindingReady=firedodo_native::resolveWaterNormalBinding(
                api,shaderProgram,role,name,bindingDiagnostic);
            const auto textureCheck=bindingReady?firedodo_native::captureSkyTexture2D(api,name,0,gGLManager.mHasAnisotropic,
                firedodo_native::SkyTextureRole::Environment,
                static_cast<std::uint64_t>(name),texture,&diagnostic):firedodo_native::SkyTextureCheck::Unsupported;
            LL_INFOS("Firedodo") << "NativeWaterNormalSampling v1 complete="
                << (textureCheck==firedodo_native::SkyTextureCheck::Ready)
                << " frame=" << LLFrameTimer::getFrameCount()
                << " check=" << static_cast<unsigned>(textureCheck)
                << " normalMipEnabled=" << parameters.normalMips
                << " anisotropyQueried=" << gGLManager.mHasAnisotropic
                << " capturedMips=" << texture.mips.size()
                << " capturedFilter=" << static_cast<unsigned>(texture.filter)
                << bindingDiagnostic << ' ' << diagnostic
                << " unsupportedIsNotAgreement=1 productionStateUnmodified=1" << LL_ENDL;
            if(textureCheck!=firedodo_native::SkyTextureCheck::Ready)
            {
                check=static_cast<firedodo_native::WaterCheck>(textureCheck); break;
            }
            names.push_back(name); normalTextures.push_back(std::move(texture));
        }
        // The common descriptor bank has two normal slots, while the actual
        // underwater program samples only bumpMap. Own that image in both
        // slots without inspecting the inactive bumpMap2 binding.
        if(parameters.underwater && normalTextures.size()==1)
            normalTextures.push_back(normalTextures.front());
    }
    catch(const std::exception&)
    {
        check=firedodo_native::WaterCheck::Limit;
    }

    static firedodo_native::WaterSnapshot snapshot;
    static firedodo_native::Id epoch=0;
    const auto frame=static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount());
    if(check==firedodo_native::WaterCheck::Ready)
    {
        std::vector<firedodo_native::WaterDrawSource> sources;
        sources.reserve(storage.size());
        for(const auto& owned:storage)
        {
            firedodo_native::WaterDrawSource source;
            source.resource=static_cast<firedodo_native::Id>(
                reinterpret_cast<std::uintptr_t>(owned.buffer));
            source.revision=(static_cast<firedodo_native::Id>(owned.buffer->getTypeMask())<<32) ^
                (static_cast<firedodo_native::Id>(owned.vertices.size())<<16) ^
                owned.indices.size();
            if(!source.revision) source.revision=1;
            source.vertices=owned.vertices.data(); source.vertexCount=owned.vertices.size();
            source.indices=owned.indices.data(); source.indexCount=owned.indices.size();
            source.edge=owned.edge; sources.push_back(source);
        }
        firedodo_native::WaterIdentity identity;
        identity.frame=frame; identity.epoch=++epoch;
        identity.resource=static_cast<firedodo_native::Id>(
            reinterpret_cast<std::uintptr_t>(this));
        identity.revision=frame;
        try
        {
            check=snapshot.capture(identity,sources.data(),sources.size(),normalTextures.data(),
                normalTextures.size(),parameters);
        }
        catch(const std::exception&)
        {
            snapshot.clear(); check=firedodo_native::WaterCheck::Limit;
        }
    }
    else snapshot.clear();

    std::uint64_t geometryHash=1469598103934665603ull;
    const auto hashBytes=[](std::uint64_t& hash,const void* data,std::size_t count)
    {
        const auto* bytes=static_cast<const std::uint8_t*>(data);
        for(std::size_t index=0;index<count;++index)
            { hash^=bytes[index]; hash*=1099511628211ull; }
    };
    if(snapshot.ready())
    {
        hashBytes(geometryHash,snapshot.vertices().data(),
            snapshot.vertices().size()*sizeof(snapshot.vertices()[0]));
        hashBytes(geometryHash,snapshot.indices().data(),
            snapshot.indices().size()*sizeof(snapshot.indices()[0]));
    }
    std::uint64_t textureHash=1469598103934665603ull;
    for(const auto& texture:snapshot.normalTextures())
    {
        const auto revision=firedodo_native::skyTextureContentRevision(texture);
        hashBytes(textureHash,&revision,sizeof(revision));
    }
    std::size_t edgeDraws=0;
    for(const auto& draw:snapshot.draws()) if(draw.edge) ++edgeDraws;

    firedodo_native::WaterSceneInputSnapshot sceneSnapshot;
    firedodo_native::WaterSceneSampling nativeSceneSampling;
    bool nativeSceneSamplingCaptured=false;
    auto sceneCheck=firedodo_native::WaterSceneCheck::Missing;
    std::uint64_t sceneColorHash=1469598103934665603ull;
    std::uint64_t sceneDepthHash=1469598103934665603ull;
    std::uint64_t exclusionHash=1469598103934665603ull;
    if(sceneCaptureRequested && snapshot.ready())
    {
        gGL.flush();
        glBoundary("scene","gGL.flush/entry");
        struct ReadApi
        {
            void glBindBuffer(GLenum target,GLuint name) { ::glBindBuffer(target,name); }
            void glBindFramebuffer(GLenum target,GLuint name) { ::glBindFramebuffer(target,name); }
        } api;
        struct ShaderDepthApi
        {
#define FIREDODO_SHADER_DEPTH_ENTRY(type,name) decltype(::name) name=::name;
            FIREDODO_WATER_REPLAY_GL(FIREDODO_SHADER_DEPTH_ENTRY)
            FIREDODO_SHADER_DEPTH_EXTRA_GL(FIREDODO_SHADER_DEPTH_ENTRY)
#undef FIREDODO_SHADER_DEPTH_ENTRY
        } shaderDepthApi;
        int colorWidth=static_cast<int>(gPipeline.mWaterDis.getWidth());
        int colorHeight=static_cast<int>(gPipeline.mWaterDis.getHeight());
        int depthWidth=colorWidth,depthHeight=colorHeight;
        int exclusionWidth=static_cast<int>(gPipeline.mWaterExclusionMask.getWidth());
        int exclusionHeight=static_cast<int>(gPipeline.mWaterExclusionMask.getHeight());
        firedodo_native::WaterSceneSampling sampling;
        std::string samplingDiagnostic;
        struct SamplingApi
        {
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
            decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
            void glGetIntegerv(GLenum name,GLint* value) { ::glGetIntegerv(name,value); }
            void glActiveTexture(GLenum value) { ::glActiveTexture(value); }
            GLint glGetUniformLocation(GLuint program,const char* name) { return ::glGetUniformLocation(program,name); }
            void glGetUniformiv(GLuint program,GLint location,GLint* value) { ::glGetUniformiv(program,location,value); }
            void glGetTexParameteriv(GLenum target,GLenum name,GLint* value) { ::glGetTexParameteriv(target,name,value); }
            void glGetTexParameterfv(GLenum target,GLenum name,GLfloat* value) { ::glGetTexParameterfv(target,name,value); }
            GLenum glGetError() { return ::glGetError(); }
        } samplingApi;
        const std::array<std::uint32_t,3> sceneTextures={{gPipeline.mWaterDis.getTexture(),
            gPipeline.mWaterDis.getDepth(),gPipeline.mWaterExclusionMask.getTexture()}};
        const bool samplingCaptured=!parameters.productionOptics || (parameters.underwater?
            firedodo_native::captureWaterUnderwaterSceneSampling(samplingApi,shaderProgram,
                sceneTextures,sampling,samplingDiagnostic):
            firedodo_native::captureWaterSceneSampling(samplingApi,shaderProgram,
                sceneTextures,sampling,samplingDiagnostic));
        LL_INFOS("Firedodo") << "NativeWaterSceneSampling v1 frame=" << frame
            << " enabled=" << parameters.productionOptics << " underwater=" << parameters.underwater
            << " depthUnused=" << sampling.depthUnused << " complete=" << samplingCaptured << samplingDiagnostic
            << " productionStateUnmodified=1" << LL_ENDL;
        nativeSceneSampling=sampling;
        nativeSceneSamplingCaptured=samplingCaptured && sampling.captured;
        if(!multiLayerWaterRequested)
        {
            std::vector<float> color,depth,exclusion;
            const bool shaderDepthTransfer=parameters.productionOptics &&
                parameters.comparisonColorPrecision!=firedodo_native::WaterColorPrecision::Unspecified;
            std::size_t depthTransferChanged=0;
            float depthTransferMaximum=0;
            const auto captureSceneDepth=[&] {
                if(!shaderDepthTransfer) return firedodo_alpha_capture::readDepth(api,depthWidth,depthHeight,
                    gPipeline.mWaterDis.getDepth(),depth);
                std::vector<float> legacy;
                int legacyWidth=depthWidth,legacyHeight=depthHeight;
                if(!firedodo_alpha_capture::readDepth(api,legacyWidth,legacyHeight,gPipeline.mWaterDis.getDepth(),legacy) ||
                   !glBoundary("scene-depth","legacy-readDepth-and-restore") ||
                   !firedodo_alpha_capture::readShaderDepth(shaderDepthApi,depthWidth,depthHeight,gPipeline.mWaterDis.getDepth(),depth) ||
                   !glBoundary("scene-depth","readShaderDepth-and-restore") ||
                   legacyWidth!=depthWidth || legacyHeight!=depthHeight || legacy.size()!=depth.size()) return false;
                for(std::size_t pixel=0;pixel<depth.size();++pixel) {
                    if(!std::isfinite(legacy[pixel])) return false;
                    depthTransferChanged+=legacy[pixel]!=depth[pixel];
                    depthTransferMaximum=std::max(depthTransferMaximum,std::abs(depth[pixel]-legacy[pixel]));
                }
                return true;
            };
            const bool captured=samplingCaptured && firedodo_alpha_capture::readRGBA(api,colorWidth,colorHeight,
                    gPipeline.mWaterDis.getTexture(),color) &&
                glBoundary("scene-color","readRGBA-and-restore") &&
                captureSceneDepth() &&
                firedodo_alpha_capture::readRed(api,exclusionWidth,exclusionHeight,
                    gPipeline.mWaterExclusionMask.getTexture(),exclusion) &&
                glBoundary("scene-exclusion","readRed-and-restore") &&
                colorWidth==depthWidth && colorHeight==depthHeight &&
                colorWidth==exclusionWidth && colorHeight==exclusionHeight;
            if(captured)
            {
                try
                {
                    sceneCheck=sceneSnapshot.capture(frame,frame,
                        static_cast<std::uint32_t>(colorWidth),
                        static_cast<std::uint32_t>(colorHeight),std::move(color),
                        std::move(depth),std::move(exclusion),sampling);
                }
                catch(const std::exception&)
                {
                    sceneSnapshot.clear(); sceneCheck=firedodo_native::WaterSceneCheck::Limit;
                }
            }
            else sceneSnapshot.clear();
            if(sceneSnapshot.ready())
            {
                hashBytes(sceneColorHash,sceneSnapshot.color().data(),
                    sceneSnapshot.color().size()*sizeof(float));
                hashBytes(sceneDepthHash,sceneSnapshot.depth().data(),
                    sceneSnapshot.depth().size()*sizeof(float));
                hashBytes(exclusionHash,sceneSnapshot.exclusion().data(),
                    sceneSnapshot.exclusion().size()*sizeof(float));
            }
            LL_INFOS("Firedodo") << "NativeWaterSceneCapture v1 complete="
                << sceneSnapshot.ready() << " frame=" << frame
                << " check=" << static_cast<unsigned>(sceneCheck)
                << " extent=" << sceneSnapshot.width() << 'x' << sceneSnapshot.height()
                << " colorValues=" << sceneSnapshot.color().size()
                << " depthValues=" << sceneSnapshot.depth().size()
                << " exclusionValues=" << sceneSnapshot.exclusion().size()
                << " depthTransfer=" << (shaderDepthTransfer?"gl-texelFetch-private-R32F":"legacy-GL-float-readback")
                << " depthTransferLegacyChanged=" << depthTransferChanged
                << " depthTransferLegacyMax=" << depthTransferMaximum
                << " colorHash=0x" << std::hex << sceneColorHash
                << " depthHash=0x" << sceneDepthHash << " exclusionHash=0x"
                << exclusionHash << std::dec
                << " coordinateOrigin=bottom-left nativeSubmission="
                << (sceneNativeRequested || opticsRequested || lightingNativeRequested ||
                    probeNativeRequested || localProbeNativeRequested || probeSelectionNativeRequested ||
                    shadowNativeRequested || contactShadowNativeRequested)
                << LL_ENDL;
        }
        else
        {
            LL_INFOS("Firedodo") << "NativeWaterSceneCapture v2 frame=" << frame
                << " source=native-pre-water-checkpoint colorReadbacks=0 depthReadbacks=0 exclusionReadbacks=0"
                << " samplingOwned=" << nativeSceneSamplingCaptured << LL_ENDL;
        }
    }
    firedodo_native::WaterLightingSnapshot lightingSnapshot;
    const bool class2WaterRequested=multiLayerWaterRequested && !parameters.underwater &&
        !LLPipeline::sReflectionProbesEnabled;
    const bool nativeDefaultWater=multiLayerWaterRequested && !parameters.underwater && !class2WaterRequested &&
        FiredodoRenderBridge::getInstance().nativeTerrainSkyDefaultProbeInputsAvailable(frame);
    const bool nativeSceneProbeWater=nativeDefaultWater &&
        FiredodoRenderBridge::getInstance().nativeTerrainSkySceneProbeInputsAvailable(frame);
    firedodo_native::WaterProbeSnapshot cpuSkySnapshot;
    std::array<float,9> cpuSkyEnvironment{};float cpuSkyAmbiance=0;
    std::string cpuSkyDiagnostic;
    if(class2WaterRequested) {
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        firedodo_native::WaterProbeSnapshot frozen;
        if(!shader || shader->mProgramObject!=shaderProgram ||
           !FiredodoRenderBridge::getInstance().captureNativeWorldCpuSkyWater(
                frame,*shader,frozen,cpuSkyEnvironment,cpuSkyAmbiance,cpuSkyDiagnostic) ||
           cpuSkyEnvironment!=parameters.environmentTransform ||
           cpuSkySnapshot.capture(frame,snapshot.identity().revision,frozen.resource(),1,frozen.mips())!=
                firedodo_native::WaterProbeCheck::Ready) {
            FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(
                ("native-water-class2-cpu-sky:"+cpuSkyDiagnostic).c_str());
            return;
        }
    }
    auto lightingCheck=firedodo_native::WaterLightingCheck::Missing;
    if(lightingCaptureRequested && snapshot.ready())
    {
        glBoundary("lighting","entry-pending");
        firedodo_native::TerrainLightingParameters lighting;
        firedodo_native::WaterReflectionPolicy policy;
        static LLCachedControl<bool> autoAdjustLegacy(gSavedSettings,
            "RenderSkyAutoAdjustLegacy",false);
        policy.enabled=LLPipeline::sReflectionProbesEnabled;
        policy.class2CpuSky=class2WaterRequested;
        policy.radianceAvailable=class2WaterRequested?cpuSkySnapshot.ready():
            gPipeline.mReflectionMapManager.firedodoRadianceAvailable();
        policy.irradianceAvailable=!class2WaterRequested && gPipeline.mReflectionMapManager.firedodoIrradianceAvailable();
        policy.autoAdjustLegacy=autoAdjustLegacy;
        policy.level=static_cast<std::uint32_t>(
            std::max(0,gSavedSettings.getS32("RenderReflectionProbeLevel")));
        policy.detail=static_cast<std::uint32_t>(
            std::max(0,gSavedSettings.getS32("RenderReflectionProbeDetail")));
        policy.resolution=gPipeline.mReflectionMapManager.firedodoProbeResolution();
        policy.configuredCapacity=gSavedSettings.getU32("RenderReflectionProbeCount");
        policy.activeMaps=gPipeline.mReflectionMapManager.firedodoActiveMapCount();
        const LLSettingsSky::ptr_t sky=LLEnvironment::instance().getCurrentSky();
        policy.ambiance=class2WaterRequested?cpuSkyAmbiance:(sky?sky->getReflectionProbeAmbiance(autoAdjustLegacy):0.f);
        policy.maxProbeLod=class2WaterRequested?0.f:gPipeline.mReflectionMapManager.firedodoMaxProbeLOD();
        policy.maxLocalLightAmbiance=
            gSavedSettings.getF32("RenderReflectionProbeMaxLocalLightAmbiance");
        firedodo_native::WaterAtmosphereParameters productionAtmosphere;
        std::uint32_t optimizedWaterUniforms=0;
        std::string lightingDiagnostic;
        bool lightingInputs=FiredodoRenderBridge::getInstance().captureNativeLightingParameters(lighting);
        if(!lightingInputs) lightingDiagnostic="water-lighting-metadata-capture";
        if(!glBoundary("lighting","captureNativeLightingParameters"))
        {
            lightingInputs=false; lightingDiagnostic="water-lighting-metadata-gl-error";
        }
        if(lightingInputs && parameters.productionLighting)
        {
            // Capture only the linked production-water inputs; unused ambient
            // outputs may be optimized away by the actual OpenGL program.
            struct LightingApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            lightingInputs=firedodo_native::captureProductionWaterLighting(api,
                static_cast<std::uint32_t>(shaderProgram),lighting,productionAtmosphere,
                lightingDiagnostic,&optimizedWaterUniforms,glBoundary);
            if(!lightingInputs)
                LL_WARNS("Firedodo") << "NativeWaterLightingCapture production shader capture rejected reason="
                    << lightingDiagnostic << " noFallback=1" << LL_ENDL;
        }
        if(lightingInputs)
        {
            lightingCheck=lightingSnapshot.capture(frame,frame,lighting,policy,
                &parameters.environmentTransform,
                parameters.productionLighting?&productionAtmosphere:nullptr);
            if(!lightingSnapshot.ready()) lightingDiagnostic="water-lighting-snapshot-validation";
        }
        LL_INFOS("Firedodo") << "NativeWaterLightingCapture v1 complete="
            << lightingSnapshot.ready() << " frame=" << frame
            << " check=" << static_cast<unsigned>(lightingCheck)
            << " productionAtmosphereOwned=" << lightingSnapshot.hasProductionAtmosphere()
            << " optimizedUnusedUniformMask=" << optimizedWaterUniforms
            << " captureReason=" << (lightingSnapshot.ready()?"ready":
                (lightingDiagnostic.empty()?"not-captured":lightingDiagnostic))
            << " distanceMultiplier=" << lightingSnapshot.productionAtmosphere().distanceMultiplier
            << " hash=0x" << std::hex << lightingSnapshot.contentHash() << std::dec
            << " probesEnabled=" << policy.enabled << " probeLevel=" << policy.level
            << " probeDetail=" << policy.detail << " probeResolution=" << policy.resolution
            << " configuredCapacity=" << policy.configuredCapacity
            << " activeMaps=" << policy.activeMaps << " ambiance=" << policy.ambiance
            << " maxProbeLod=" << policy.maxProbeLod
            << " radianceAvailable=" << policy.radianceAvailable
            << " irradianceAvailable=" << policy.irradianceAvailable
            << " autoAdjustLegacy=" << policy.autoAdjustLegacy
            << " probeTexturesOwned=0 probeUniformsOwned=0 nativeSubmission="
            << (lightingNativeRequested || probeNativeRequested || localProbeNativeRequested ||
                probeSelectionNativeRequested || shadowNativeRequested ||
                contactShadowNativeRequested)
            << LL_ENDL;
    }
    firedodo_native::WaterShadowSnapshot shadowSnapshot;
    auto shadowCheck=firedodo_native::WaterShadowCheck::Missing;
    if(shadowCaptureRequested && snapshot.ready() &&
       (multiLayerWaterRequested?nativeSceneSamplingCaptured:sceneSnapshot.ready()))
    {
        gGL.flush();
        glBoundary("shadow","gGL.flush/entry");
        struct ShadowReadApi
        {
            void glBindBuffer(GLenum target,GLuint name) { ::glBindBuffer(target,name); }
        } api;
        std::array<firedodo_native::WaterShadowCascade,4> cascades{};
        std::array<firedodo_native::Extent,4> shadowExtents{};
        std::array<std::array<float,16>,4> matrices{};
        std::array<float,4> clip{};
        std::array<float,3> sunDirection{},moonDirection{};
        std::array<float,2> resolution{};
        std::array<float,16> projection{},inverseProjection{};
        std::size_t shadowDepthReadbacks=0;
        const bool nativeDirectionalDisabled=multiLayerWaterRequested && LLPipeline::RenderShadowDetail<=0;
        bool captured=shaderProgram!=0;
        for(unsigned cascade=0;captured && cascade<cascades.size();++cascade)
        {
            LLRenderTarget* target=gPipeline.getSunShadowTarget(cascade);
            int width=target?static_cast<int>(target->getWidth()):0;
            int height=target?static_cast<int>(target->getHeight()):0;
            std::vector<float> depth;
            // A disabled native generation owns neutral maps even when GL has
            // never allocated shadow targets. These extents are metadata only.
            if(nativeDirectionalDisabled) width=height=1;
            captured=nativeDirectionalDisabled || (target && width>0 && height>0);
            // Whole-scene water binds the already recorded native generation.
            // Only standalone comparison diagnostics retain GL depth images.
            if(captured && !multiLayerWaterRequested)
            {
                ++shadowDepthReadbacks;
                captured=firedodo_alpha_capture::readDepth(api,width,height,target->getDepth(),depth);
                captured=glBoundary("shadow-depth","readDepth-and-restore") && captured;
            }
            if(captured)
            {
                shadowExtents[cascade]={static_cast<std::uint32_t>(width),static_cast<std::uint32_t>(height)};
                cascades[cascade].width=static_cast<std::uint32_t>(width);
                cascades[cascade].height=static_cast<std::uint32_t>(height);
                cascades[cascade].depth=std::move(depth);
                std::array<float,16> matrixGl{};
                std::memcpy(matrixGl.data(),glm::value_ptr(gPipeline.mSunShadowMatrix[cascade]),
                    matrixGl.size()*sizeof(float));
                matrices[cascade]=firedodo_native::treeMatrixFromOpenGL(matrixGl);
            }
        }
        if(captured && nativeDirectionalDisabled)
        {
            // HAS_SUN_SHADOW is absent in this stock water permutation, so
            // its shadow-only uniforms may be optimized out. Retain the real
            // view projection while directional/contact sampling stays off.
            std::array<float,16> projectionGl{},inverseProjectionGl{};
            const glm::mat4 currentProjection=gGL.getProjectionMatrix();
            const glm::mat4 currentInverseProjection=glm::inverse(currentProjection);
            std::memcpy(projectionGl.data(),glm::value_ptr(currentProjection),sizeof(float)*16);
            std::memcpy(inverseProjectionGl.data(),glm::value_ptr(currentInverseProjection),sizeof(float)*16);
            projection=firedodo_native::treeMatrixFromOpenGL(projectionGl);
            inverseProjection=firedodo_native::treeMatrixFromOpenGL(inverseProjectionGl);
        }
        else
        {
            const GLint projectionLocation=captured?
                glGetUniformLocation(static_cast<GLuint>(shaderProgram),"projection_matrix"):-1;
            captured=glBoundary("shadow-uniform-location","projection_matrix") && captured;
            const GLint inverseProjectionLocation=captured?
                glGetUniformLocation(static_cast<GLuint>(shaderProgram),"inv_proj"):-1;
            captured=glBoundary("shadow-uniform-location","inv_proj") && captured;
            if(projectionLocation>=0 && inverseProjectionLocation>=0)
            {
                std::array<float,16> projectionGl{},inverseProjectionGl{};
                glGetUniformfv(static_cast<GLuint>(shaderProgram),projectionLocation,
                    projectionGl.data());
                captured=glBoundary("shadow-glGetUniformfv","projection_matrix") && captured;
                glGetUniformfv(static_cast<GLuint>(shaderProgram),inverseProjectionLocation,
                    inverseProjectionGl.data());
                captured=glBoundary("shadow-glGetUniformfv","inv_proj") && captured;
                projection=firedodo_native::treeMatrixFromOpenGL(projectionGl);
                inverseProjection=firedodo_native::treeMatrixFromOpenGL(inverseProjectionGl);
            }
            else captured=false;
        }
        if(captured)
        {
            std::memcpy(clip.data(),gPipeline.mSunClipPlanes.mV,clip.size()*sizeof(float));
            std::memcpy(sunDirection.data(),gPipeline.mTransformedSunDir.mV,
                sunDirection.size()*sizeof(float));
            std::memcpy(moonDirection.data(),gPipeline.mTransformedMoonDir.mV,
                moonDirection.size()*sizeof(float));
            resolution={{static_cast<float>(cascades[0].width),
                static_cast<float>(cascades[0].height)}};
            const float bias=LLPipeline::RenderShadowBias+
                LLPipeline::RenderShadowBiasError*
                std::fabs(LLViewerCamera::getInstance()->getOrigin().mV[2])/3000.f;
            try
            {
                if(multiLayerWaterRequested)
                    shadowCheck=shadowSnapshot.captureParameters(frame,frame,shadowExtents,matrices,
                        clip,sunDirection,moonDirection,resolution,bias,
                        LLPipeline::RenderShadowOffset,parameters.sunUp,
                        LLPipeline::RenderRTXContactShadows && !nativeDirectionalDisabled,
                        LLPipeline::RenderRTXReplaceShadows,
                        LLPipeline::RenderRTXShadowPenumbra,projection,inverseProjection);
                else
                    shadowCheck=shadowSnapshot.capture(frame,frame,std::move(cascades),matrices,
                        clip,sunDirection,moonDirection,resolution,bias,
                        LLPipeline::RenderShadowOffset,parameters.sunUp,
                        LLPipeline::RenderRTXContactShadows,LLPipeline::RenderRTXReplaceShadows,
                        LLPipeline::RenderRTXShadowPenumbra,projection,inverseProjection);
            }
            catch(const std::exception&)
            {
                shadowSnapshot.clear(); shadowCheck=firedodo_native::WaterShadowCheck::Limit;
            }
        }
        std::array<float,4> depthMin{{0.f,0.f,0.f,0.f}};
        std::array<float,4> depthMax{{0.f,0.f,0.f,0.f}};
        if(shadowSnapshot.hasDepth())
        {
            for(std::size_t cascade=0;cascade<shadowSnapshot.cascades().size();++cascade)
            {
                const auto& depth=shadowSnapshot.cascades()[cascade].depth;
                const auto range=std::minmax_element(depth.begin(),depth.end());
                depthMin[cascade]=*range.first; depthMax[cascade]=*range.second;
            }
        }
        LL_INFOS("Firedodo") << "NativeWaterShadowCapture v2 complete="
            << shadowSnapshot.ready() << " frame=" << frame
            << " check=" << static_cast<unsigned>(shadowCheck)
            << " hash=0x" << std::hex << shadowSnapshot.contentHash() << std::dec
            << " values=" << shadowSnapshot.valueCount()
            << " source=" << (multiLayerWaterRequested?"native-map-parameters":"owned-gl-depth-images")
            << " glShadowDepthReadbacks=" << shadowDepthReadbacks
            << " nativeDirectionalDisabled=" << nativeDirectionalDisabled
            << " projectionSource=" << (nativeDirectionalDisabled?"current-view":"linked-water-program")
            << " extents=";
        for(std::size_t cascade=0;cascade<shadowSnapshot.cascades().size();++cascade)
        {
            const auto& item=shadowSnapshot.cascades()[cascade];
            LL_CONT << (cascade?",":"") << item.width << 'x' << item.height;
            if(shadowSnapshot.hasDepth())
                LL_CONT << '[' << depthMin[cascade] << ',' << depthMax[cascade] << ']';
        }
        LL_CONT << " bias=" << shadowSnapshot.bias()
            << " offset=" << shadowSnapshot.offset()
            << " penumbra=" << shadowSnapshot.penumbra()
            << " sunUp=" << shadowSnapshot.sunUp()
            << " contactShadows=" << shadowSnapshot.contactShadows()
            << " replaceShadows=" << shadowSnapshot.replaceShadows()
            << " shadowDepthOwned=" << shadowSnapshot.hasDepth()
            << " matricesOwned=" << shadowSnapshot.ready()
            << " inverseProjectionOwned=" << shadowSnapshot.ready()
            << " sceneDepthOwned=" << sceneSnapshot.ready()
            << " sceneDepthHash=0x" << std::hex << sceneDepthHash << std::dec
            << " nativeSubmission="
            << (shadowNativeRequested || contactShadowNativeRequested || multiLayerWaterRequested) << LL_ENDL;
    }
    firedodo_native::WaterProbeSnapshot probeSnapshot;
    auto probeCheck=firedodo_native::WaterProbeCheck::Missing;
    if(class2WaterRequested) {
        probeSnapshot=std::move(cpuSkySnapshot);probeCheck=firedodo_native::WaterProbeCheck::Ready;
        LL_INFOS("Firedodo") << "NativeWaterCpuSkyCapture frame=" << frame
            << " ready=" << probeSnapshot.ready() << " cube=" << probeSnapshot.resource()
            << " faces=6 extent=64 mipCount=1 originalCPUBytes=1 skyImageReadbacks=0 probeImageReadbacks=0" << LL_ENDL;
    }
    if(probeCaptureRequested && snapshot.ready() && !class2WaterRequested && !nativeDefaultWater)
    {
        gGL.flush();
        glBoundary("default-radiance","gGL.flush/entry");
        struct ProbeApi
        {
            decltype(::glGetTextureSubImage) glGetTextureSubImage=::glGetTextureSubImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=
                ::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
        } api;
        const GLuint texture=gPipeline.mReflectionMapManager.firedodoRadianceTextureName();
        const U32 cubeCount=gPipeline.mReflectionMapManager.firedodoRadianceCubeCount();
        std::string diagnostic;
        try
        {
            probeCheck=firedodo_native::captureWaterDefaultRadiance(api,texture,
                gPipeline.mReflectionMapManager.firedodoProbeResolution(),cubeCount,
                frame,frame,probeSnapshot,&diagnostic,captureErrors.enabled()?&captureErrors:nullptr);
        }
        catch(const std::exception&)
        {
            probeSnapshot.clear(); probeCheck=firedodo_native::WaterProbeCheck::Limit;
            diagnostic="reason=exception";
        }
        LL_INFOS("Firedodo") << "NativeWaterProbeCapture v1 complete="
            << probeSnapshot.ready() << " frame=" << frame
            << " check=" << static_cast<unsigned>(probeCheck)
            << " hash=0x" << std::hex << probeSnapshot.contentHash() << std::dec
            << " cubeIndex=0 arrayCubes=" << probeSnapshot.arrayCubes()
            << " mips=" << probeSnapshot.mips().size()
            << " values=" << probeSnapshot.valueCount()
            << " extent=" << (probeSnapshot.mips().empty()?0:probeSnapshot.mips()[0].width)
            << 'x' << (probeSnapshot.mips().empty()?0:probeSnapshot.mips()[0].height)
            << " radianceTextureOwned=" << probeSnapshot.ready()
            << " probeUniformsOwned=0 localProbeElementsOwned=0 irradianceOwned=0"
            << " nativeSubmission=" << (probeNativeRequested || localProbeNativeRequested ||
                probeSelectionNativeRequested || probeParallaxNativeRequested ||
                irradianceNativeRequested)
            << ' ' << diagnostic << LL_ENDL;
    }
    firedodo_native::WaterProbeVolumeSnapshot probeVolumeSnapshot;
    auto probeVolumeCheck=firedodo_native::WaterProbeVolumeCheck::Missing;
    std::size_t probeBoxCount=0,probeManualCount=0,uniqueProbeCubes=0;
    if(probeVolumeCaptureRequested && snapshot.ready() && !class2WaterRequested)
    {
        const auto& source=gPipeline.mReflectionMapManager.firedodoProbeData();
        const S32 sourceCount=source.refmapCount;
        std::vector<firedodo_native::WaterProbeInfluence> influences;
        std::array<std::int32_t,firedodo_native::WaterProbeVolumeSnapshot::bucketCount> buckets{};
        const U32 cubeCount=gPipeline.mReflectionMapManager.firedodoRadianceCubeCount();
        std::vector<bool> seenCubes(cubeCount,false);
        if(sourceCount>0 && sourceCount<=static_cast<S32>(
            firedodo_native::WaterProbeVolumeSnapshot::maxInfluences))
        {
            influences.resize(static_cast<std::size_t>(sourceCount));
            for(S32 index=0;index<sourceCount;++index)
            {
                auto& target=influences[static_cast<std::size_t>(index)];
                std::memcpy(target.sphere.data(),source.refSphere[index].mV,
                    target.sphere.size()*sizeof(float));
                std::memcpy(target.parameters.data(),source.refParams[index].mV,
                    target.parameters.size()*sizeof(float));
                std::memcpy(target.index.data(),source.refIndex[index],
                    target.index.size()*sizeof(std::int32_t));
                if(target.index[3]<0)
                {
                    std::memcpy(target.box.data(),source.refBox[index].mMatrix,
                        target.box.size()*sizeof(float));
                    ++probeBoxCount;
                }
                if(target.index[3]!=0) ++probeManualCount;
                if(target.index[0]>=0 && static_cast<U32>(target.index[0])<cubeCount &&
                   !seenCubes[static_cast<std::size_t>(target.index[0])])
                {
                    seenCubes[static_cast<std::size_t>(target.index[0])]=true;
                    ++uniqueProbeCubes;
                }
                if(target.index[1]>=0 && target.index[2]>0 && target.index[2]<=64)
                {
                    const std::uint64_t first=static_cast<std::uint64_t>(target.index[1])*4ull;
                    const std::uint64_t last=first+static_cast<std::uint64_t>(target.index[2]);
                    if(last<=4096ull)
                        target.neighbors.assign(source.refNeighbor+first,source.refNeighbor+last);
                }
                else if(target.index[1]<0)
                {
                    target.index[2]=0;
                }
            }
            for(std::size_t index=0;index<buckets.size();++index)
                buckets[index]=source.refBucket[index][0];
        }
        try
        {
            probeVolumeCheck=probeVolumeSnapshot.capture(frame,frame,
                gPipeline.mReflectionMapManager.firedodoProbeUniformBufferName(),cubeCount,
                std::move(influences),buckets);
        }
        catch(const std::exception&)
        {
            probeVolumeSnapshot.clear();
            probeVolumeCheck=firedodo_native::WaterProbeVolumeCheck::Limit;
        }
        LL_INFOS("Firedodo") << "NativeWaterProbeVolumeCapture v1 complete="
            << probeVolumeSnapshot.ready() << " frame=" << frame
            << " check=" << static_cast<unsigned>(probeVolumeCheck)
            << " hash=0x" << std::hex << probeVolumeSnapshot.contentHash() << std::dec
            << " influences=" << probeVolumeSnapshot.influences().size()
            << " boxInfluences=" << probeBoxCount << " manualInfluences=" << probeManualCount
            << " neighborIndices=" << probeVolumeSnapshot.neighborCount()
            << " uniqueRadianceCubes=" << uniqueProbeCubes
            << " arrayCubes=" << probeVolumeSnapshot.arrayCubes()
            << " probeUniformsOwned=" << probeVolumeSnapshot.ready()
            << " localProbeElementsOwned=0 irradianceOwned=0 nativeSubmission="
            << (localProbeNativeRequested || probeSelectionNativeRequested ||
                probeParallaxNativeRequested || irradianceNativeRequested)
            << LL_ENDL;
    }
    firedodo_native::WaterProbeArraySnapshot localProbeSnapshot;
    auto localProbeCheck=firedodo_native::WaterProbeArrayCheck::Missing;
    if(nativeDefaultWater && !nativeSceneProbeWater && probeVolumeSnapshot.ready())
    {
        // The level-zero bank is empty. Observe its identity/shape without
        // reading any GL image; native publication admission is checked again
        // at recorder creation using the retained main-frame generation.
        localProbeCheck=localProbeSnapshot.captureEmpty(frame,frame,
            gPipeline.mReflectionMapManager.firedodoRadianceTextureName(),
            gPipeline.mReflectionMapManager.firedodoRadianceCubeCount());
        LL_INFOS("Firedodo") << "NativeWaterDefaultProbeCapture frame=" << frame
            << " nativeDefaults=1 probeImageImports=0 emptyLocalBank=" << localProbeSnapshot.emptyValidated()
            << " scopeChecked=1 sourceCube=0" << LL_ENDL;
    }
    if(localProbeCaptureRequested && probeVolumeSnapshot.ready() && !class2WaterRequested && !nativeDefaultWater)
    {
        std::array<bool,258> seen{}; std::vector<std::uint32_t> cubeIndices;
        for(const auto& influence:probeVolumeSnapshot.influences())
        {
            const std::int32_t cubeIndex=influence.index[0];
            if(cubeIndex>0 && cubeIndex<static_cast<std::int32_t>(seen.size()) &&
               !seen[static_cast<std::size_t>(cubeIndex)])
            {
                seen[static_cast<std::size_t>(cubeIndex)]=true;
                cubeIndices.push_back(static_cast<std::uint32_t>(cubeIndex));
            }
        }
        gGL.flush();
        struct ProbeApi
        {
            decltype(::glGetTextureSubImage) glGetTextureSubImage=::glGetTextureSubImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=
                ::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
        } api;
        std::string diagnostic;
        try
        {
            localProbeCheck=firedodo_native::captureWaterLocalRadiance(api,
                gPipeline.mReflectionMapManager.firedodoRadianceTextureName(),
                gPipeline.mReflectionMapManager.firedodoProbeResolution(),
                gPipeline.mReflectionMapManager.firedodoRadianceCubeCount(),cubeIndices,
                frame,frame,localProbeSnapshot,&diagnostic);
        }
        catch(const std::exception&)
        {
            localProbeSnapshot.clear(); localProbeCheck=firedodo_native::WaterProbeArrayCheck::Limit;
            diagnostic="reason=exception";
        }
        const auto& localCubes=localProbeSnapshot.cubes();
        LL_INFOS("Firedodo") << "NativeWaterLocalProbeCapture v1 complete="
            << localProbeSnapshot.ready() << " frame=" << frame
            << " check=" << static_cast<unsigned>(localProbeCheck)
            << " hash=0x" << std::hex << localProbeSnapshot.contentHash() << std::dec
            << " localProbeElements=" << localCubes.size()
            << " emptyLocalBankValidated=" << localProbeSnapshot.emptyValidated()
            << " mipsPerElement=" << (localCubes.empty()?0:localCubes[0].mips.size())
            << " values=" << localProbeSnapshot.valueCount()
            << " probeUniformsOwned=" << probeVolumeSnapshot.ready()
            << " localProbeElementsOwned=" << localCubes.size()
            << " irradianceOwned=0 nativeSubmission="
            << (localProbeNativeRequested || probeSelectionNativeRequested ||
                probeParallaxNativeRequested || irradianceNativeRequested)
            << ' ' << diagnostic << LL_ENDL;
    }
    firedodo_native::WaterIrradianceArraySnapshot irradianceSnapshot;
    auto irradianceCheck=firedodo_native::WaterIrradianceCheck::Missing;
    if(irradianceCaptureRequested && probeVolumeSnapshot.ready() && !class2WaterRequested && !nativeDefaultWater)
    {
        std::array<bool,258> seen{}; std::vector<std::uint32_t> cubeIndices;
        cubeIndices.push_back(0); seen[0]=true;
        for(const auto& influence:probeVolumeSnapshot.influences())
        {
            const std::int32_t cubeIndex=influence.index[0];
            if(cubeIndex>0 && cubeIndex<static_cast<std::int32_t>(seen.size()) &&
               !seen[static_cast<std::size_t>(cubeIndex)])
            {
                seen[static_cast<std::size_t>(cubeIndex)]=true;
                cubeIndices.push_back(static_cast<std::uint32_t>(cubeIndex));
            }
        }
        gGL.flush();
        struct IrradianceApi
        {
            decltype(::glGetTextureSubImage) glGetTextureSubImage=::glGetTextureSubImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=
                ::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
        } api;
        std::string diagnostic;
        try
        {
            irradianceCheck=firedodo_native::captureWaterIrradiance(api,
                gPipeline.mReflectionMapManager.firedodoIrradianceTextureName(),
                gPipeline.mReflectionMapManager.firedodoIrradianceResolution(),
                gPipeline.mReflectionMapManager.firedodoIrradianceCubeCount(),cubeIndices,
                frame,frame,irradianceSnapshot,&diagnostic);
        }
        catch(const std::exception&)
        {
            irradianceSnapshot.clear(); irradianceCheck=firedodo_native::WaterIrradianceCheck::Limit;
            diagnostic="reason=exception";
        }
        const auto& cubes=irradianceSnapshot.cubes();
        LL_INFOS("Firedodo") << "NativeWaterIrradianceCapture v1 complete="
            << irradianceSnapshot.ready() << " frame=" << frame
            << " check=" << static_cast<unsigned>(irradianceCheck)
            << " hash=0x" << std::hex << irradianceSnapshot.contentHash() << std::dec
            << " irradianceElements=" << cubes.size()
            << " values=" << irradianceSnapshot.valueCount()
            << " extent=" << (cubes.empty()?0:cubes[0].mips[0].width)
            << 'x' << (cubes.empty()?0:cubes[0].mips[0].height)
            << " probeUniformsOwned=" << probeVolumeSnapshot.ready()
            << " irradianceOwned=" << irradianceSnapshot.ready()
            << " nativeSubmission="
            << (irradianceNativeRequested || shadowNativeRequested) << ' '
            << diagnostic << LL_ENDL;
    }
    LL_INFOS("Firedodo") << "NativeWaterCapture v1 complete=" << snapshot.ready()
        << " frame=" << frame << " check=" << static_cast<unsigned>(check)
        << " draws=" << snapshot.draws().size() << " edgeDraws=" << edgeDraws
        << " vertices=" << snapshot.vertices().size() << " indices="
        << snapshot.indices().size() << " normalTextures="
        << snapshot.normalTextures().size() << " geometryHash=0x" << std::hex
        << geometryHash << " textureHash=0x" << textureHash << std::dec
        << " transparent=" << parameters.transparent << " underwater="
        << parameters.underwater << " normalMips=" << parameters.normalMips
        << " shorelineFade=" << parameters.shorelineFade
        << " blend=" << parameters.blendFactor << " phase=" << parameters.phaseTime
        << " shaderState=owned nativeSubmission="
        << (nativeRequested || sceneNativeRequested || opticsRequested || lightingNativeRequested ||
            probeNativeRequested || localProbeNativeRequested || probeSelectionNativeRequested ||
            probeParallaxNativeRequested || irradianceNativeRequested || shadowNativeRequested ||
            contactShadowNativeRequested || presentRequested)
        << LL_ENDL;
    glBoundary("capture","complete-pending");
    if(captureErrors.enabled())
        LL_INFOS("Firedodo") << "NativeWaterCaptureGLErrors v1 frame=" << frame
            << " complete=" << !captureErrors.failed() << " firstError=" << captureErrors.first()
            << " firstStage=" << captureErrors.stage() << " firstOperation=" << captureErrors.operation()
            << " errorCount=" << captureErrors.count() << " drainLimit=" << captureErrors.drainLimit()
            << " errorRejectsNativeSubmission=1 productionRenderingUnmodified=1" << LL_ENDL;
    if(captureErrors.failed()) return;
    if(multiLayerWaterRequested)
    {
        if(snapshot.ready() && view && view->valid(snapshot.draws().size()))
        {
            const bool haveScene=nativeSceneSamplingCaptured;
            if(parameters.underwater && !haveScene)
            {
                FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(
                    "native-underwater-water-scene-sampling-capture-failed");
                return;
            }
            const bool haveOptics=haveScene && parameters.productionOptics;
            const bool haveLighting=haveOptics && lightingSnapshot.ready();
            const bool haveCpuSky=haveLighting && class2WaterRequested && probeSnapshot.ready();
            const bool haveProbes=haveLighting && (nativeSceneProbeWater ||
                ((probeSnapshot.ready() || nativeDefaultWater) && localProbeSnapshot.ready() && probeVolumeSnapshot.ready()));
            const bool haveIrradiance=haveProbes && (irradianceSnapshot.ready() || nativeDefaultWater);
            const bool haveShadow=(haveIrradiance || haveCpuSky) && shadowSnapshot.ready();
            const bool contactShadows=haveShadow && shadowSnapshot.contactShadows() && gSavedSettings.getBOOL("RenderRTXContactShadows");
            LL_INFOS("Firedodo") << "NativeWaterInputAdmission v1 frame=" << frame
                << " underwater=" << parameters.underwater << " scene=" << haveScene
                << " optics=" << haveOptics << " lighting=" << lightingSnapshot.ready()
                << " defaultProbe=" << probeSnapshot.ready() << " localProbes=" << localProbeSnapshot.ready()
                << " emptyLocalBankValidated=" << localProbeSnapshot.emptyValidated()
                << " volume=" << probeVolumeSnapshot.ready() << " irradiance=" << irradianceSnapshot.ready()
                << " class2CpuSky=" << haveCpuSky
                << " nativeDefaults=" << nativeDefaultWater
                << " nativeCompletedSpatial=" << nativeSceneProbeWater
                << " shadow=" << shadowSnapshot.ready()
                << " complete=" << (parameters.underwater?haveOptics:haveShadow) << LL_ENDL;
            if(!parameters.underwater && !haveShadow)
            {
                const char* reason=!haveScene?"native-water-scene-sampling-capture-failed":
                    !haveOptics?"native-water-optics-capture-failed":
                    !lightingSnapshot.ready()?"native-water-lighting-capture-failed":
                    !nativeDefaultWater && !probeSnapshot.ready()?"native-water-default-probe-capture-failed":
                    !class2WaterRequested && !localProbeSnapshot.ready()?"native-water-local-probes-capture-failed":
                    !class2WaterRequested && !probeVolumeSnapshot.ready()?"native-water-probe-volume-capture-failed":
                    !class2WaterRequested && !nativeDefaultWater && !irradianceSnapshot.ready()?"native-water-irradiance-capture-failed":
                    "native-water-shadow-capture-failed";
                FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(reason);
                return;
            }
            FiredodoRenderBridge::getInstance().runNativeSkyTerrainWaterDLSSPresentation(snapshot,*view,
                nullptr,haveOptics,
                haveLighting?&lightingSnapshot:nullptr,
                ((haveProbes && !nativeDefaultWater) || haveCpuSky)?&probeSnapshot:nullptr,
                haveProbes && !nativeSceneProbeWater?&localProbeSnapshot:nullptr,
                haveProbes && !nativeSceneProbeWater?&probeVolumeSnapshot:nullptr,haveProbes,
                haveIrradiance && !nativeDefaultWater?&irradianceSnapshot:nullptr,
                haveShadow?&shadowSnapshot:nullptr,contactShadows,
                nativeSceneSamplingCaptured?&nativeSceneSampling:nullptr);
        }
        else
        {
            if(parameters.underwater && !mDrawFace.empty())
            {
                FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(
                    "native-underwater-water-source-capture-failed");
                return;
            }
            LL_WARNS("Firedodo") << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce: no water in view or invalid matrices, completing DLSS presentation without water."
                << " snapshotReady=" << snapshot.ready()
                << " viewValid=" << (view && view->valid(snapshot.draws().size()))
                << LL_ENDL;
            FiredodoRenderBridge::getInstance().stageNativeTerrainSkyWater(nullptr);
        }
    }
    else if(presentRequested)
    {
        if(snapshot.ready() && view && view->valid(snapshot.draws().size()))
        {
            const bool haveScene=sceneSnapshot.ready();
            const bool haveOptics=haveScene && parameters.productionOptics;
            const bool haveLighting=haveOptics && lightingSnapshot.ready();
            const bool haveProbes=haveLighting && probeSnapshot.ready() && localProbeSnapshot.ready() && probeVolumeSnapshot.ready();
            const bool haveIrradiance=haveProbes && irradianceSnapshot.ready();
            const bool haveShadow=haveIrradiance && shadowSnapshot.ready();
            const bool contactShadows=haveShadow && shadowSnapshot.contactShadows() && gSavedSettings.getBOOL("RenderRTXContactShadows");
            FiredodoRenderBridge::getInstance().runNativeWaterPresentation(snapshot,*view,
                haveScene?&sceneSnapshot:nullptr,haveOptics,
                haveLighting?&lightingSnapshot:nullptr,
                haveProbes?&probeSnapshot:nullptr,
                haveProbes?&localProbeSnapshot:nullptr,
                haveProbes?&probeVolumeSnapshot:nullptr,haveProbes,
                haveIrradiance?&irradianceSnapshot:nullptr,
                haveShadow?&shadowSnapshot:nullptr,contactShadows);
        }
        else
        {
            LL_WARNS("Firedodo") << "NativeWaterPresentOnce rejected: no water in view or invalid matrices."
                << " snapshotReady=" << snapshot.ready()
                << " viewValid=" << (view && view->valid(snapshot.draws().size()))
                << LL_ENDL;
        }
    }
    else if(contactShadowNativeRequested && snapshot.ready() && sceneSnapshot.ready() &&
       lightingSnapshot.ready() && probeSnapshot.ready() && probeVolumeSnapshot.ready() &&
       localProbeSnapshot.ready() && irradianceSnapshot.ready() && shadowSnapshot.ready() &&
       shadowSnapshot.contactShadows() && view && view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,
            &sceneSnapshot,true,&lightingSnapshot,&probeSnapshot,&localProbeSnapshot,
            &probeVolumeSnapshot,true,&irradianceSnapshot,&shadowSnapshot,true);
    else if(contactShadowNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterContactShadowOnce rejected incomplete scene, lighting, default/local radiance, probe volume, irradiance, shadow, projection, viewport, or disabled RenderRTXContactShadows."
            << " water=" << snapshot.ready() << " scene=" << sceneSnapshot.ready()
            << " lighting=" << lightingSnapshot.ready() << " defaultRadiance="
            << probeSnapshot.ready() << " localRadiance=" << localProbeSnapshot.ready()
            << " volume=" << probeVolumeSnapshot.ready() << " irradiance="
            << irradianceSnapshot.ready() << " shadow=" << shadowSnapshot.ready()
            << " contactShadows=" << shadowSnapshot.contactShadows()
            << " view=" << (view && view->valid(snapshot.draws().size()))
            << LL_ENDL;
    else if(shadowNativeRequested && snapshot.ready() && sceneSnapshot.ready() &&
       lightingSnapshot.ready() && probeSnapshot.ready() && probeVolumeSnapshot.ready() &&
       localProbeSnapshot.ready() && irradianceSnapshot.ready() && shadowSnapshot.ready() &&
       view && view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,
            &sceneSnapshot,true,&lightingSnapshot,&probeSnapshot,&localProbeSnapshot,
            &probeVolumeSnapshot,true,&irradianceSnapshot,&shadowSnapshot);
    else if(shadowNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterShadowOnce rejected incomplete scene, lighting, default/local radiance, probe volume, irradiance, shadow, matrix or viewport capture."
            << LL_ENDL;
    else if(irradianceNativeRequested && snapshot.ready() && sceneSnapshot.ready() &&
       lightingSnapshot.ready() && probeSnapshot.ready() && probeVolumeSnapshot.ready() &&
       localProbeSnapshot.ready() && irradianceSnapshot.ready() && view &&
       view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,
            &sceneSnapshot,true,&lightingSnapshot,&probeSnapshot,&localProbeSnapshot,
            &probeVolumeSnapshot,true,&irradianceSnapshot);
    else if(irradianceNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterIrradianceOnce rejected incomplete scene, lighting, default/local radiance, probe volume, irradiance, matrix or viewport capture."
            << LL_ENDL;
    else if(probeParallaxNativeRequested && snapshot.ready() && sceneSnapshot.ready() &&
       lightingSnapshot.ready() && probeSnapshot.ready() && probeVolumeSnapshot.ready() &&
       localProbeSnapshot.ready() && view && view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,
            &sceneSnapshot,true,&lightingSnapshot,&probeSnapshot,&localProbeSnapshot,
            &probeVolumeSnapshot,true);
    else if(probeParallaxNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterProbeParallaxOnce rejected incomplete scene, lighting, default/local probe, volume, matrix or viewport capture."
            << LL_ENDL;
    else if(probeSelectionNativeRequested && snapshot.ready() && sceneSnapshot.ready() &&
       lightingSnapshot.ready() && probeSnapshot.ready() && probeVolumeSnapshot.ready() &&
       localProbeSnapshot.ready() && view && view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,
            &sceneSnapshot,true,&lightingSnapshot,&probeSnapshot,&localProbeSnapshot,
            &probeVolumeSnapshot);
    else if(probeSelectionNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterProbeSelectionOnce rejected incomplete scene, lighting, default/local probe, volume, matrix or viewport capture."
            << LL_ENDL;
    else if(localProbeNativeRequested && snapshot.ready() && sceneSnapshot.ready() &&
       lightingSnapshot.ready() && probeSnapshot.ready() && probeVolumeSnapshot.ready() &&
       localProbeSnapshot.ready() && view && view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,
            &sceneSnapshot,true,&lightingSnapshot,&probeSnapshot,&localProbeSnapshot);
    else if(localProbeNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterLocalProbeOnce rejected incomplete scene, lighting, default/local probe, volume, matrix or viewport capture."
            << LL_ENDL;
    else if(probeNativeRequested && snapshot.ready() && sceneSnapshot.ready() &&
       lightingSnapshot.ready() && probeSnapshot.ready() && view &&
       view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,
            &sceneSnapshot,true,&lightingSnapshot,&probeSnapshot);
    else if(probeNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterProbeOnce rejected incomplete scene, lighting, probe, matrix or viewport capture."
            << LL_ENDL;
    else if(lightingNativeRequested && snapshot.ready() && sceneSnapshot.ready() &&
       lightingSnapshot.ready() && view && view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,
            &sceneSnapshot,true,&lightingSnapshot);
    else if(lightingNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterLightingOnce rejected incomplete scene, lighting, matrix or viewport capture."
            << LL_ENDL;
    else if(opticsRequested && snapshot.ready() && sceneSnapshot.ready() && view &&
       view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,&sceneSnapshot,true);
    else if(opticsRequested)
        LL_WARNS("Firedodo") << "NativeWaterOpticsOnce rejected incomplete scene, matrix or viewport capture."
            << LL_ENDL;
    else if(sceneNativeRequested && snapshot.ready() && sceneSnapshot.ready() && view &&
       view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view,&sceneSnapshot);
    else if(sceneNativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterSceneOnce rejected incomplete scene, matrix or viewport capture."
            << LL_ENDL;
    else if(nativeRequested && snapshot.ready() && view && view->valid(snapshot.draws().size()))
        FiredodoRenderBridge::getInstance().runNativeWaterDiagnostic(snapshot,*view);
    else if(nativeRequested)
        LL_WARNS("Firedodo") << "NativeWaterOnce rejected incomplete matrix or viewport capture."
            << LL_ENDL;
#else
    (void)parameters; (void)view; (void)shaderProgram; (void)nativeRequested;
    (void)sceneCaptureRequested; (void)sceneNativeRequested; (void)opticsRequested;
    (void)lightingCaptureRequested; (void)lightingNativeRequested; (void)probeCaptureRequested;
    (void)probeNativeRequested; (void)probeVolumeCaptureRequested; (void)localProbeCaptureRequested;
    (void)localProbeNativeRequested; (void)probeSelectionNativeRequested;
    (void)probeParallaxNativeRequested; (void)irradianceCaptureRequested;
    (void)irradianceNativeRequested; (void)shadowCaptureRequested; (void)shadowNativeRequested;
    (void)contactShadowNativeRequested; (void)presentRequested; (void)multiLayerWaterRequested;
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
