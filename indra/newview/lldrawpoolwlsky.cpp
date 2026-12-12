/**
 * @file lldrawpoolwlsky.cpp
 * @brief LLDrawPoolWLSky class implementation
 *
 * $LicenseInfo:firstyear=2007&license=viewerlgpl$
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

#include "lldrawpoolwlsky.h"

#include "llerror.h"
#include "llface.h"
#include "llimage.h"
#include "llrender.h"
#include "llenvironment.h"
#include "llglslshader.h"
#include "llgl.h"

#include "llviewerregion.h"
#include "llviewershadermgr.h"
#include "llviewercamera.h"
#include "pipeline.h"
#include "llsky.h"
#include "firedodo_legacy_main_dispatch_probe.h"
#include "firedodo_eep_sky_textures.h"
#include "llvowlsky.h"
#include "llsettingsvo.h"
#include "llviewercontrol.h"
#include "firedodo_native_sky_capture.h"
#include "firedodo_native_sky_replay.h"
#include "firedodo_native_sky_star_replay.h"
#include "firedodo_native_sky_uniforms.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_alpha_capture.h"
#include "firedodo_native_reflection_probe_viewer_capture.h"
#if LL_WINDOWS
#include "firedodo_native_cloud_frame.h"
#include "firedodo_native_sky_haze_frame.h"
#include "firedodo_native_sky_star_frame.h"
#include "firedodo_native_sky_body_frame.h"
#include "firedodo_render_bridge.h"
#endif
#include "lldir.h"
#include "llfile.h"

extern bool gCubeSnapshot;

static LLStaticHashedString sCamPosLocal("camPosLocal");
static LLStaticHashedString sCustomAlpha("custom_alpha");

static LLGLSLShader* cloud_shader = NULL;
static LLGLSLShader* sky_shader   = NULL;
static LLGLSLShader* sun_shader   = NULL;
static LLGLSLShader* moon_shader  = NULL;

static float sStarTime;

LLDrawPoolWLSky::LLDrawPoolWLSky(void) :
    LLDrawPool(POOL_WL_SKY)
{
}

LLDrawPoolWLSky::~LLDrawPoolWLSky()
{
}

LLViewerTexture *LLDrawPoolWLSky::getDebugTexture()
{
    return NULL;
}

void LLDrawPoolWLSky::beginDeferredPass(S32 pass)
{
    sky_shader = &gDeferredWLSkyProgram;
    cloud_shader = &gDeferredWLCloudProgram;

    sun_shader = &gDeferredWLSunProgram;

    moon_shader = &gDeferredWLMoonProgram;
}

void LLDrawPoolWLSky::endDeferredPass(S32 pass)
{
    sky_shader   = nullptr;
    cloud_shader = nullptr;
    sun_shader   = nullptr;
    moon_shader  = nullptr;

    // clear the depth buffer so haze shaders can use unwritten depth as a mask
#if !LL_WINDOWS
    glClear(GL_DEPTH_BUFFER_BIT);
#endif
}

void LLDrawPoolWLSky::renderDome(const LLVector3& camPosLocal, F32 camHeightLocal, LLGLSLShader * shader,
    const firedodo_native::SkyDomeParameters& parameters) const
{
    llassert_always(NULL != shader);

    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.pushMatrix();

    //chop off translation
    if (LLPipeline::sReflectionRender && camPosLocal.mV[2] > 256.f)
    {
        gGL.translatef(camPosLocal.mV[0], camPosLocal.mV[1], 256.f-camPosLocal.mV[2]*0.5f);
    }
    else
    {
        gGL.translatef(camPosLocal.mV[0], camPosLocal.mV[1], camPosLocal.mV[2]);
    }


    // the windlight sky dome works most conveniently in a coordinate system
    // where Y is up, so permute our basis vectors accordingly.
    gGL.rotatef(120.f, 1.f / F_SQRT3, 1.f / F_SQRT3, 1.f / F_SQRT3);

    gGL.scalef(0.333f, 0.333f, 0.333f);

    gGL.translatef(0.f,-camHeightLocal, 0.f);

    // Draw WL Sky
    shader->uniform3f(sCamPosLocal, 0.f, camHeightLocal, 0.f);

    // setBuffer()/drawRange() synchronizes matrices and light state immediately
    // before the first dome draw.  That synchronization can rewrite reserved
    // uniforms used directly by skyV.glsl (notably sun_up_factor).  Perform it
    // before taking the native snapshot so GL and D3D12 consume the same
    // effective linked-program values; the later draw sees matching hashes and
    // does not alter them again.
    gGL.syncMatrices();

#if !LL_WINDOWS
    auto& capture = firedodo_native::skyDomeCapture();
    const auto frame = LLFrameTimer::getFrameCount();
    const bool main_view = !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender
        && !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    firedodo_native::SkyDomeSample sample;
    const unsigned capture_slot = parameters.pass == firedodo_native::SkyDomePass::Clouds ? 1u : 0u;
    const bool capture_main_draw = capture.wants(frame, main_view) && !capture.present[capture_slot];
    auto& probe_capture=firedodo_native::environmentProbeViewerCapture();
    const bool source_view=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender;
    const bool capture_source_draw=source_view && probe_capture.wantsDome(parameters.pass,frame);
    const bool capture_draw=capture_main_draw || capture_source_draw;
    if (capture_draw)
    {
        sample.frame = frame; sample.parameters = parameters; sample.cameraHeight = camHeightLocal;
        const auto& model_view = gGL.getModelviewMatrix();
        const auto& projection = gGL.getProjectionMatrix();
        for (unsigned c = 0; c < 4; ++c) for (unsigned r = 0; r < 4; ++r)
        {
            sample.modelView[c*4+r] = model_view[c][r];
            sample.projection[c*4+r] = projection[c][r];
        }
        // Diagnostic-only, on explicit one-shot requests. Query the linked
        // program after all setters, never reconstruct effective values from EEP.
        const auto uniforms = firedodo_native::captureSkyUniforms(
            [&](const firedodo_native::SkyUniformDefinition& definition, std::array<float,9>& values)
            {
                using namespace firedodo_native;
                if (!shader->mProgramObject || !glGetUniformIndices || !glGetActiveUniformsiv)
                    return SkyUniformStatus::Unavailable;
                GLuint index = GL_INVALID_INDEX;
                const GLchar* name = definition.name;
                glGetUniformIndices(shader->mProgramObject, 1, &name, &index);
                if (index == GL_INVALID_INDEX) return SkyUniformStatus::Inactive;
                GLint type = 0, size = 0;
                glGetActiveUniformsiv(shader->mProgramObject, 1, &index, GL_UNIFORM_TYPE, &type);
                glGetActiveUniformsiv(shader->mProgramObject, 1, &index, GL_UNIFORM_SIZE, &size);
                const GLint expected = definition.type == SkyUniformType::Matrix3 ? GL_FLOAT_MAT3 :
                    definition.type == SkyUniformType::Vector3 ? GL_FLOAT_VEC3 :
                    definition.type == SkyUniformType::Integer ? GL_INT : GL_FLOAT;
                if (size != 1 || type != expected) return SkyUniformStatus::Invalid;
                const GLint location = glGetUniformLocation(shader->mProgramObject, name);
                if (location < 0) return SkyUniformStatus::Unavailable;
                if (definition.type == SkyUniformType::Integer)
                {
                    GLint value = 0; glGetUniformiv(shader->mProgramObject, location, &value);
                    values[0] = static_cast<float>(value);
                }
                else glGetUniformfv(shader->mProgramObject, location, values.data());
                return SkyUniformStatus::Captured;
            });
        sample.effectiveUniforms = uniforms;
        if(capture_draw)
            LL_INFOS("Firedodo") << firedodo_native::skyUniformReport(uniforms, frame,
                static_cast<unsigned>(parameters.pass))
                << " source=" << capture_source_draw
                << " domain=" << (capture_source_draw?"default-probe-source":"main-view") << LL_ENDL;
        // Resolve linked sampler uniforms, not texture pointers inferred from EEP.
        // No bindings are changed; only the active unit is temporarily selected.
        struct TextureApi
        {
            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
        } texture_api;
        const char* names[]={"environmentMap","rainbow_map","halo_map","cloud_noise_texture","cloud_noise_texture_next"};
        GLint active=0, units=0;
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
        for(unsigned role=0;role<5;++role)
        {
            using namespace firedodo_native;
            if(!glGetUniformIndices || !glGetActiveUniformsiv) break;
            GLuint index=GL_INVALID_INDEX;
            glGetUniformIndices(shader->mProgramObject,1,&names[role],&index);
            if(index==GL_INVALID_INDEX) {
                if(capture_source_draw)
                    LL_INFOS("Firedodo") << "NativeSkyTexture v2 frame=" << frame << " role=" << names[role]
                        << " pass=" << static_cast<unsigned>(parameters.pass)
                        << " source=1 domain=default-probe-source reason=linked-sampler-inactive" << LL_ENDL;
                continue;
            }
            GLint type=0,size=0,unit=-1;
            glGetActiveUniformsiv(shader->mProgramObject,1,&index,GL_UNIFORM_TYPE,&type);
            glGetActiveUniformsiv(shader->mProgramObject,1,&index,GL_UNIFORM_SIZE,&size);
            SkyTextureCheck check=SkyTextureCheck::Unsupported;
            SkyTextureSnapshot texture;
            std::string diagnostic="reason=uniform-type-or-size";
            if(type==GL_SAMPLER_2D && size==1)
            {
                const GLint location=glGetUniformLocation(shader->mProgramObject,names[role]);
                if(location>=0) glGetUniformiv(shader->mProgramObject,location,&unit);
                diagnostic="reason=uniform-location-or-unit";
                if(unit>=0 && unit<units)
                {
                    glActiveTexture(GL_TEXTURE0+unit);
                    GLint binding=0,sampler=0;
                    glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding);
                    glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
                    try {
                        // Bound mip-vector metadata as well as texels before
                        // the original asset reader allocates or reads bytes.
                        if(capture_source_draw && !probe_capture.reserveSource(14,sizeof(SkyTextureMip)*2))
                        {check=SkyTextureCheck::Limit;diagnostic="reason=source-mip-metadata-budget";}
                        else check=captureSkyTexture2D(texture_api,binding,sampler,gGLManager.mHasAnisotropic,
                                static_cast<SkyTextureRole>(role),static_cast<std::uint64_t>(binding),texture,&diagnostic,nullptr,
                                capture_source_draw && probe_capture.boundedSource()?probe_capture.remainingSource()/2:SkyTextureSnapshot::maxBytes);
                    } catch(const std::exception&) { check=SkyTextureCheck::Limit; diagnostic="reason=capture-exception"; }
                    glActiveTexture(active);
                }
            }
            if(capture_draw)
                LL_INFOS("Firedodo") << "NativeSkyTexture v2 frame="<<frame<<" role="<<names[role]
                    <<" pass="<<static_cast<unsigned>(parameters.pass)<<" source="<<capture_source_draw
                    <<" domain="<<(capture_source_draw?"default-probe-source":"main-view")
                    <<" check="<<static_cast<unsigned>(check)<<" mips="<<texture.mips.size()
                    <<" unit="<<unit<<" uniformType="<<type<<" uniformSize="<<size<<' '<<diagnostic
                    <<" serialized=false nativeSubmission=false"<<LL_ENDL;
            if(check==SkyTextureCheck::Ready)
            {
                bool retained=true;
                if(capture_source_draw)
                {
                    for(const auto& mip:texture.mips)
                        retained=retained && probe_capture.reserveSource(mip.bytes.size(),2);
                }
                if(retained)sample.textures[role]=std::move(texture);
            }
        }
    }
#endif
    gSky.mVOWLSkyp->drawDome();
#if !LL_WINDOWS
    static LLCachedControl<bool> capture_sky_oracle_once(gSavedSettings,
        "RenderExperimentalD3D12SkyGLOracleCaptureOnce", false);
    if (main_view && capture_sky_oracle_once &&
        (parameters.pass == firedodo_native::SkyDomePass::Haze ||
         parameters.pass == firedodo_native::SkyDomePass::Clouds))
    {
        std::array<int,4> viewport{};
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        const std::string directory = firedodo_alpha_capture::beginSkyLayers();
        const bool haze = parameters.pass == firedodo_native::SkyDomePass::Haze;
        const std::string stage = haze
            ? "stage=live GL deferred emissive immediately after sky haze"
            : "stage=live GL deferred emissive immediately after sky clouds";
        firedodo_alpha_capture::snapshotDrawAttachment(
            directory + (haze ? "/01-live-after-haze" : "/02-live-after-clouds"),
            viewport[2], viewport[3], GL_COLOR_ATTACHMENT3,
            stage);
    }
    if (capture_draw)
    {
        // drawDome may lazily rebuild the geometry; record its resulting revision.
        sample.geometryRevision = gSky.mVOWLSkyp->nativeSkyRevision();
        if(capture_source_draw)
            probe_capture.appendDome(sample,gSky.mVOWLSkyp->nativeDomeSources());
        if (capture_main_draw && capture.record(sample, main_view))
        {
            LL_INFOS("Firedodo") << firedodo_native::skyDomeReport(sample) << LL_ENDL;
            // Each pass owns its same-draw matrices and effective shader values.
            {
                std::array<int,4> viewport;
                glGetIntegerv(GL_VIEWPORT, viewport.data());
                const auto path = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
                    "firedodo-sky-" + LLUUID::generateNewID().asString() + ".sky.txt");
                bool saved = false;
                try
                {
                    llofstream file(path, std::ios::out | std::ios::trunc);
                    saved = firedodo_native::writeSkyReplay(file, sample, viewport, gSky.mVOWLSkyp->nativeDomeSources());
                    file.close(); saved = saved && !file.fail();
                }
                catch (const std::exception&) { saved = false; }
                unsigned texture_count=0;
                for(const auto& texture:sample.textures) if(texture) ++texture_count;
                LL_INFOS("Firedodo") << "NativeSkyReplay v" << (texture_count ? 4 : 3)
                    << " saved=" << saved << " texturesSerialized=" << (saved ? texture_count : 0) << " frame=" << sample.frame
                    << " pass=" << static_cast<unsigned>(parameters.pass)
                    << " revision=" << sample.geometryRevision << " path=" << path << LL_ENDL;
#if LL_WINDOWS
                bool native_pair=false;
                if (capture.consumeNativeHaze(sample.frame,native_pair))
                {
                    firedodo_native::SkyHazeFrameSnapshot native_frame;
                    firedodo_native::SkyHazeFrameOptions native_options;
                    const HRESULT native_hr=firedodo_native::makeSkyHazeFrame(sample,viewport,
                        gSky.mVOWLSkyp->nativeDomeSources(),native_options,native_frame);
                    if (FAILED(native_hr))
                        LL_WARNS("Firedodo") << "NativeSkyHazeOnce snapshot rejected hr=0x" << std::hex
                            << native_hr << std::dec << LL_ENDL;
                    else FiredodoRenderBridge::getInstance().runNativeSkyHazeDiagnostic(native_frame,native_pair);
                }
                bool native_async=false,native_deferred=false,native_full_sky=false,native_dlss=false;
                bool native_dlss_burst=false,native_dlss_present=false,native_dlss_sequence=false;
                native_pair=false;
                if (capture.consumeNativeCloud(sample.frame,native_async,native_deferred,native_pair,
                    native_full_sky,native_dlss,native_dlss_burst,native_dlss_present,
                    native_dlss_sequence))
                {
                    firedodo_native::CloudFrameSnapshot native_frame;
                    firedodo_native::CloudFrameOptions native_options;
                    const HRESULT native_hr=firedodo_native::makeCloudFrame(sample,viewport,
                        gSky.mVOWLSkyp->nativeDomeSources(),native_options,native_frame);
                    if (FAILED(native_hr))
                        LL_WARNS("Firedodo") << "NativeCloudOnce snapshot rejected hr=0x" << std::hex
                            << native_hr << std::dec << LL_ENDL;
                    else FiredodoRenderBridge::getInstance().runNativeCloudDiagnostic(
                        native_frame,native_async,native_deferred,native_pair,native_full_sky,native_dlss,
                        native_dlss_burst,native_dlss_present,native_dlss_sequence);
                }
#endif
            }
        }
    }
#else
    (void)parameters;
#endif

    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.popMatrix();
}

extern LLPointer<LLImageGL> gEXRImage;

static bool use_hdri_sky()
{
    static LLCachedControl<F32> hdri_split(gSavedSettings, "RenderHDRISplitScreen", 1.f);
    static LLCachedControl<bool> irradiance_only(gSavedSettings, "RenderHDRIIrradianceOnly", false);

    return gCubeSnapshot && (!irradiance_only || !gPipeline.mReflectionMapManager.isRadiancePass()) ? gEXRImage.notNull() : // always use HDRI for reflection probes when available
        gEXRImage.notNull() ? hdri_split > 0.f : // fallback to EEP sky when split screen is zero
        false; // no HDRI available, always use EEP sky

}

void LLDrawPoolWLSky::renderSkyHazeDeferred(const LLVector3& camPosLocal, F32 camHeightLocal) const
{
    if (!gSky.mVOSkyp)
    {
        return;
    }

    LLVector3 const & origin = LLViewerCamera::getInstance()->getOrigin();

    if (gPipeline.canUseWindLightShaders() && gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_SKY))
    {
        firedodo_native::SkyDomeParameters parameters;
        if (use_hdri_sky())
        {
            parameters.pass = firedodo_native::SkyDomePass::Hdri;
            sky_shader = &gEnvironmentMapProgram;
            sky_shader->bind();
            S32 idx = sky_shader->enableTexture(LLShaderMgr::ENVIRONMENT_MAP);
            if (idx > -1)
            {
                gGL.getTexUnit(idx)->bind(gEXRImage);
            }

            static LLCachedControl<F32> hdri_exposure(gSavedSettings, "RenderHDRIExposure", 0.0f);
            static LLCachedControl<F32> hdri_rotation(gSavedSettings, "RenderHDRIRotation", 0.f);
            static LLCachedControl<F32> hdri_split(gSavedSettings, "RenderHDRISplitScreen", 1.f);
            static LLStaticHashedString hdri_split_screen("hdri_split_screen");

            LLMatrix3 rot;
            rot.setRot(0.f, hdri_rotation*DEG_TO_RAD, 0.f);

            sky_shader->uniform1f(LLShaderMgr::SKY_HDR_SCALE, powf(2.f, hdri_exposure));
            sky_shader->uniformMatrix3fv(LLShaderMgr::DEFERRED_ENV_MAT, 1, GL_FALSE, (F32*) rot.mMatrix);
            sky_shader->uniform1f(hdri_split_screen, gCubeSnapshot ? 1.f : hdri_split);
            parameters.hdriExposureScale = powf(2.f, hdri_exposure);
            parameters.hdriRotationDegrees = hdri_rotation;
            parameters.hdriSplit = gCubeSnapshot ? 1.f : hdri_split;
        }
        else
        {
            sky_shader->bind();
        }

        LLGLSPipelineDepthTestSkyBox sky(true, true);

        sky_shader->uniform1i(LLShaderMgr::CUBE_SNAPSHOT, gCubeSnapshot ? 1 : 0);

        LLSettingsSky::ptr_t psky = LLEnvironment::instance().getCurrentSky();

        LLViewerTexture* rainbow_tex = gSky.mVOSkyp->getRainbowTex();
        LLViewerTexture* halo_tex  = gSky.mVOSkyp->getHaloTex();

        sky_shader->bindTexture(LLShaderMgr::RAINBOW_MAP, rainbow_tex);
        sky_shader->bindTexture(LLShaderMgr::HALO_MAP,  halo_tex);

        F32 moisture_level  = (float)psky->getSkyMoistureLevel();
        F32 droplet_radius  = (float)psky->getSkyDropletRadius();
        F32 ice_level       = (float)psky->getSkyIceLevel();

        // hobble halos and rainbows when there's no light source to generate them
        if (!psky->getIsSunUp() && !psky->getIsMoonUp())
        {
            moisture_level = 0.0f;
            ice_level      = 0.0f;
        }

        sky_shader->uniform1f(LLShaderMgr::MOISTURE_LEVEL, moisture_level);
        sky_shader->uniform1f(LLShaderMgr::DROPLET_RADIUS, droplet_radius);
        sky_shader->uniform1f(LLShaderMgr::ICE_LEVEL, ice_level);

        sky_shader->uniform1f(LLShaderMgr::SUN_MOON_GLOW_FACTOR, psky->getSunMoonGlowFactor());

        sky_shader->uniform1i(LLShaderMgr::SUN_UP_FACTOR, psky->getIsSunUp() ? 1 : 0);

        /// Render the skydome
        parameters.moisture = moisture_level; parameters.dropletRadius = droplet_radius; parameters.ice = ice_level;
        parameters.glow = psky->getSunMoonGlowFactor(); parameters.sunUp = psky->getIsSunUp();
        renderDome(origin, camHeightLocal, sky_shader, parameters);

        sky_shader->unbind();
    }
}

void LLDrawPoolWLSky::renderStarsDeferred(const LLVector3& camPosLocal) const
{
    if (!gSky.mVOSkyp || use_hdri_sky())
    {
        return;
    }

    LLGLSPipelineBlendSkyBox gls_sky(true, false);

    gGL.setSceneBlendType(LLRender::BT_ADD_WITH_ALPHA);

    F32 star_alpha = LLEnvironment::instance().getCurrentSky()->getStarBrightness() / 500.0f;

    // If start_brightness is not set, exit
    if(star_alpha < 0.001f)
    {
        LL_DEBUGS("SKY") << "star_brightness below threshold." << LL_ENDL;
        return;
    }

    gDeferredStarProgram.bind();

    LLViewerTexture* tex_a = gSky.mVOSkyp->getBloomTex();
    LLViewerTexture* tex_b = gSky.mVOSkyp->getBloomTexNext();

    F32 blend_factor = (F32)LLEnvironment::instance().getCurrentSky()->getBlendFactor();

    if (tex_a && (!tex_b || (tex_a == tex_b)))
    {
        // Bind current and next sun textures
        gGL.getTexUnit(0)->bind(tex_a);
        gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);
        blend_factor = 0;
    }
    else if (tex_b && !tex_a)
    {
        gGL.getTexUnit(0)->bind(tex_b);
        gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);
        blend_factor = 0;
    }
    else if (tex_b != tex_a)
    {
        gGL.getTexUnit(0)->bind(tex_a);
        gGL.getTexUnit(1)->bind(tex_b);
    }

    gGL.pushMatrix();
    gGL.translatef(camPosLocal.mV[0], camPosLocal.mV[1], camPosLocal.mV[2]);
    gGL.rotatef(gFrameTimeSeconds*0.01f, 0.f, 0.f, 1.f);
    gDeferredStarProgram.uniform1f(LLShaderMgr::BLEND_FACTOR, blend_factor);

    if (LLPipeline::sReflectionRender)
    {
        star_alpha = 1.0f;
    }
    gDeferredStarProgram.uniform1f(sCustomAlpha, star_alpha);

    sStarTime = (F32)LLFrameTimer::getElapsedSeconds() * 0.5f;

    gDeferredStarProgram.uniform1f(LLShaderMgr::WATER_TIME, sStarTime);

    gSky.mVOWLSkyp->drawStars();

#if !LL_WINDOWS
    auto& capture = firedodo_native::skyDomeCapture();
    const auto frame = LLFrameTimer::getFrameCount();
    const bool main_view = !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender
        && !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    if (capture.wants(frame, main_view) && !capture.starPresent)
    {
        using namespace firedodo_native;
        SkyStarSample sample;
        sample.frame=frame; sample.geometryRevision=gSky.mVOWLSkyp->nativeSkyRevision();
        sample.geometry=gSky.mVOWLSkyp->nativeStarSource();
        sample.blendFactor=blend_factor; sample.sourceAlpha=LLEnvironment::instance().getCurrentSky()->getStarBrightness()/500.f;
        sample.customAlpha=star_alpha; sample.time=sStarTime; sample.mainView=main_view;
        sample.hdri=use_hdri_sky(); sample.reflection=LLPipeline::sReflectionRender;
        sample.shaderReady=gDeferredStarProgram.mProgramObject!=0;
        const auto uniform=[&](const char* name,float* values) {
            const GLint location=glGetUniformLocation(gDeferredStarProgram.mProgramObject,name);
            if(location<0) return false; glGetUniformfv(gDeferredStarProgram.mProgramObject,location,values); return glGetError()==GL_NO_ERROR;
        };
        const bool matrices=uniform("modelview_projection_matrix",sample.clipGL.data()) &&
            uniform("texture_matrix0",sample.textureGL.data());
        if(!matrices) sample.shaderReady=false;
        GLint active=0,unit=-1,units=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
        const GLint diffuse=glGetUniformLocation(gDeferredStarProgram.mProgramObject,"diffuseMap");
        if(diffuse>=0) glGetUniformiv(gDeferredStarProgram.mProgramObject,diffuse,&unit);
        std::string diagnostic="reason=uniform-location-or-unit";
        if(unit>=0 && unit<units)
        {
            glActiveTexture(GL_TEXTURE0+unit); GLint binding=0,sampler=0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding); glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
            struct TextureApi
            {
                decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
            } api;
            SkyTextureSnapshot texture;
            try { sample.textureCheck=captureSkyTexture2D(api,binding,sampler,gGLManager.mHasAnisotropic,
                SkyTextureRole::StarBloom,static_cast<std::uint64_t>(binding),texture,&diagnostic); }
            catch(const std::exception&) { sample.textureCheck=SkyTextureCheck::Limit; diagnostic="reason=capture-exception"; }
            if(sample.textureCheck==SkyTextureCheck::Ready) sample.bloom=std::move(texture);
            glActiveTexture(active);
        }
        LL_INFOS("Firedodo") << skyStarReport(sample) << ' ' << diagnostic << LL_ENDL;
        if(sample.complete())
        {
            const auto path=gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
                "firedodo-star-"+LLUUID::generateNewID().asString()+".star.txt");
            llofstream out(path); const bool saved=out && writeSkyStarReplay(out,sample);
            LL_INFOS("Firedodo") << "NativeSkyStarReplay v1 frame="<<frame<<" saved="<<saved
                <<" path="<<path<<" nativeSubmission=false"<<LL_ENDL;
        }
        const bool complete=sample.complete();
        capture.recordStar(std::move(sample),main_view);
#if LL_WINDOWS
        bool native_deferred=false,native_paired=false;
        if(complete && capture.consumeNativeStar(frame,native_deferred,native_paired))
        {
            std::array<int,4> viewport;
            glGetIntegerv(GL_VIEWPORT,viewport.data());
            SkyStarFrameSnapshot native_frame;
            const HRESULT native_hr=makeSkyStarFrame(capture.star,viewport,native_frame);
            if(FAILED(native_hr))
                LL_WARNS("Firedodo") << "NativeSkyStarOnce snapshot rejected hr=0x" << std::hex
                    << native_hr << std::dec << LL_ENDL;
            else FiredodoRenderBridge::getInstance().runNativeSkyStarDiagnostic(
                native_frame,native_deferred,native_paired);
        }
#endif
    }
#endif

    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);

    gDeferredStarProgram.unbind();

    gGL.popMatrix();
}

void LLDrawPoolWLSky::renderSkyCloudsDeferred(const LLVector3& camPosLocal, F32 camHeightLocal, LLGLSLShader* cloudshader) const
{
    if (use_hdri_sky())
    {
        return;
    }

    if (gPipeline.canUseWindLightShaders() && gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_CLOUDS) && gSky.mVOSkyp && gSky.mVOSkyp->getCloudNoiseTex())
    {
        LLSettingsSky::ptr_t psky = LLEnvironment::instance().getCurrentSky();

        LLGLSPipelineBlendSkyBox pipeline(true, true);

        cloudshader->bind();

        LLPointer<LLViewerTexture> cloud_noise      = gSky.mVOSkyp->getCloudNoiseTex();
        LLPointer<LLViewerTexture> cloud_noise_next = gSky.mVOSkyp->getCloudNoiseTexNext();

        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);

        F32 cloud_variance = psky ? (F32)psky->getCloudVariance() : 0.0f;
        F32 blend_factor   = psky ? (F32)psky->getBlendFactor() : 0.0f;

        if (psky->getCloudScrollRate().isExactlyZero())
        {
            blend_factor = 0.f;
        }

        // if we even have sun disc textures to work with...
        if (cloud_noise || cloud_noise_next)
        {
            if (cloud_noise && (!cloud_noise_next || (cloud_noise == cloud_noise_next)))
            {
                // Bind current and next sun textures
                cloudshader->bindTexture(LLShaderMgr::CLOUD_NOISE_MAP, cloud_noise, LLTexUnit::TT_TEXTURE);
                blend_factor = 0;
            }
            else if (cloud_noise_next && !cloud_noise)
            {
                cloudshader->bindTexture(LLShaderMgr::CLOUD_NOISE_MAP, cloud_noise_next, LLTexUnit::TT_TEXTURE);
                blend_factor = 0;
            }
            else if (cloud_noise_next != cloud_noise)
            {
                cloudshader->bindTexture(LLShaderMgr::CLOUD_NOISE_MAP, cloud_noise, LLTexUnit::TT_TEXTURE);
                cloudshader->bindTexture(LLShaderMgr::CLOUD_NOISE_MAP_NEXT, cloud_noise_next, LLTexUnit::TT_TEXTURE);
            }
        }

        cloudshader->uniform1f(LLShaderMgr::BLEND_FACTOR, blend_factor);
        cloudshader->uniform1f(LLShaderMgr::CLOUD_VARIANCE, cloud_variance);
        cloudshader->uniform1f(LLShaderMgr::SUN_MOON_GLOW_FACTOR, psky->getSunMoonGlowFactor());

        /// Render the skydome
        firedodo_native::SkyDomeParameters parameters;
        parameters.pass = firedodo_native::SkyDomePass::Clouds;
        parameters.blend = blend_factor; parameters.variance = cloud_variance;
        parameters.glow = psky->getSunMoonGlowFactor();
        renderDome(camPosLocal, camHeightLocal, cloudshader, parameters);

        cloudshader->unbind();

        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);
    }
}

namespace
{
#if !LL_WINDOWS
bool captureBodyTexture(LLGLSLShader& shader,const char* uniformName,
    firedodo_native::SkyTextureRole role,firedodo_native::SkyTextureCheck& check,
    std::optional<firedodo_native::SkyTextureSnapshot>& output,std::string& diagnostic,
    firedodo_native::ReflectionProbeViewerCapture* source=nullptr)
{
    const GLint location=glGetUniformLocation(shader.mProgramObject,uniformName);
    GLint active=0,unit=-1,units=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
    if(location>=0) glGetUniformiv(shader.mProgramObject,location,&unit);
    if(unit<0 || unit>=units) { diagnostic=std::string("reason=invalid-")+uniformName+"-unit"; return false; }
    glActiveTexture(GL_TEXTURE0+unit); GLint binding=0,sampler=0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding); glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    struct TextureApi
    {
        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
    } api;
    firedodo_native::SkyTextureSnapshot texture;
    try
    {
        if(source && !source->reserveSource(14,sizeof(firedodo_native::SkyTextureMip)*2))
        {check=firedodo_native::SkyTextureCheck::Limit;diagnostic="reason=source-mip-metadata-budget";}
        else check=firedodo_native::captureSkyTexture2D(api,binding,sampler,gGLManager.mHasAnisotropic,
                role,static_cast<std::uint64_t>(binding),texture,&diagnostic,nullptr,
                source && source->boundedSource()?source->remainingSource()/2:firedodo_native::SkyTextureSnapshot::maxBytes);
    }
    catch(const std::exception&) { check=firedodo_native::SkyTextureCheck::Limit; diagnostic="reason=capture-exception"; }
    if(check==firedodo_native::SkyTextureCheck::Ready)
    {
        bool retained=true;
        if(source)for(const auto& mip:texture.mips)retained=retained && source->reserveSource(mip.bytes.size(),2);
        if(retained)output=std::move(texture);
        else check=firedodo_native::SkyTextureCheck::Limit;
    }
    glActiveTexture(active);
    return check==firedodo_native::SkyTextureCheck::Ready;
}

void captureHeavenlyBody(LLGLSLShader& shader,const LLHeavenBody& body,
    firedodo_native::SkyBodyKind kind,float blendFactor,float moonBrightness,
    const LLVector3& moonDirection,bool captureNext)
{
    using namespace firedodo_native;
    auto& capture=skyDomeCapture(); const auto frame=LLFrameTimer::getFrameCount();
    const bool mainView=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    const bool captureMain=capture.wantsNativeBody(frame,mainView,kind);
    auto& probeCapture=environmentProbeViewerCapture();
    const bool sourceView=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender;
    const bool captureSource=sourceView && probeCapture.wantsBody(kind,frame);
    if(!captureMain && !captureSource) return;
    SkyBodySample sample; sample.frame=frame; sample.geometryRevision=frame;
    sample.geometry.kind=kind; sample.geometry.indices={0,2,1,1,2,3};
    static constexpr float uv[4][2]={{0,1},{0,0},{1,1},{1,0}};
    const LLVector3 camera=gSky.mVOSkyp->getCameraPosAgent();
    for(unsigned n=0;n<4;++n)
    {
        const LLVector3 position=body.corner(n)+camera;
        for(unsigned c=0;c<3;++c) sample.geometry.vertices[n].position[c]=position.mV[c];
        sample.geometry.vertices[n].uv[0]=uv[n][0]; sample.geometry.vertices[n].uv[1]=uv[n][1];
    }
    sample.blendFactor=kind==SkyBodyKind::Sun?blendFactor:0;
    sample.moonBrightness=moonBrightness;
    for(unsigned n=0;n<3;++n) sample.moonDirection[n]=moonDirection.mV[n];
    sample.mainView=mainView; sample.hdri=use_hdri_sky();
    sample.reflection=LLPipeline::sReflectionRender; sample.shaderReady=shader.mProgramObject!=0;
    sample.draw=body.getDraw();
    const auto uniform=[&](const char* name,float* values) {
        const GLint location=glGetUniformLocation(shader.mProgramObject,name);
        if(location<0) return false; glGetUniformfv(shader.mProgramObject,location,values);
        return glGetError()==GL_NO_ERROR;
    };
    if(!uniform("modelview_projection_matrix",sample.clipGL.data()) ||
        !uniform("texture_matrix0",sample.textureGL.data())) sample.shaderReady=false;
    std::string currentDiagnostic="reason=current-not-captured",nextDiagnostic="reason=not-selected";
    captureBodyTexture(shader,"diffuseMap",kind==SkyBodyKind::Sun?SkyTextureRole::SunCurrent:SkyTextureRole::Moon,
        sample.currentCheck,sample.current,currentDiagnostic,captureSource?&probeCapture:nullptr);
    if(captureNext)
        captureBodyTexture(shader,"altDiffuseMap",SkyTextureRole::SunNext,
            sample.nextCheck,sample.next,nextDiagnostic,captureSource?&probeCapture:nullptr);
    // This collector preserves the actual cube-domain flags. It never feeds
    // the main-view body validator or consumes one-shot diagnostic state.
    if(captureSource) probeCapture.appendBody(sample);
    if(!captureMain) return;
    LL_INFOS("Firedodo") << skyBodyReport(sample) << " current={" << currentDiagnostic
        << "} next={" << nextDiagnostic << "}" << LL_ENDL;
    const bool recorded=capture.recordBody(std::move(sample),mainView);
#if LL_WINDOWS
    bool paired=false;
    if(recorded && capture.consumeNativeBody(frame,kind,paired))
    {
        std::array<int,4> viewport;
        glGetIntegerv(GL_VIEWPORT,viewport.data());
        const unsigned slot=static_cast<unsigned>(kind);
        SkyBodyFrameSnapshot nativeFrame;
        const HRESULT nativeHr=makeSkyBodyFrame(capture.bodies[slot],viewport,nativeFrame);
        if(FAILED(nativeHr))
            LL_WARNS("Firedodo") << "NativeSkyBodyDeferredOnce snapshot rejected kind="
                << (kind==SkyBodyKind::Sun?"sun":"moon") << " hr=0x" << std::hex
                << nativeHr << std::dec << LL_ENDL;
        else FiredodoRenderBridge::getInstance().runNativeSkyBodyDiagnostic(nativeFrame,paired);
    }
#endif
}
#endif
}

void LLDrawPoolWLSky::renderHeavenlyBodies()
{
    if (!gSky.mVOSkyp || use_hdri_sky()) return;

    LLGLSPipelineBlendSkyBox gls_skybox(true, true); // SL-14113 we need moon to write to depth to clip stars behind

    LLVector3 const & origin = LLViewerCamera::getInstance()->getOrigin();
    gGL.pushMatrix();
    gGL.translatef(origin.mV[0], origin.mV[1], origin.mV[2]);

    LLFace * face = gSky.mVOSkyp->mFace[LLVOSky::FACE_SUN];

    F32 blend_factor = (F32)LLEnvironment::instance().getCurrentSky()->getBlendFactor();
    bool can_use_vertex_shaders = gPipeline.shadersLoaded();
    bool can_use_windlight_shaders = gPipeline.canUseWindLightShaders();

#if !LL_WINDOWS
    {
        using namespace firedodo_native;
        auto& capture=skyDomeCapture();
        const auto frame=LLFrameTimer::getFrameCount();
        const bool main_view=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
            !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
        if(capture.wantsNativeBody(frame,main_view,SkyBodyKind::Sun))
        {
            const bool has_current=face && face->getTexture(LLRender::DIFFUSE_MAP);
            const bool has_next=face && face->getTexture(LLRender::ALTERNATE_DIFFUSE_MAP);
            LL_INFOS("Firedodo") << "NativeSkyBodyGate v1 frame=" << frame
                << " kind=sun draw=" << gSky.mVOSkyp->getSun().getDraw()
                << " face=" << static_cast<bool>(face)
                << " geometry=" << (face ? face->getGeomCount() : 0)
                << " currentTexture=" << has_current << " nextTexture=" << has_next
                << " vertexShaders=" << can_use_vertex_shaders
                << " windlightShaders=" << can_use_windlight_shaders
                << " shader=" << static_cast<bool>(sun_shader)
                << " mainView=" << main_view << " hdri=" << use_hdri_sky() << LL_ENDL;
        }
    }
#endif


    if (gSky.mVOSkyp->getSun().getDraw() && face && face->getGeomCount())
    {
        LLPointer<LLViewerTexture> tex_a = face->getTexture(LLRender::DIFFUSE_MAP);
        LLPointer<LLViewerTexture> tex_b = face->getTexture(LLRender::ALTERNATE_DIFFUSE_MAP);

        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);

        // if we even have sun disc textures to work with...
        if (tex_a || tex_b)
        {
            // if and only if we have a texture defined, render the sun disc
            if (can_use_vertex_shaders && can_use_windlight_shaders)
            {
                sun_shader->bind();

                if (tex_a && (!tex_b || (tex_a == tex_b)))
                {
                    // Bind current and next sun textures
                    sun_shader->bindTexture(LLShaderMgr::DIFFUSE_MAP, tex_a, LLTexUnit::TT_TEXTURE);
                    blend_factor = 0;
                }
                else if (tex_b && !tex_a)
                {
                    sun_shader->bindTexture(LLShaderMgr::DIFFUSE_MAP, tex_b, LLTexUnit::TT_TEXTURE);
                    blend_factor = 0;
                }
                else if (tex_b != tex_a)
                {
                    sun_shader->bindTexture(LLShaderMgr::DIFFUSE_MAP, tex_a, LLTexUnit::TT_TEXTURE);
                    sun_shader->bindTexture(LLShaderMgr::ALTERNATE_DIFFUSE_MAP, tex_b, LLTexUnit::TT_TEXTURE);
                }

                LLColor4 color(gSky.mVOSkyp->getSun().getInterpColor());

                sun_shader->uniform4fv(LLShaderMgr::DIFFUSE_COLOR, 1, color.mV);
                sun_shader->uniform1f(LLShaderMgr::BLEND_FACTOR, blend_factor);

                face->renderIndexed();

#if !LL_WINDOWS
                const bool capture_next=tex_a && tex_b && tex_a!=tex_b;
                captureHeavenlyBody(*sun_shader,gSky.mVOSkyp->getSun(),
                    firedodo_native::SkyBodyKind::Sun,blend_factor,1.f,LLVector3::zero,capture_next);
#endif

                gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
                gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);

                sun_shader->unbind();
            }
        }
    }

    face = gSky.mVOSkyp->mFace[LLVOSky::FACE_MOON];

    if (gSky.mVOSkyp->getMoon().getDraw() && face && face->getTexture(LLRender::DIFFUSE_MAP) && face->getGeomCount() && moon_shader)
    {
        LLViewerTexture* tex_a = face->getTexture(LLRender::DIFFUSE_MAP);
        LLViewerTexture* tex_b = face->getTexture(LLRender::ALTERNATE_DIFFUSE_MAP);

        LLColor4 color(gSky.mVOSkyp->getMoon().getInterpColor());

        if (can_use_vertex_shaders && can_use_windlight_shaders && (tex_a || tex_b))
        {
            moon_shader->bind();

            if (tex_a && (!tex_b || (tex_a == tex_b)))
            {
                // Bind current and next sun textures
                moon_shader->bindTexture(LLShaderMgr::DIFFUSE_MAP, tex_a, LLTexUnit::TT_TEXTURE);
                //blend_factor = 0;
            }
            else if (tex_b && !tex_a)
            {
                moon_shader->bindTexture(LLShaderMgr::DIFFUSE_MAP, tex_b, LLTexUnit::TT_TEXTURE);
                //blend_factor = 0;
            }
            else if (tex_b != tex_a)
            {
                moon_shader->bindTexture(LLShaderMgr::DIFFUSE_MAP, tex_a, LLTexUnit::TT_TEXTURE);
                //moon_shader->bindTexture(LLShaderMgr::ALTERNATE_DIFFUSE_MAP, tex_b, LLTexUnit::TT_TEXTURE);
            }

            LLSettingsSky::ptr_t psky = LLEnvironment::instance().getCurrentSky();

            F32 moon_brightness = (float)psky->getMoonBrightness();

            moon_shader->uniform1f(LLShaderMgr::MOON_BRIGHTNESS, moon_brightness);
            moon_shader->uniform3fv(LLShaderMgr::MOONLIGHT_COLOR, 1, gSky.mVOSkyp->getMoon().getColor().mV);
            moon_shader->uniform4fv(LLShaderMgr::DIFFUSE_COLOR, 1, color.mV);
            //moon_shader->uniform1f(LLShaderMgr::BLEND_FACTOR, blend_factor);
            moon_shader->uniform3fv(LLShaderMgr::DEFERRED_MOON_DIR, 1, psky->getMoonDirection().mV); // shader: moon_dir

            face->renderIndexed();

#if !LL_WINDOWS
            captureHeavenlyBody(*moon_shader,gSky.mVOSkyp->getMoon(),
                firedodo_native::SkyBodyKind::Moon,0.f,moon_brightness,psky->getMoonDirection(),false);
#endif

            gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);

            moon_shader->unbind();
        }
    }

    gGL.popMatrix();
}

void LLDrawPoolWLSky::renderDeferred(S32 pass)
{
    if (auto* proof = firedodo_legacy_main_dispatch::active) ++proof->legacySkyDeferredCalls;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_WL_SKY);
    if (!gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_SKY) || gSky.mVOSkyp.isNull())
    {
        return;
    }
    if (firedodoOwnActiveEepSkyTextures())
    {
        if (const auto sky = LLEnvironment::instance().getCurrentSky()) firedodoPublishLegacyEepSkyTextures(*sky);
    }

    // TODO: remove gSky.mVOSkyp and fold sun/moon into LLVOWLSky
    gSky.mVOSkyp->updateGeometry(gSky.mVOSkyp->mDrawable);

    const F32 camHeightLocal = LLEnvironment::instance().getCamHeight();

    LLVector3 const & origin = LLViewerCamera::getInstance()->getOrigin();

    if (gPipeline.canUseWindLightShaders())
    {
        renderSkyHazeDeferred(origin, camHeightLocal);
        renderHeavenlyBodies();
#if !LL_WINDOWS
        auto& probeCapture=firedodo_native::environmentProbeViewerCapture();
        const bool sourceView=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
            !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && probeCapture.active();
        if(sourceView)
        {
            probeCapture.complete(firedodo_native::ReflectionProbeSourcePass::SkyDome);
            // A completed real invocation can draw no sun/moon. The per-draw
            // hook above records every body that actually reached renderIndexed.
            probeCapture.complete(firedodo_native::ReflectionProbeSourcePass::Sun);
            probeCapture.complete(firedodo_native::ReflectionProbeSourcePass::Moon);
        }
#endif
        if (!gCubeSnapshot)
        {
            renderStarsDeferred(origin);
        }

        if (!gCubeSnapshot || gPipeline.mReflectionMapManager.isRadiancePass()) // don't draw clouds in irradiance maps to avoid popping
        {
            renderSkyCloudsDeferred(origin, camHeightLocal, cloud_shader);
#if !LL_WINDOWS
            if(sourceView) probeCapture.complete(firedodo_native::ReflectionProbeSourcePass::Clouds);
#endif
        }
#if !LL_WINDOWS
        else if(sourceView)
            probeCapture.complete(firedodo_native::ReflectionProbeSourcePass::Clouds,true);
#endif
    }
}



LLViewerTexture* LLDrawPoolWLSky::getTexture()
{
    return NULL;
}

void LLDrawPoolWLSky::resetDrawOrders()
{
}

//static
void LLDrawPoolWLSky::cleanupGL()
{
}

//static
void LLDrawPoolWLSky::restoreGL()
{
}
