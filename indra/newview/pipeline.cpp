/**
 * @file pipeline.cpp
 * @brief Rendering pipeline.
 *
 * $LicenseInfo:firstyear=2005&license=viewerlgpl$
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

#include <array>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include "firedodo_dlss_history_probe.h"
#include "firedodo_dlss_motion.h"
#include "firedodo_dlss_camera_transform.h"
#include "firedodo_dlss_pixel_probe.h"
#include "llgl.h"
#include "llglviewport.h"

#include "pipeline.h"
#include "firedodo_display_geometry_profile.h"
#include "firedodo_world_eep_lighting.h"
#include "firedodo_frame_work_queue.h"
#include "firedodo_deferred_light_setup_proof.h"
#include "firedodo_native_inventory.h"
#include "firedodo_native_inventory_report.h"
#include "firedodo_native_sky_capture.h"
#include "llrendertargettelemetry.h"

// library includes
#include "llimagepng.h"
#include "llaudioengine.h" // For debugging.
#include "llerror.h"
#include "llviewercontrol.h"
#include "firedodo_alpha_capture.h"
#include "firedodo_directional_shadow_capture.h"
#include "firedodo_final_world_groups.h"
#include "firedodo_startup_sky_probe.h"
#include "firedodo_sky_cull_probe.h"
#include "firedodo_sky_geometry_queue_probe.h"
#include "firedodo_legacy_main_dispatch_probe.h"
#include "firedodo_postsort_cull_result_probe.h"
#include "firedodo_water_haze_capture.h"
#include "firedodo_d3d12_step2a_cache_internal.h"
#include "llfasttimer.h"
#include "llfontgl.h"
#include "llfontvertexbuffer.h"
#include "llnamevalue.h"
#include "llpointer.h"
#include "llprimitive.h"
#include "llvolume.h"
#include "material_codes.h"
#include "v3color.h"
#include "llui.h"
#include "llglheaders.h"
#include "llrender.h"
#include "llstartup.h"
#include "llwindow.h"   // swapBuffers()

// newview includes
#include "llagent.h"
#include "llagentcamera.h"
#include "llappviewer.h"
#include "lltexturecache.h"
#include "lltexturefetch.h"
#include "llimageworker.h"
#include "lldrawable.h"
#include "lldrawpoolalpha.h"
#include "lldrawpoolavatar.h"
#include "lldrawpoolbump.h"
#include "lldrawpoolpbropaque.h"
#include "lldrawpoolsimple.h"
#include "lldrawpoolterrain.h"
#include "lldrawpooltree.h"
#include "lldrawpoolwater.h"
#include "llface.h"
#include "llfeaturemanager.h"
#include "llfloatertelehub.h"
#include "llfloaterreg.h"
#include "llsliderctrl.h"
#include "llcheckboxctrl.h"
#include "llcombobox.h"
#include "llhudmanager.h"
#include "llhudnametag.h"
#include "llhudtext.h"
#include "lllightconstants.h"
#include "llmeshrepository.h"
#include "llpipelinelistener.h"
#include "llresmgr.h"
#include "llselectmgr.h"
#include "llsky.h"
#include "lltracker.h"
#include "lltool.h"
#include "lltoolmgr.h"
#include "llviewercamera.h"
#include "llviewermediafocus.h"
#include "llviewertexturelist.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewerparcelmgr.h"
#include "llviewerparceloverlay.h"
#include "llviewerregion.h" // for audio debugging.
#include "llviewerwindow.h" // For getSpinAxis
#include "llvoavatarself.h"
#include "llvocache.h"
#include "llvosky.h"
#include "llvowlsky.h"
#include "llvotree.h"
#include "llvovolume.h"
#include "llvosurfacepatch.h"
#include "llvowater.h"
#include "llvotree.h"
#include "llvopartgroup.h"
#include "llworld.h"
#include "llcubemap.h"
#include "llviewershadermgr.h"
#include "llviewerstats.h"
#include "llviewerjoystick.h"
#include "llviewerdisplay.h"
#include "llspatialpartition.h"
#include "llmutelist.h"
#include "lltoolpie.h"
#include "llnotifications.h"
#include "llpathinglib.h"
#include "llfloaterpathfindingconsole.h"
#include "llfloaterpathfindingcharacters.h"
#include "llfloatertools.h"
#include "llfloatersnapshot.h" // <FS:Beq/> for snapshotFrame
#include "llfloaterflickr.h" // <FS:Beq/> for snapshotFrame
#include "fsfloaterprimfeed.h" // <FS:Beq/> for snapshotFrame
#include "llsnapshotlivepreview.h" // <FS:Beq/> for snapshotFrame
// #include "llpanelface.h"  // <FS:Zi> switchable edit texture/materials panel - include not needed
#include "llpathfindingpathtool.h"
#include "llscenemonitor.h"
#include "llprogressview.h"
#include "llcleanup.h"
#include "gltfscenemanager.h"
// [RLVa:KB] - Checked: RLVa-2.0.0
#include "llvisualeffect.h"
#include "rlvactions.h"
#include "rlvlocks.h"
// [/RLVa:KB]

#include "llenvironment.h"

#include "llenvironment.h"
#include "llsettingsvo.h"

#include "SMAAAreaTex.h"
#include "SMAASearchTex.h"
// <FS:Firedodo> 3D-Guided Neural Rendering & DLSS Bridge
#include "firedodo_render_bridge.h"
#include "firedodo_impostor_viewer_capture.h"
#include "firedodo_impostor_source_bounds.h"
#include "firedodo_gl_impostor_contact_depth.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_gl_impostor_lighting_capture.h"
#include "firedodo_gl_deferred_sky_policy_capture.h"
#include "firedodo_gl_water_absorption_capture.h"
#include "firedodo_gl_probe_uniform_buffer.h"
#include "firedodo_gl_probe_source_format.h"
#include "firedodo_gl_default_probe_profile_capture.h"
#include "firedodo_gl_legacy_light_func_capture.h"
#include "firedodo_native_reflection_probe_viewer_capture.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_native_spot_light_selection.h"
#include "firedodo_native_lighting_projection.h"
#include "firedodo_render_target_binding.h"
#if LL_WINDOWS
#include "firedodo_world_light_input.h"
#include <boost/container/small_vector.hpp>
#endif
extern bool firedodoIsAvatarD3D12Suppressed3D(const LLUUID& avatarId) noexcept;
extern bool firedodoIsAvatarD3D12SettledAnimatedProxy(const LLUUID& avatarId) noexcept;
// Round 21: avatars whose first impostor waits on attachment geometry
// (defined in firedodo_d3d12_scene_avatar_harvest.cpp).
extern std::size_t firedodoCopyFirstBakeFocusAvatars(LLUUID* out, std::size_t cap) noexcept;
#if LL_WINDOWS
namespace
{
thread_local FiredodoWorldLightHandoffProof* sWorldLightHandoffProof = nullptr;
thread_local std::vector<LLDrawable*> sLegacyWorldLightDrawablesForTest;
}

FiredodoWorldLightHandoffProof* firedodoExchangeWorldLightHandoffProofForTest(
    FiredodoWorldLightHandoffProof* proof) noexcept
{
    return std::exchange(sWorldLightHandoffProof, proof);
}

FiredodoWorldLightHandoffProof* firedodoWorldLightHandoffProofForTest() noexcept
{
    return sWorldLightHandoffProof;
}

std::span<LLDrawable* const> firedodoLegacyWorldLightDrawablesForTest() noexcept
{
    if (sWorldLightHandoffProof)
    {
        ++sWorldLightHandoffProof->legacyReads;
    }
    return sLegacyWorldLightDrawablesForTest;
}

U64 firedodoHashWorldLightDrawable(U64 digest, const LLDrawable* drawable) noexcept
{
    const LLViewerObject* object = drawable ? drawable->getVObj() : nullptr;
    const U32 localId = object ? object->getLocalID() : 0u;
    for (U32 shift = 0; shift < 32u; shift += 8u)
    {
        digest = (digest ^ static_cast<U8>(localId >> shift)) * 1099511628211ull;
    }
    return digest;
}
#else
static std::vector<LLDrawable*> sFiredodoActiveLightDrawables;
const std::vector<LLDrawable*>& firedodoGetActiveLightDrawables() noexcept
{
    return sFiredodoActiveLightDrawables;
}
#endif
// </FS:Firedodo>
#include "llerror.h"
#ifndef LL_WINDOWS
#define A_GCC 1
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#if LL_LINUX
#pragma GCC diagnostic ignored "-Wrestrict"
#endif
#endif
#define A_CPU 1
#include "app_settings/shaders/class1/deferred/CASF.glsl" // This is also C++

extern bool gSnapshot;
bool gShiftFrame = false;

//cached settings
bool LLPipeline::WindLightUseAtmosShaders;
bool LLPipeline::RenderDeferred;
F32 LLPipeline::RenderDeferredSunWash;
U32 LLPipeline::RenderFSAAType;
U32 LLPipeline::RenderResolutionDivisor;
// [SL:KB] - Patch: Settings-RenderResolutionMultiplier | Checked: Catznip-5.4
F32 LLPipeline::RenderResolutionMultiplier;
// [/SL:KB]
bool LLPipeline::RenderUIBuffer;
S32 LLPipeline::RenderShadowDetail;
S32 LLPipeline::RenderShadowSplits;
bool LLPipeline::RenderDeferredSSAO;
F32 LLPipeline::RenderShadowResolutionScale;
bool LLPipeline::RenderDelayCreation;
//bool LLPipeline::RenderAnimateRes; <FS:Beq> FIRE-23122 BUG-225920 Remove broken RenderAnimateRes functionality.
bool LLPipeline::FreezeTime;
S32 LLPipeline::DebugBeaconLineWidth;
F32 LLPipeline::RenderHighlightBrightness;
LLColor4 LLPipeline::RenderHighlightColor;
F32 LLPipeline::RenderHighlightThickness;
bool LLPipeline::RenderSpotLightsInNondeferred;
LLColor4 LLPipeline::PreviewAmbientColor;
LLColor4 LLPipeline::PreviewDiffuse0;
LLColor4 LLPipeline::PreviewSpecular0;
LLColor4 LLPipeline::PreviewDiffuse1;
LLColor4 LLPipeline::PreviewSpecular1;
LLColor4 LLPipeline::PreviewDiffuse2;
LLColor4 LLPipeline::PreviewSpecular2;
LLVector3 LLPipeline::PreviewDirection0;
LLVector3 LLPipeline::PreviewDirection1;
LLVector3 LLPipeline::PreviewDirection2;
F32 LLPipeline::RenderGlowMaxExtractAlpha;
F32 LLPipeline::RenderGlowWarmthAmount;
LLVector3 LLPipeline::RenderGlowLumWeights;
LLVector3 LLPipeline::RenderGlowWarmthWeights;
S32 LLPipeline::RenderGlowResolutionPow;
S32 LLPipeline::RenderGlowIterations;
F32 LLPipeline::RenderGlowWidth;
F32 LLPipeline::RenderGlowStrength;
bool LLPipeline::RenderGlowNoise;
bool LLPipeline::RenderDepthOfField;
bool LLPipeline::RenderDepthOfFieldInEditMode;
// <FS:Beq> FIRE-16728 Add free aim mouse and focus lock
bool LLPipeline::FSFocusPointLocked;
bool LLPipeline::FSFocusPointFollowsPointer;
// </FS:Beq>
F32 LLPipeline::CameraFocusTransitionTime;
F32 LLPipeline::CameraFNumber;
F32 LLPipeline::CameraFocalLength;
F32 LLPipeline::CameraFieldOfView;
F32 LLPipeline::RenderShadowNoise;
F32 LLPipeline::RenderShadowBlurSize;
F32 LLPipeline::RenderSSAOScale;
U32 LLPipeline::RenderSSAOMaxScale;
F32 LLPipeline::RenderSSAOFactor;
LLVector3 LLPipeline::RenderSSAOEffect;
F32 LLPipeline::RenderShadowOffsetError;
F32 LLPipeline::RenderShadowBiasError;
F32 LLPipeline::RenderShadowOffset;
F32 LLPipeline::RenderShadowBias;
F32 LLPipeline::RenderSpotShadowOffset;
F32 LLPipeline::RenderSpotShadowBias;
LLDrawable* LLPipeline::RenderSpotLight = nullptr;
F32 LLPipeline::RenderEdgeDepthCutoff;
F32 LLPipeline::RenderEdgeNormCutoff;
LLVector3 LLPipeline::RenderShadowGaussian;
F32 LLPipeline::RenderShadowBlurDistFactor;
bool LLPipeline::RenderDeferredAtmospheric;
F32 LLPipeline::RenderHighlightFadeTime;
F32 LLPipeline::RenderFarClip;
LLVector3 LLPipeline::RenderShadowSplitExponent;
F32 LLPipeline::RenderShadowErrorCutoff;
F32 LLPipeline::RenderShadowFOVCutoff;
bool LLPipeline::CameraOffset;
F32 LLPipeline::CameraMaxCoF;
F32 LLPipeline::CameraDoFResScale;
LLVector3 LLPipeline::RenderVignette;
F32 LLPipeline::RenderAutoHideSurfaceAreaLimit;
bool LLPipeline::RenderScreenSpaceReflections;
S32 LLPipeline::RenderScreenSpaceReflectionIterations;
F32 LLPipeline::RenderScreenSpaceReflectionRayStep;
F32 LLPipeline::RenderScreenSpaceReflectionDistanceBias;
F32 LLPipeline::RenderScreenSpaceReflectionDepthRejectBias;
F32 LLPipeline::RenderScreenSpaceReflectionAdaptiveStepMultiplier;
S32 LLPipeline::RenderScreenSpaceReflectionGlossySamples;
S32 LLPipeline::RenderBufferVisualization;
bool LLPipeline::RenderMirrors;
S32 LLPipeline::RenderHeroProbeUpdateRate;
S32 LLPipeline::RenderHeroProbeConservativeUpdateMultiplier;
bool LLPipeline::RenderAvatarCloth;
bool LLPipeline::RenderRTXContactShadows;
bool LLPipeline::RenderRTXReplaceShadows;
F32  LLPipeline::RenderRTXShadowPenumbra;
F32  LLPipeline::RenderRTXShadowClarity;
bool LLPipeline::RenderVolumetricRays;
F32  LLPipeline::RenderVolumetricDensity;
bool LLPipeline::RenderUseGTAO;
F32  LLPipeline::RenderGTAORadius;
bool LLPipeline::RenderUseSSGI;
F32  LLPipeline::RenderSSGIBounceIntensity;
F32  LLPipeline::RenderSSGIRadius;
bool LLPipeline::RenderUseSSS;
F32  LLPipeline::RenderSSSSkinIntensity;
F32  LLPipeline::RenderSSSFoliageIntensity;
F32  LLPipeline::RenderSSGIEmissiveBounce;
bool LLPipeline::RenderRTXLocalContactShadows;
bool LLPipeline::RenderSpecularOcclusion;
bool LLPipeline::RenderCinematicEyeAdaptation;
bool LLPipeline::RenderWaterCaustics;
F32  LLPipeline::RenderWaterCausticsIntensity;
bool LLPipeline::RenderWaterPBRFresnel;
bool LLPipeline::RenderCloudShadows;
F32  LLPipeline::RenderCloudShadowStrength;
bool LLPipeline::RenderLitParticles;
LLTrace::EventStatHandle<S64> LLPipeline::sStatBatchSize("renderbatchsize");

// const U32 LLPipeline::MAX_PREVIEW_WIDTH = 512;
constexpr U32 LLPipeline::MAX_PREVIEW_WIDTH = 2048;
constexpr U32 LLPipeline::MAX_PREVIEW_HEIGHT = 2048;

const F32 BACKLIGHT_DAY_MAGNITUDE_OBJECT = 0.1f;
const F32 BACKLIGHT_NIGHT_MAGNITUDE_OBJECT = 0.08f;
const F32 ALPHA_BLEND_CUTOFF = 0.598f;
const F32 DEFERRED_LIGHT_FALLOFF = 0.5f;
const U32 DEFERRED_VB_MASK = LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_TEXCOORD0 | LLVertexBuffer::MAP_TEXCOORD1;

extern S32 gBoxFrame;
extern bool gDisplaySwapBuffers;
extern bool gDebugGL;
extern bool gCubeSnapshot;
extern bool gSnapshotNoPost;

bool    gAvatarBacklight = false;

bool    gDebugPipeline = false;
LLPipeline gPipeline;
const LLMatrix4* gGLLastMatrix = NULL;

LLTrace::BlockTimerStatHandle FTM_RENDER_GEOMETRY("Render Geometry");
LLTrace::BlockTimerStatHandle FTM_RENDER_GRASS("Grass");
LLTrace::BlockTimerStatHandle FTM_RENDER_INVISIBLE("Invisible");
LLTrace::BlockTimerStatHandle FTM_RENDER_SHINY("Shiny");
LLTrace::BlockTimerStatHandle FTM_RENDER_SIMPLE("Simple");
LLTrace::BlockTimerStatHandle FTM_RENDER_TERRAIN("Terrain");
LLTrace::BlockTimerStatHandle FTM_RENDER_TREES("Trees");
LLTrace::BlockTimerStatHandle FTM_RENDER_UI("UI");
LLTrace::BlockTimerStatHandle FTM_RENDER_WATER("Water");
LLTrace::BlockTimerStatHandle FTM_RENDER_WL_SKY("Windlight Sky");
LLTrace::BlockTimerStatHandle FTM_RENDER_ALPHA("Alpha Objects");
LLTrace::BlockTimerStatHandle FTM_RENDER_CHARACTERS("Avatars");
LLTrace::BlockTimerStatHandle FTM_RENDER_BUMP("Bump");
LLTrace::BlockTimerStatHandle FTM_RENDER_MATERIALS("Render Materials");
LLTrace::BlockTimerStatHandle FTM_RENDER_FULLBRIGHT("Fullbright");
LLTrace::BlockTimerStatHandle FTM_RENDER_GLOW("Glow");
LLTrace::BlockTimerStatHandle FTM_GEO_UPDATE("Geo Update");
LLTrace::BlockTimerStatHandle FTM_POOLRENDER("RenderPool");
LLTrace::BlockTimerStatHandle FTM_POOLS("Pools");
LLTrace::BlockTimerStatHandle FTM_DEFERRED_POOLRENDER("RenderPool (Deferred)");
LLTrace::BlockTimerStatHandle FTM_DEFERRED_POOLS("Pools (Deferred)");
LLTrace::BlockTimerStatHandle FTM_POST_DEFERRED_POOLRENDER("RenderPool (Post)");
LLTrace::BlockTimerStatHandle FTM_POST_DEFERRED_POOLS("Pools (Post)");
LLTrace::BlockTimerStatHandle FTM_STATESORT("Sort Draw State");
LLTrace::BlockTimerStatHandle FTM_PIPELINE("Pipeline");
LLTrace::BlockTimerStatHandle FTM_CLIENT_COPY("Client Copy");
LLTrace::BlockTimerStatHandle FTM_RENDER_DEFERRED("Deferred Shading");

LLTrace::BlockTimerStatHandle FTM_RENDER_UI_HUD("HUD");
LLTrace::BlockTimerStatHandle FTM_RENDER_UI_3D("3D");
LLTrace::BlockTimerStatHandle FTM_RENDER_UI_2D("2D");

static LLTrace::BlockTimerStatHandle FTM_STATESORT_DRAWABLE("Sort Drawables");

static LLStaticHashedString sTint("tint");
static LLStaticHashedString sAmbiance("ambiance");
static LLStaticHashedString sAlphaScale("alpha_scale");
static LLStaticHashedString sNormMat("norm_mat");
static LLStaticHashedString sOffset("offset");
static LLStaticHashedString sScreenRes("screenRes");
static LLStaticHashedString sDelta("delta");
static LLStaticHashedString sDistFactor("dist_factor");
static LLStaticHashedString sKern("kern");
static LLStaticHashedString sKernScale("kern_scale");
static LLStaticHashedString sSmaaRTMetrics("SMAA_RT_METRICS");

//----------------------------------------

void drawBox(const LLVector4a& c, const LLVector4a& r);
void drawBoxOutline(const LLVector3& pos, const LLVector3& size);
U32 nhpo2(U32 v);
LLVertexBuffer* ll_create_cube_vb(U32 type_mask);

void display_update_camera();
//----------------------------------------

S32     LLPipeline::sCompiles = 0;

bool    LLPipeline::sPickAvatar = true;
bool    LLPipeline::sDynamicLOD = true;
bool    LLPipeline::sShowHUDAttachments = true;
bool    LLPipeline::sRenderMOAPBeacons = false;
bool    LLPipeline::sRenderPhysicalBeacons = true;
bool    LLPipeline::sRenderScriptedBeacons = false;
bool    LLPipeline::sRenderScriptedTouchBeacons = true;
bool    LLPipeline::sRenderParticleBeacons = false;
bool    LLPipeline::sRenderSoundBeacons = false;
bool    LLPipeline::sRenderRegionCornerBeacons = false; // <FS:PP> FIRE-33085 Region corner markers
bool    LLPipeline::sRenderBeacons = false;
bool    LLPipeline::sRenderHighlight = true;
LLRender::eTexIndex LLPipeline::sRenderHighlightTextureChannel = LLRender::DIFFUSE_MAP;
bool    LLPipeline::sForceOldBakedUpload = false;
S32     LLPipeline::sUseOcclusion = 0;
bool    LLPipeline::sAutoMaskAlphaDeferred = true;
bool    LLPipeline::sAutoMaskAlphaNonDeferred = false;
bool    LLPipeline::sRenderTransparentWater = true;
bool    LLPipeline::sBakeSunlight = false;
bool    LLPipeline::sNoAlpha = false;
bool    LLPipeline::sUseFarClip = true;
bool    LLPipeline::sShadowRender = false;
bool    LLPipeline::sRenderGlow = false;
bool    LLPipeline::sReflectionRender = false;
bool    LLPipeline::sDistortionRender = false;
bool    LLPipeline::sImpostorRender = false;
bool    LLPipeline::sImpostorRenderAlphaDepthPass = false;
bool    LLPipeline::sShowJellyDollAsImpostor = true;
bool    LLPipeline::sUnderWaterRender = false;
bool    LLPipeline::sTextureBindTest = false;
bool    LLPipeline::sRenderAttachedLights = true;
bool    LLPipeline::sRenderAttachedParticles = true;
bool    LLPipeline::sRenderDeferred = false;
bool    LLPipeline::sReflectionProbesEnabled = false;
S32     LLPipeline::sReflectionProbeLevel = (S32)LLReflectionMap::ProbeLevel::NONE; // <FS:Beq/> [FIRE-35070] Address progressive FPS loss.
S32     LLPipeline::sVisibleLightCount = 0;
bool    LLPipeline::sRenderingHUDs;
F32     LLPipeline::sDistortionWaterClipPlaneMargin = 1.0125f;
LLVector3 LLPipeline::sLastFocusPoint={};// <FS:Beq/> FIRE-16728 focus point lock & free focus DoF
bool    LLPipeline::sDoFEnabled = false;

F32 LLPipeline::sVolumeSAFrame = 0.f; // ZK LBG

bool    LLPipeline::sRenderParticles; // <FS:LO> flag to hold correct, user selected, status of particles
// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
bool    LLPipeline::sRenderTextures = true;
// [/SL:KB]

// EventHost API LLPipeline listener.
static LLPipelineListener sPipelineListener;

static LLCullResult* sCull = NULL;

void validate_framebuffer_object();

// Add color attachments for deferred rendering
// target -- RenderTarget to add attachments to
bool addDeferredAttachments(LLRenderTarget& target, bool for_impostor = false)
{
    U32 orm = GL_RGBA;
    U32 norm = GL_RGBA16;
    U32 emissive = GL_RGB16F;
    // <FS:Beq> FIRE-34483 additional fix
    if (target.getNumTextures() > 1)
    {
        LL_DEBUGS() << "LLPipeline::addDeferredAttachments() - target already has textures - skipping" << LL_ENDL;
        return true;
    }
    // </FS:Beq>
    static LLCachedControl<bool> has_emissive(gSavedSettings, "RenderEnableEmissiveBuffer", false);
    static LLCachedControl<bool> has_hdr(gSavedSettings, "RenderHDREnabled", true);
    bool hdr = has_hdr() && gGLManager.mGLVersion > 4.05f;

    if (!hdr)
    {
        norm = GL_RGB10_A2;
        emissive = GL_RGB;
    }

    bool valid = true;
    valid      = valid && target.addColorAttachment(orm);    // frag-data[1] specular OR PBR ORM
    valid      = valid && target.addColorAttachment(norm);
    if (has_emissive)
    {
        valid = valid && target.addColorAttachment(emissive); // frag_data[3] PBR emissive OR material env intensity
    }

    return valid;
}

LLPipeline::LLPipeline() :
    mBackfaceCull(false),
    mMatrixOpCount(0),
    mTextureMatrixOps(0),
    mNumVisibleNodes(0),
    mNumVisibleFaces(0),
    mPoissonOffset(0),

    mInitialized(false),
    mShadersLoaded(false),
    mTransformFeedbackPrimitives(0),
    mRenderDebugFeatureMask(0),
    mRenderDebugMask(0),
    mOldRenderDebugMask(0),
    mMeshDirtyQueryObject(0),
    mGroupQ1Locked(false),
    mResetVertexBuffers(false),
    mLastRebuildPool(NULL),
    mLightMask(0),
    mLightMovingMask(0)
{
    mNoiseMap = 0;
    mTrueNoiseMap = 0;
    mLightFunc = 0;

    for(U32 i = 0; i < 8; i++)
    {
        mHWLightColors[i] = LLColor4::black;
    }
}

void LLPipeline::connectRefreshCachedSettingsSafe(const std::string name)
{
    LLPointer<LLControlVariable> cntrl_ptr = gSavedSettings.getControl(name);
    if ( cntrl_ptr.isNull() )
    {
        LL_WARNS() << "Global setting name not found:" << name << LL_ENDL;
    }
    else
    {
        cntrl_ptr->getCommitSignal()->connect(boost::bind(&LLPipeline::refreshCachedSettings));
    }
}

void LLPipeline::init()
{
    refreshCachedSettings();

    mRT = &mMainRT;

    gOctreeMaxCapacity = gSavedSettings.getU32("OctreeMaxNodeCapacity");
    gOctreeMinSize = gSavedSettings.getF32("OctreeMinimumNodeSize");
    sDynamicLOD = gSavedSettings.getBOOL("RenderDynamicLOD");
    sRenderAttachedLights = gSavedSettings.getBOOL("RenderAttachedLights");
    sRenderAttachedParticles = gSavedSettings.getBOOL("RenderAttachedParticles");

    sRenderMOAPBeacons = gSavedSettings.getBOOL("moapbeacon");
    sRenderPhysicalBeacons = gSavedSettings.getBOOL("physicalbeacon");
    sRenderScriptedBeacons = gSavedSettings.getBOOL("scriptsbeacon");
    sRenderScriptedTouchBeacons = gSavedSettings.getBOOL("scripttouchbeacon");
    sRenderParticleBeacons = gSavedSettings.getBOOL("particlesbeacon");
    sRenderSoundBeacons = gSavedSettings.getBOOL("soundsbeacon");
    sRenderRegionCornerBeacons = gSavedSettings.getBOOL("fsregioncornerbeacons"); // <FS:PP> FIRE-33085 Region corner markers
    sRenderBeacons = gSavedSettings.getBOOL("renderbeacons");
    sRenderHighlight = gSavedSettings.getBOOL("renderhighlights");

    mReflectionMapManager.refreshSettings();

    mInitialized = true;

    stop_glerror();

    //create render pass pools
    getPool(LLDrawPool::POOL_WATEREXCLUSION);
    getPool(LLDrawPool::POOL_ALPHA_PRE_WATER);
    getPool(LLDrawPool::POOL_ALPHA_POST_WATER);
    getPool(LLDrawPool::POOL_SIMPLE);
    getPool(LLDrawPool::POOL_ALPHA_MASK);
    getPool(LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK);
    getPool(LLDrawPool::POOL_GRASS);
    getPool(LLDrawPool::POOL_FULLBRIGHT);
    getPool(LLDrawPool::POOL_BUMP);
    getPool(LLDrawPool::POOL_MATERIALS);
    getPool(LLDrawPool::POOL_GLOW);
    getPool(LLDrawPool::POOL_GLTF_PBR);
    getPool(LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK);

    resetFrameStats();

    if (gSavedSettings.getBOOL("DisableAllRenderFeatures"))
    {
        clearAllRenderDebugFeatures();
    }
    else
    {
        setAllRenderDebugFeatures(); // By default, all debugging features on
    }
    clearAllRenderDebugDisplays(); // All debug displays off

    sRenderParticles = true; // <FS:LO> flag to hold correct, user selected, status of particles

    if (gSavedSettings.getBOOL("DisableAllRenderTypes"))
    {
        clearAllRenderTypes();
    }
    else if (gNonInteractive)
    {
        clearAllRenderTypes();
    }
    else
    {
        setAllRenderTypes(); // By default, all rendering types start enabled
    }

    // make sure RenderPerformanceTest persists (hackity hack hack)
    // disables non-object rendering (UI, sky, water, etc)
    if (gSavedSettings.getBOOL("RenderPerformanceTest"))
    {
        gSavedSettings.setBOOL("RenderPerformanceTest", false);
        gSavedSettings.setBOOL("RenderPerformanceTest", true);
    }

    mOldRenderDebugMask = mRenderDebugMask;

    mBackfaceCull = true;

    // Enable features
    LLViewerShaderMgr::instance()->setShaders();

    for (U32 i = 0; i < 2; ++i)
    {
        mSpotLightFade[i] = 1.f;
    }

    if (mCubeVB.isNull())
    {
        mCubeVB = ll_create_cube_vb(LLVertexBuffer::MAP_VERTEX);
    }

    // <FS:Ansariel> Reset VB during TP
    //mDeferredVB = new LLVertexBuffer(DEFERRED_VB_MASK);
    //mDeferredVB->allocateBuffer(8, 0);
    initDeferredVB();
    // </FS:Ansariel>

    {
        mScreenTriangleVB = new LLVertexBuffer(LLVertexBuffer::MAP_VERTEX);
        mScreenTriangleVB->allocateBuffer(3, 0);
        LLStrider<LLVector3> vert;
        mScreenTriangleVB->getVertexStrider(vert);

        vert[0].set(-1, 1, 0);
        vert[1].set(-1, -3, 0);
        vert[2].set(3, 1, 0);

        mScreenTriangleVB->unmapBuffer();
    }

    //
    // Update all settings to trigger a cached settings refresh
    //
    connectRefreshCachedSettingsSafe("RenderAutoMaskAlphaDeferred");
    connectRefreshCachedSettingsSafe("RenderAutoMaskAlphaNonDeferred");
    connectRefreshCachedSettingsSafe("RenderUseFarClip");
    connectRefreshCachedSettingsSafe("RenderAvatarMaxNonImpostors");
    connectRefreshCachedSettingsSafe("UseOcclusion");
    // DEPRECATED -- connectRefreshCachedSettingsSafe("WindLightUseAtmosShaders");
    // DEPRECATED -- connectRefreshCachedSettingsSafe("RenderDeferred");
    connectRefreshCachedSettingsSafe("RenderDeferredSunWash");
    connectRefreshCachedSettingsSafe("RenderFSAAType");
    connectRefreshCachedSettingsSafe("RenderResolutionDivisor");
// [SL:KB] - Patch: Settings-RenderResolutionMultiplier | Checked: Catznip-5.4
    connectRefreshCachedSettingsSafe("RenderResolutionMultiplier");
// [/SL:KB]
    connectRefreshCachedSettingsSafe("RenderUIBuffer");
    connectRefreshCachedSettingsSafe("RenderShadowDetail");
    connectRefreshCachedSettingsSafe("RenderShadowSplits");
    connectRefreshCachedSettingsSafe("RenderDeferredSSAO");
    connectRefreshCachedSettingsSafe("RenderShadowResolutionScale");
    connectRefreshCachedSettingsSafe("RenderDelayCreation");
//  connectRefreshCachedSettingsSafe("RenderAnimateRes"); <FS:Beq> FIRE-23122 BUG-225920 Remove broken RenderAnimateRes functionality.
    connectRefreshCachedSettingsSafe("FreezeTime");
    connectRefreshCachedSettingsSafe("DebugBeaconLineWidth");
    connectRefreshCachedSettingsSafe("RenderHighlightBrightness");
    connectRefreshCachedSettingsSafe("RenderHighlightColor");
    connectRefreshCachedSettingsSafe("RenderHighlightThickness");
    connectRefreshCachedSettingsSafe("RenderSpotLightsInNondeferred");
    connectRefreshCachedSettingsSafe("PreviewAmbientColor");
    connectRefreshCachedSettingsSafe("PreviewDiffuse0");
    connectRefreshCachedSettingsSafe("PreviewSpecular0");
    connectRefreshCachedSettingsSafe("PreviewDiffuse1");
    connectRefreshCachedSettingsSafe("PreviewSpecular1");
    connectRefreshCachedSettingsSafe("PreviewDiffuse2");
    connectRefreshCachedSettingsSafe("PreviewSpecular2");
    connectRefreshCachedSettingsSafe("PreviewDirection0");
    connectRefreshCachedSettingsSafe("PreviewDirection1");
    connectRefreshCachedSettingsSafe("PreviewDirection2");
    connectRefreshCachedSettingsSafe("RenderGlowMaxExtractAlpha");
    connectRefreshCachedSettingsSafe("RenderGlowWarmthAmount");
    connectRefreshCachedSettingsSafe("RenderGlowLumWeights");
    connectRefreshCachedSettingsSafe("RenderGlowWarmthWeights");
    connectRefreshCachedSettingsSafe("RenderGlowResolutionPow");
    connectRefreshCachedSettingsSafe("RenderGlowIterations");
    connectRefreshCachedSettingsSafe("RenderGlowWidth");
    connectRefreshCachedSettingsSafe("RenderGlowStrength");
    connectRefreshCachedSettingsSafe("RenderGlowNoise");
    connectRefreshCachedSettingsSafe("RenderDepthOfField");
    connectRefreshCachedSettingsSafe("RenderDepthOfFieldInEditMode");
    connectRefreshCachedSettingsSafe("CameraFocusTransitionTime");
    connectRefreshCachedSettingsSafe("CameraFNumber");
    connectRefreshCachedSettingsSafe("CameraFocalLength");
    connectRefreshCachedSettingsSafe("CameraFieldOfView");
    connectRefreshCachedSettingsSafe("RenderShadowNoise");
    connectRefreshCachedSettingsSafe("RenderShadowBlurSize");
    connectRefreshCachedSettingsSafe("RenderSSAOScale");
    connectRefreshCachedSettingsSafe("RenderSSAOMaxScale");
    connectRefreshCachedSettingsSafe("RenderSSAOFactor");
    connectRefreshCachedSettingsSafe("RenderSSAOEffect");
    connectRefreshCachedSettingsSafe("RenderShadowOffsetError");
    connectRefreshCachedSettingsSafe("RenderShadowBiasError");
    connectRefreshCachedSettingsSafe("RenderShadowOffset");
    connectRefreshCachedSettingsSafe("RenderShadowBias");
    connectRefreshCachedSettingsSafe("RenderSpotShadowOffset");
    connectRefreshCachedSettingsSafe("RenderSpotShadowBias");
    connectRefreshCachedSettingsSafe("RenderEdgeDepthCutoff");
    connectRefreshCachedSettingsSafe("RenderEdgeNormCutoff");
    connectRefreshCachedSettingsSafe("RenderShadowGaussian");
    connectRefreshCachedSettingsSafe("RenderShadowBlurDistFactor");
    connectRefreshCachedSettingsSafe("RenderDeferredAtmospheric");
    connectRefreshCachedSettingsSafe("RenderHighlightFadeTime");
    connectRefreshCachedSettingsSafe("RenderFarClip");
    connectRefreshCachedSettingsSafe("RenderShadowSplitExponent");
    connectRefreshCachedSettingsSafe("RenderShadowErrorCutoff");
    connectRefreshCachedSettingsSafe("RenderShadowFOVCutoff");
    connectRefreshCachedSettingsSafe("CameraOffset");
    connectRefreshCachedSettingsSafe("CameraMaxCoF");
    connectRefreshCachedSettingsSafe("CameraDoFResScale");
    connectRefreshCachedSettingsSafe("RenderAutoHideSurfaceAreaLimit");
    connectRefreshCachedSettingsSafe("RenderScreenSpaceReflections");
    connectRefreshCachedSettingsSafe("RenderScreenSpaceReflectionIterations");
    connectRefreshCachedSettingsSafe("RenderScreenSpaceReflectionRayStep");
    connectRefreshCachedSettingsSafe("RenderScreenSpaceReflectionDistanceBias");
    connectRefreshCachedSettingsSafe("RenderScreenSpaceReflectionDepthRejectBias");
    connectRefreshCachedSettingsSafe("RenderScreenSpaceReflectionAdaptiveStepMultiplier");
    connectRefreshCachedSettingsSafe("RenderScreenSpaceReflectionGlossySamples");
    connectRefreshCachedSettingsSafe("RenderBufferVisualization");
    connectRefreshCachedSettingsSafe("RenderMirrors");
    connectRefreshCachedSettingsSafe("RenderHeroProbeUpdateRate");
    connectRefreshCachedSettingsSafe("RenderHeroProbeConservativeUpdateMultiplier");
    connectRefreshCachedSettingsSafe("RenderAvatarCloth");
    connectRefreshCachedSettingsSafe("RenderRTXContactShadows");
    connectRefreshCachedSettingsSafe("RenderRTXReplaceShadows");
    connectRefreshCachedSettingsSafe("RenderRTXShadowPenumbra");
    connectRefreshCachedSettingsSafe("RenderRTXShadowClarity");
    connectRefreshCachedSettingsSafe("RenderVolumetricRays");
    connectRefreshCachedSettingsSafe("RenderVolumetricDensity");
    connectRefreshCachedSettingsSafe("RenderUseGTAO");
    connectRefreshCachedSettingsSafe("RenderGTAORadius");
    connectRefreshCachedSettingsSafe("RenderUseSSGI");
    connectRefreshCachedSettingsSafe("RenderSSGIBounceIntensity");
    connectRefreshCachedSettingsSafe("RenderSSGIRadius");
    connectRefreshCachedSettingsSafe("RenderUseSSS");
    connectRefreshCachedSettingsSafe("RenderSSSSkinIntensity");
    connectRefreshCachedSettingsSafe("RenderSSSFoliageIntensity");
    connectRefreshCachedSettingsSafe("RenderSSGIEmissiveBounce");
    connectRefreshCachedSettingsSafe("RenderRTXLocalContactShadows");
    connectRefreshCachedSettingsSafe("RenderSpecularOcclusion");
    connectRefreshCachedSettingsSafe("RenderCinematicEyeAdaptation");
    connectRefreshCachedSettingsSafe("RenderWaterCaustics");
    connectRefreshCachedSettingsSafe("RenderWaterCausticsIntensity");
    connectRefreshCachedSettingsSafe("RenderWaterPBRFresnel");
    connectRefreshCachedSettingsSafe("RenderCloudShadows");
    connectRefreshCachedSettingsSafe("RenderCloudShadowStrength");
    connectRefreshCachedSettingsSafe("RenderLitParticles");
    connectRefreshCachedSettingsSafe("RenderDLSSMode");
    connectRefreshCachedSettingsSafe("FSRenderVignette");   // <FS:CR> Import Vignette from Exodus
    // <FS:Ansariel> Make change to RenderAttachedLights & RenderAttachedParticles instant
    connectRefreshCachedSettingsSafe("RenderAttachedLights");
    connectRefreshCachedSettingsSafe("RenderAttachedParticles");
    // </FS:Ansariel>
    // <FS:Beq> FIRE-16728 Add free aim mouse and focus lock
    connectRefreshCachedSettingsSafe("FSFocusPointFollowsPointer");
    connectRefreshCachedSettingsSafe("FSFocusPointLocked");
    // </FS:Beq>
    // <FS:PP> FIRE-33085 Region corner markers
    connectRefreshCachedSettingsSafe("fsregioncornerbeacons");
    // </FS:PP>
    // <FS:PP> FIRE-36767 Sync beacon settings when changed via debug settings
    connectRefreshCachedSettingsSafe("physicalbeacon");
    connectRefreshCachedSettingsSafe("scriptsbeacon");
    connectRefreshCachedSettingsSafe("scripttouchbeacon");
    connectRefreshCachedSettingsSafe("soundsbeacon");
    connectRefreshCachedSettingsSafe("particlesbeacon");
    connectRefreshCachedSettingsSafe("moapbeacon");
    connectRefreshCachedSettingsSafe("renderbeacons");
    connectRefreshCachedSettingsSafe("renderhighlights");
    // </FS:PP>

    LLPointer<LLControlVariable> cntrl_ptr = gSavedSettings.getControl("CollectFontVertexBuffers");
    if (cntrl_ptr.notNull())
    {
        cntrl_ptr->getCommitSignal()->connect([](LLControlVariable* control, const LLSD& value, const LLSD& previous)
        {
            bool enable_buffers = control->getValue().asBoolean();
            LLFontVertexBuffer::enableBufferCollection(enable_buffers);
            LLFontWidthBuffer::enableBufferCollection(enable_buffers);
        });
    }
}

LLPipeline::~LLPipeline()
{
}

namespace
{
    std::vector<LLPointer<LLDrawable>> sUrgentSelfBuildQ;

    bool firedodoIsSelfOrSelfAttachmentDrawable(const LLDrawable* drawablep)
    {
        if (!gAgentAvatarp || gAgentAvatarp->isDead() || !drawablep || drawablep->isDead())
        {
            return false;
        }
        if (drawablep->isSpatialBridge())
        {
            const LLDrawable* root = static_cast<const LLSpatialBridge*>(drawablep)->mDrawable;
            if (!root || root->isDead())
            {
                return false;
            }
            drawablep = root;
        }
        const LLViewerObject* vobj = drawablep->getVObj();
        if (!vobj || vobj->isDead())
        {
            return false;
        }
        if (vobj == gAgentAvatarp)
        {
            return true;
        }
        if (vobj->isAvatar())
        {
            const LLVOAvatar* av = const_cast<LLViewerObject*>(vobj)->asAvatar();
            return av && av->isSelf();
        }
        if (vobj->isAttachment())
        {
            const LLVOAvatar* av = const_cast<LLViewerObject*>(vobj)->getAvatar();
            if (av)
            {
                return av->isSelf();
            }
        }
        const LLDrawable* parent = drawablep->getParent();
        if (parent && !parent->isDead())
        {
            const LLViewerObject* pvobj = parent->getVObj();
            if (pvobj && !pvobj->isDead())
            {
                if (pvobj == gAgentAvatarp)
                {
                    return true;
                }
                const LLVOAvatar* av = pvobj->isAvatar()
                    ? const_cast<LLViewerObject*>(pvobj)->asAvatar()
                    : const_cast<LLViewerObject*>(pvobj)->getAvatar();
                if (av)
                {
                    return av->isSelf();
                }
            }
        }
        return false;
    }

    bool firedodoIsSelfAvatarSpatialGroup(LLSpatialGroup* group)
    {
        if (!group || group->isDead())
        {
            return false;
        }
        if (isAgentAvatarValid() &&
            group->mAvatarp == static_cast<const LLVOAvatar*>(gAgentAvatarp.get()))
        {
            return true;
        }
        if (LLSpatialPartition* part = group->getSpatialPartition())
        {
            if (LLSpatialBridge* bridge = part->asBridge())
            {
                if (firedodoIsSelfOrSelfAttachmentDrawable(bridge))
                {
                    return true;
                }
            }
        }
        U32 checked = 0u;
        for (LLSpatialGroup::element_iter it = group->getDataBegin();
             it != group->getDataEnd() && checked < 64u;
             ++it, ++checked)
        {
            LLViewerOctreeEntry* entry = *it;
            LLDrawable* drawablep = entry ? static_cast<LLDrawable*>(entry->getDrawable()) : nullptr;
            if (firedodoIsSelfOrSelfAttachmentDrawable(drawablep))
            {
                return true;
            }
        }
        return false;
    }

    void firedodoQueueUrgentSelfBuildDrawable(LLDrawable* drawablep)
    {
        if (!drawablep || drawablep->isDead())
        {
            return;
        }
        for (const auto& existing : sUrgentSelfBuildQ)
        {
            if (existing.get() == drawablep)
            {
                return;
            }
        }
        sUrgentSelfBuildQ.emplace_back(drawablep);
    }

    firedodo_step2a_cache::PriorityRebuildQueueScheduler sD3D12PriorityRebuildScheduler;
    LLSpatialGroup::sg_vector_t sDeferredSuppressedQ1;
    // Round 136: Holds mBuildQ1 drawables owned by settled suppressed impostors / Animated Proxies
    // out of mBuildQ1 so updateGeom, postSort (pQ), and render_hud_attachments (hudAtt) never
    // re-scan thousands of suppressed proxy drawables every frame!
    std::vector<LLPointer<LLDrawable>> sDeferredSuppressedBuildQ1;
}

void LLPipeline::cleanup()
{
    assertInitialized();

    mGroupQ1.clear() ;
    sDeferredSuppressedQ1.clear();
    sDeferredSuppressedBuildQ1.clear();
    sD3D12PriorityRebuildScheduler.reset();
    sUrgentSelfBuildQ.clear();

    for(pool_set_t::iterator iter = mPools.begin();
        iter != mPools.end(); )
    {
        pool_set_t::iterator curiter = iter++;
        LLDrawPool* poolp = *curiter;
        if (poolp->isFacePool())
        {
            LLFacePool* face_pool = (LLFacePool*) poolp;
            if (face_pool->mReferences.empty())
            {
                mPools.erase(curiter);
                removeFromQuickLookup( poolp );
                delete poolp;
            }
        }
        else
        {
            mPools.erase(curiter);
            removeFromQuickLookup( poolp );
            delete poolp;
        }
    }

    if (!mTerrainPools.empty())
    {
        LL_WARNS() << "Terrain Pools not cleaned up" << LL_ENDL;
    }
    if (!mTreePools.empty())
    {
        LL_WARNS() << "Tree Pools not cleaned up" << LL_ENDL;
    }

    delete mAlphaPoolPreWater;
    mAlphaPoolPreWater = nullptr;
    delete mAlphaPoolPostWater;
    mAlphaPoolPostWater = nullptr;
    delete mSkyPool;
    mSkyPool = NULL;
    delete mTerrainPool;
    mTerrainPool = NULL;
    delete mWaterPool;
    mWaterPool = NULL;
    delete mSimplePool;
    mSimplePool = NULL;
    delete mFullbrightPool;
    mFullbrightPool = NULL;
    delete mGlowPool;
    mGlowPool = NULL;
    delete mBumpPool;
    mBumpPool = NULL;
    // don't delete wl sky pool it was handled above in the for loop
    //delete mWLSkyPool;
    mWLSkyPool = NULL;
    delete mWaterExclusionPool;
    mWaterExclusionPool = nullptr;

    releaseGLBuffers();

    mFaceSelectImagep = NULL;

    mMovedList.clear();
    mMovedBridge.clear();
    mShiftList.clear();

    mInitialized = false;

    mDeferredVB = NULL;
    mScreenTriangleVB = nullptr;

    mCubeVB = NULL;

    mReflectionMapManager.cleanup();
    mHeroProbeManager.cleanup();
}

//============================================================================

void LLPipeline::destroyGL()
{
    stop_glerror();
    unloadShaders();
    mHighlightFaces.clear();

    resetDrawOrders();

    releaseGLBuffers();

    if (mMeshDirtyQueryObject)
    {
#if !LL_WINDOWS
        extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
        if (!firedodoIsNativeD3D12ZeroGlModeActive())
        {
            glDeleteQueries(1, &mMeshDirtyQueryObject);
        }
#endif
        mMeshDirtyQueryObject = 0;
    }
}

void LLPipeline::requestResizeScreenTexture()
{
    gResizeScreenTexture = true;
}

void LLPipeline::requestResizeShadowTexture()
{
    gResizeShadowTexture = true;
}

extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
extern void firedodoSetNativeUiTrackedPolygonWireframe(bool wireframe) noexcept;

namespace
{
inline bool firedodoPipelineSkipRawGlState() noexcept
{
    return firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive();
}

inline void firedodoPipelineSetPolygonWireframe(bool wireframe) noexcept
{
    if (firedodoPipelineSkipRawGlState())
    {
        firedodoSetNativeUiTrackedPolygonWireframe(wireframe);
    }
#if !LL_WINDOWS
    else
    {
        glPolygonMode(GL_FRONT_AND_BACK, wireframe ? GL_LINE : GL_FILL);
    }
#endif
}

inline void firedodoPipelineSetPolygonOffset(F32 factor, F32 units) noexcept
{
#if !LL_WINDOWS
    if (!firedodoPipelineSkipRawGlState())
    {
        glPolygonOffset(factor, units);
    }
#else
    (void)factor;
    (void)units;
#endif
}

inline void firedodoPipelineSetPointSize(F32 size) noexcept
{
#if !LL_WINDOWS
    if (!firedodoPipelineSkipRawGlState())
    {
        glPointSize(size);
    }
#else
    (void)size;
#endif
}
} // namespace
extern bool firedodoIsNativeProbeCaptureActiveOrRequested() noexcept;
static bool sAllocatedMinimalD3D12FBOs = false;

void LLPipeline::resizeShadowTexture()
{
    releaseSunShadowTargets();
    releaseSpotShadowTargets();
    if (!firedodoIsNativeD3D12FullCutoverActive() || firedodoIsNativeProbeCaptureActiveOrRequested())
    {
        allocateShadowBuffer(mRT->screen.getWidth(), mRT->screen.getHeight()); // <FS:Beq> revert and correct previous shadowres fix that leads to FPS drop (FIRE-3200)
    }
    gResizeShadowTexture = false;
}

void LLPipeline::resizeScreenTexture()
{
    if (gPipeline.shadersLoaded())
    {
        GLuint resX = gViewerWindow->getWorldViewWidthRaw();
        GLuint resY = gViewerWindow->getWorldViewHeightRaw();

        const bool d3d12_full_cutover = firedodoIsNativeD3D12FullCutoverActive();
        const bool want_minimal_d3d12_fbos = d3d12_full_cutover && !firedodoIsNativeProbeCaptureActiveOrRequested();
        const bool effective_minimal_d3d12_fbos = want_minimal_d3d12_fbos;
        if (effective_minimal_d3d12_fbos &&
            sAllocatedMinimalD3D12FBOs &&
            !gCubeSnapshot &&
            mRT->deferredScreen.isComplete() &&
            mRT->screen.isComplete() &&
            mPreviewScreen.isComplete() &&
            mBakeMap.isComplete())
        {
            mRT->width = resX;
            mRT->height = resY;
            gResizeScreenTexture = false;
            return;
        }

// [SL:KB] - Patch: Settings-RenderResolutionMultiplier | Checked: Catznip-5.4
        GLuint scaledResX = resX;
        GLuint scaledResY = resY;
        if (!d3d12_full_cutover)
        {
            if ( (RenderResolutionDivisor > 1) && (RenderResolutionDivisor < resX) && (RenderResolutionDivisor < resY) )
            {
                scaledResX /= RenderResolutionDivisor;
                scaledResY /= RenderResolutionDivisor;
            }
            else if (RenderResolutionMultiplier > 0.f && RenderResolutionMultiplier < 1.f)
            {
                scaledResX = (GLuint)(scaledResX * RenderResolutionMultiplier);
                scaledResY = (GLuint)(scaledResY * RenderResolutionMultiplier);
            }
            // <FS:Firedodo> DLSS Internal Scaling
            else if (RenderFSAAType == 3)
            {
                FiredodoRenderBridge::getInstance().getDLSSRenderSize(
                    resX, resY, scaledResX, scaledResY);
            }
            // </FS:Firedodo>
        }
// [/SL:KB]

        const bool size_changed = effective_minimal_d3d12_fbos
            ? ((resX != mRT->width) || (resY != mRT->height))
            : ((scaledResX != mRT->screen.getWidth()) || (scaledResY != mRT->screen.getHeight()));
//      if (gResizeScreenTexture || (resX != mRT->screen.getWidth()) || (resY != mRT->screen.getHeight()))
// [SL:KB] - Patch: Settings-RenderResolutionMultiplier | Checked: Catznip-5.4
        if (gResizeScreenTexture || (want_minimal_d3d12_fbos != sAllocatedMinimalD3D12FBOs) || (effective_minimal_d3d12_fbos != sAllocatedMinimalD3D12FBOs) || size_changed)
// [/SL:KB]
        {
            releaseScreenBuffers();
            releaseSunShadowTargets();
            releaseSpotShadowTargets();
            allocateScreenBuffer(resX,resY);
            gResizeScreenTexture = false;
        }
    }
}

bool LLPipeline::allocateScreenBuffer(U32 resX, U32 resY)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DISPLAY;
    if ((mRT == &mMainRT) &&
        !gCubeSnapshot &&
        firedodoIsNativeD3D12FullCutoverActive() &&
        !firedodoIsNativeProbeCaptureActiveOrRequested() &&
        sAllocatedMinimalD3D12FBOs &&
        mRT->deferredScreen.isComplete() &&
        mRT->screen.isComplete() &&
        mPreviewScreen.isComplete() &&
        mBakeMap.isComplete())
    {
        mRT->width = resX;
        mRT->height = resY;
        return true;
    }
    eFBOStatus ret = doAllocateScreenBuffer(resX, resY);

    return ret == FBO_SUCCESS_FULLRES;
}


LLPipeline::eFBOStatus LLPipeline::doAllocateScreenBuffer(U32 resX, U32 resY)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DISPLAY;
    // try to allocate screen buffers at requested resolution and samples
    // - on failure, shrink number of samples and try again
    // - if not multisampled, shrink resolution and try again (favor X resolution over Y)
    // Make sure to call "releaseScreenBuffers" after each failure to cleanup the partially loaded state

    // refresh cached settings here to protect against inconsistent event handling order
    refreshCachedSettings();

    eFBOStatus ret = FBO_SUCCESS_FULLRES;
    if (!allocateScreenBufferInternal(resX, resY))
    {
        //failed to allocate at requested specification, return false
        ret = FBO_FAILURE;

        releaseScreenBuffers();

        //reduce resolution
        while (resY > 0 && resX > 0)
        {
            resY /= 2;
            if (allocateScreenBufferInternal(resX, resY))
            {
                return FBO_SUCCESS_LOWRES;
            }
            releaseScreenBuffers();

            resX /= 2;
            if (allocateScreenBufferInternal(resX, resY))
            {
                return FBO_SUCCESS_LOWRES;
            }
            releaseScreenBuffers();
        }

        LL_WARNS() << "Unable to allocate screen buffer at any resolution!" << LL_ENDL;
    }

    return ret;
}

bool LLPipeline::allocateScreenBufferInternal(U32 resX, U32 resY)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DISPLAY;

    static LLCachedControl<bool> has_hdr(gSavedSettings, "RenderHDREnabled", true);
    bool hdr = gGLManager.mGLVersion > 4.05f && has_hdr();
    const bool minimal_d3d12_fbos = (mRT == &mMainRT) && !gCubeSnapshot && firedodoIsNativeD3D12FullCutoverActive() && !firedodoIsNativeProbeCaptureActiveOrRequested();
    const bool use_minimal_d3d12_fbos = minimal_d3d12_fbos;
    if (mRT == &mMainRT)
    { // hacky -- allocate auxillary buffer
        if (use_minimal_d3d12_fbos)
        {
            mAuxillaryRT.screen.release();
            mAuxillaryRT.deferredScreen.release();
            mAuxillaryRT.deferredLight.release();
            mAuxillaryRT.deferredVelocity.release();
            mHeroProbeRT.screen.release();
            mHeroProbeRT.deferredScreen.release();
            mHeroProbeRT.deferredLight.release();
            mHeroProbeRT.deferredVelocity.release();
            mReflectionMapManager.mRenderTarget.release();
            mReflectionMapManager.mMipChain.clear();
            if (mReflectionMapManager.mTexture.notNull() || mReflectionMapManager.mIrradianceMaps.notNull())
            {
                mReflectionMapManager.mTexture = nullptr;
                mReflectionMapManager.mIrradianceMaps = nullptr;
                mReflectionMapManager.mUpdatingProbe = nullptr;
                mReflectionMapManager.mUpdatingFace = 0;
                mReflectionMapManager.mReset = true;
                for (auto& probe : mReflectionMapManager.mProbes)
                {
                    if (probe.notNull())
                    {
                        probe->mComplete = false;
                        probe->mProbeIndex = -1;
                        probe->mCubeArray = nullptr;
                        probe->mCubeIndex = -1;
                    }
                }
            }
            mHeroProbeManager.mRenderTarget.release();
            mHeroProbeManager.mMipChain.clear();
            mHeroProbeManager.mTexture = nullptr;
            if (mHeroProbeManager.mDefaultProbe.notNull())
            {
                mHeroProbeManager.mDefaultProbe->mCubeArray = nullptr;
                mHeroProbeManager.mDefaultProbe->mCubeIndex = -1;
            }
        }
        else
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("check reflection map setup"); // <FS:Beq/> improve Tracy scoping

            gCubeSnapshot = true;

            if (sReflectionProbesEnabled)
            {
                mReflectionMapManager.initReflectionMaps();
            }

            mRT = &mAuxillaryRT;
            U32 res = mReflectionMapManager.mProbeResolution * 4;  //multiply by 4 because probes will be 16x super sampled
            allocateScreenBufferInternal(res, res);

            if (RenderMirrors)
            {
                mHeroProbeManager.initReflectionMaps();
                res = mHeroProbeManager.mProbeResolution;  // We also scale the hero probe RT to the probe res since we don't super sample it.
                mRT = &mHeroProbeRT;
                static LLCachedControl<bool> sUsePlanar(gSavedSettings, "RenderPlanarMirrors", true);
                U32 res_y = (sUsePlanar && resX > 0 && resY > 0) ? llmax((U32)64, (U32)llround((F32)res * (F32)resY / (F32)resX)) : res;
                allocateScreenBufferInternal(res, res_y);
            }

            mRT = &mMainRT;
            gCubeSnapshot = false;
        }
    }

    // remember these dimensions
    mRT->width = resX;
    mRT->height = resY;

    const U32 uiResX = resX;
    const U32 uiResY = resY;

    if (use_minimal_d3d12_fbos)
    {
        const U32 gl3dResX = 16u;
        const U32 gl3dResY = 16u;
        if (sAllocatedMinimalD3D12FBOs && mRT->deferredScreen.isComplete() && mRT->deferredScreen.getWidth() == gl3dResX && mRT->screen.isComplete() && mRT->screen.getWidth() == gl3dResX && mPreviewScreen.isComplete() && mBakeMap.isComplete()) return true;
        if (!mRT->deferredScreen.allocate(gl3dResX, gl3dResY, GL_RGBA, true)) return false;
        if (!addDeferredAttachments(mRT->deferredScreen)) return false;

                if (!mRT->screen.allocate(gl3dResX, gl3dResY, GL_RGBA16F)) return false;
        mRT->deferredScreen.shareDepthBuffer(mRT->screen);
        mRT->deferredVelocity.release();
        mRT->deferredLight.release();
        releaseSunShadowTargets();
        releaseSpotShadowTargets();

        mUIScreen.release();
        mFXAAMap.release();
        mSMAABlendBuffer.release();
        mDLSSOutputTarget.release();
        mWaterDis.release();
        mSceneMap.release();
        mPostPingMap.release();
        mPostPongMap.release();
        mWaterExclusionMask.release();
        mDownResMap.release();
        mPreviewScreen.allocate(MAX_PREVIEW_WIDTH, MAX_PREVIEW_HEIGHT, GL_RGBA, true);
        mBakeMap.allocate(LLAvatarAppearanceDefines::SCRATCH_TEX_WIDTH, LLAvatarAppearanceDefines::SCRATCH_TEX_HEIGHT, GL_RGBA);
        sAllocatedMinimalD3D12FBOs = use_minimal_d3d12_fbos;
        if (gSavedSettings.getBOOL("SimulateFBOFailure"))
        {
            return false;
        }
        gGL.getTexUnit(0)->disable();
        stop_glerror();
        return true;
    }

    U32 res_mod = RenderResolutionDivisor;

    //<FS:TS> FIRE-7066: RenderResolutionDivisor broken if higher than
    //      smallest screen dimension
    if (res_mod >= resX)
    {
        res_mod = resX - 1;
    }
    if (res_mod >= resY)
    {
        res_mod = resY - 1;
    }
    //</FS:TS> FIRE-7066

    if (res_mod > 1 && res_mod < resX && res_mod < resY)
    {
        resX /= res_mod;
        resY /= res_mod;
    }
// [SL:KB] - Patch: Settings-RenderResolutionMultiplier | Checked: Catznip-5.4
    else if (RenderResolutionMultiplier > 0.f && RenderResolutionMultiplier < 1.f)
    {
        resX = (GLuint)(resX * RenderResolutionMultiplier);
        resY = (GLuint)(resY * RenderResolutionMultiplier);
    }
// [/SL:KB]
    // <FS:Firedodo> DLSS Internal Resolution Scaling
    else if (RenderFSAAType == 3 && mRT == &mMainRT && !firedodoIsNativeD3D12FullCutoverActive())
    {
        U32 dlssRenderWidth = resX;
        U32 dlssRenderHeight = resY;
        FiredodoRenderBridge::getInstance().getDLSSRenderSize(
            mRT->width, mRT->height, dlssRenderWidth, dlssRenderHeight);
        resX = dlssRenderWidth;
        resY = dlssRenderHeight;
    }
    // </FS:Firedodo>

    S32 shadow_detail = RenderShadowDetail;
    bool ssao = RenderDeferredSSAO;

    //allocate deferred rendering color buffers
    if (!mRT->deferredScreen.allocate(resX, resY, GL_RGBA, true)) return false;
    if (!addDeferredAttachments(mRT->deferredScreen)) return false;

    GLuint screenFormat = hdr ? GL_RGBA16F : GL_RGBA;

    if (!mRT->screen.allocate(resX, resY, GL_RGBA16F)) return false;

    mRT->deferredScreen.shareDepthBuffer(mRT->screen);

    // <FS:Firedodo> Allocate 2-channel 16-bit float velocity buffer for 3D guidance & DLSS
    if (!mRT->deferredVelocity.allocate(resX, resY, GL_RG16F, false)) return false;
    // </FS:Firedodo>

    // <FS:Beq> restore setSphere
    // if (hdr || shadow_detail > 0 || ssao || RenderDepthOfField))
    if (hdr || shadow_detail > 0 || ssao || RenderDepthOfField || RlvActions::hasPostProcess())
    // </FS:Beq>
    { //only need mRT->deferredLight for shadows OR ssao OR dof OR fxaa
        if (!mRT->deferredLight.allocate(resX, resY, screenFormat)) return false;
    }
    else
    {
        mRT->deferredLight.release();
    }

    allocateShadowBuffer(resX, resY);

    if (!gCubeSnapshot) // hack to not re-allocate various targets for cube snapshots
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("non-cube allocations"); // <FS:Beq/> improve Tracy scoping
        if (RenderUIBuffer)
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("UIBuffer"); // <FS:Beq/> improve Tracy scoping
            if (!mUIScreen.allocate(resX, resY, GL_RGBA))
            {
                return false;
            }
        }

        if (RenderFSAAType > 0)
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("FSAABuffer"); // <FS:Beq/> improve Tracy scoping
            if (!mFXAAMap.allocate(resX, resY, GL_RGBA)) return false;
            if (RenderFSAAType == 2 || RenderFSAAType == 3)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("SMAABuffer"); // <FS:Beq/> improve Tracy scoping
                if (!mSMAABlendBuffer.allocate(resX, resY, GL_RGBA, false)) return false;
            }
            // <FS:Firedodo> Allocate native resolution target for DLSS
            if (RenderFSAAType == 3)
            {
                if (!mDLSSOutputTarget.allocate(mRT->width, mRT->height, GL_RGBA)) return false;
            }
            // </FS:Firedodo>
        }
        else
        {
            mFXAAMap.release();
            mSMAABlendBuffer.release();
            mDLSSOutputTarget.release();
        }

        //water reflection texture (always needed as scratch space whether or not transparent water is enabled)
        mWaterDis.allocate(resX, resY, screenFormat, true);

        if(RenderScreenSpaceReflections || RenderUseSSGI)
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("SSRBuffer"); // <FS:Beq/> improve Tracy scoping
            mSceneMap.allocate(resX, resY, screenFormat, true);
        }
        else
        {
            mSceneMap.release();
        }

        {LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("mPostMapBuffer"); // <FS:Beq/> improve Tracy scoping
        // DLSS resolves into mDLSSOutputTarget at display resolution. Keep one
        // post-process ping target at that resolution for the stages that run
        // after the upscale, while mPostPongMap remains the low-res input.
        U32 postPingWidth = RenderFSAAType == 3 ? mRT->width : resX;
        U32 postPingHeight = RenderFSAAType == 3 ? mRT->height : resY;
        mPostPingMap.allocate(postPingWidth, postPingHeight, GL_RGBA);
        mPostPongMap.allocate(resX, resY, GL_RGBA);
        } // <FS:Beq/> improve Tracy scoping
        // The water exclusion mask needs its own depth buffer so we can take care of the problem of multiple water planes.
        // Should we ever make water not just a plane, it also aids with that as well as the water planes will be rendered into the mask.
        // Why do we do this? Because it saves us some janky logic in the exclusion shader when we generate the mask.
        // Regardless, this should always only be an R8 texture unless we choose to start having multiple kinds of exclusion that 8 bits can't handle.
        // - Geenz 2025-02-06
        bool success = mWaterExclusionMask.allocate(resX, resY, GL_R8, true);

        assert(success);

        // used to scale down textures
        // See LLViwerTextureList::updateImagesCreateTextures and LLImageGL::scaleDown
        {LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("DownResBuffer");// <FS:Beq/> create an independent preview screen target
        mDownResMap.allocate(1024, 1024, GL_RGBA);
        }// <FS:Beq/> create an independent preview screen target

        // <FS:Beq> create an independent preview screen target
        {LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("PreviewScreenBuffer");
        mPreviewScreen.allocate(MAX_PREVIEW_WIDTH, MAX_PREVIEW_HEIGHT, GL_RGBA, true);
        } // </FS:Beq>
        {LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("BakeMapBuffer");// <FS:Beq/> create an independent preview screen target
        mBakeMap.allocate(LLAvatarAppearanceDefines::SCRATCH_TEX_WIDTH, LLAvatarAppearanceDefines::SCRATCH_TEX_HEIGHT, GL_RGBA);
        }// <FS:Beq/> create an independent preview screen target
    }
    if (mRT == &mMainRT && !gCubeSnapshot)
    {
        sAllocatedMinimalD3D12FBOs = use_minimal_d3d12_fbos;
    }
    //HACK make screenbuffer allocations start failing after 30 seconds
    if (gSavedSettings.getBOOL("SimulateFBOFailure"))
    {
        return false;
    }

    gGL.getTexUnit(0)->disable();

    stop_glerror();

    return true;
}

// must be even to avoid a stripe in the horizontal shadow blur
inline U32 BlurHappySize(U32 x, F32 scale) { return U32( x * scale + 16.0f) & ~0xF; }

bool LLPipeline::allocateShadowBuffer(U32 resX, U32 resY)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DISPLAY;
    S32 shadow_detail = RenderShadowDetail;

    F32 scale = gCubeSnapshot ? 1.0f : llmax(0.f, RenderShadowResolutionScale); // Don't scale probe shadow maps
    U32 sun_shadow_map_width = RenderRTXReplaceShadows ? llclamp(BlurHappySize(resX, scale), 1024u, 2048u) : BlurHappySize(resX, scale);
    U32 sun_shadow_map_height = RenderRTXReplaceShadows ? sun_shadow_map_width : BlurHappySize(resY, scale);

    if (shadow_detail > 0)
    { //allocate 4 sun shadow maps
        for (U32 i = 0; i < 4; i++)
        {
            if (!mRT->shadow[i].allocate(sun_shadow_map_width, sun_shadow_map_height, 0, true))
            {
                return false;
            }
        }
    }
    else
    {
        for (U32 i = 0; i < 4; i++)
        {
            releaseSunShadowTarget(i);
        }
    }

    if (!gCubeSnapshot) // hack to not allocate spot shadow maps during ReflectionMapManager init
    {
        U32 width = (U32)(resX * scale);
        U32 height = width;

        if (shadow_detail > 1)
        { //allocate two spot shadow maps
            U32 spot_shadow_map_width = RenderRTXReplaceShadows ? llmin(width, 1024u) : width;
            U32 spot_shadow_map_height = RenderRTXReplaceShadows ? llmin(height, 1024u) : height;
            for (U32 i = 0; i < 2; i++)
            {
                if (!mSpotShadow[i].allocate(spot_shadow_map_width, spot_shadow_map_height, 0, true))
                {
                    return false;
                }
            }
        }
        else
        {
            releaseSpotShadowTargets();
        }
    }


    // set up shadow map filtering and compare modes
    if (shadow_detail > 0)
    {
        for (U32 i = 0; i < 4; i++)
        {
            LLRenderTarget* shadow_target = getSunShadowTarget(i);
            if (shadow_target)
            {
                gGL.getTexUnit(0)->bind(getSunShadowTarget(i), true);
                gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_ANISOTROPIC);
                gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);

#if !LL_WINDOWS
                if (!firedodoIsNativeD3D12ZeroGlModeActive())
                {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
                }
#endif
            }
        }
    }

    if (shadow_detail > 1 && !gCubeSnapshot)
    {
        for (U32 i = 0; i < 2; i++)
        {
            LLRenderTarget* shadow_target = getSpotShadowTarget(i);
            if (shadow_target)
            {
                gGL.getTexUnit(0)->bind(shadow_target, true);
                gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_ANISOTROPIC);
                gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);

#if !LL_WINDOWS
                if (!firedodoIsNativeD3D12ZeroGlModeActive())
                {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
                }
#endif
            }
        }
    }

    return true;
}

//static
void LLPipeline::updateRenderTransparentWater()
{
    sRenderTransparentWater = gSavedSettings.getBOOL("RenderTransparentWater");
}

// static
void LLPipeline::refreshCachedSettings()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DISPLAY;
    LLPipeline::sAutoMaskAlphaDeferred = gSavedSettings.getBOOL("RenderAutoMaskAlphaDeferred");
    LLPipeline::sAutoMaskAlphaNonDeferred = gSavedSettings.getBOOL("RenderAutoMaskAlphaNonDeferred");
    LLPipeline::sUseFarClip = gSavedSettings.getBOOL("RenderUseFarClip");
    LLPipeline::sShowJellyDollAsImpostor = gSavedSettings.getBOOL("RenderJellyDollsAsImpostors");
    LLVOAvatar::sMaxNonImpostors = gSavedSettings.getU32("RenderAvatarMaxNonImpostors");
    LLVOAvatar::updateImpostorRendering(LLVOAvatar::sMaxNonImpostors);
    // <FS:Ansariel> Make change to RenderAttachedLights & RenderAttachedParticles instant
    LLPipeline::sRenderAttachedLights = gSavedSettings.getBOOL("RenderAttachedLights");
    LLPipeline::sRenderAttachedParticles = gSavedSettings.getBOOL("RenderAttachedParticles");
    // </FS:Ansariel>
    // <FS:PP> FIRE-33085 Region corner markers
    LLPipeline::sRenderRegionCornerBeacons = gSavedSettings.getBOOL("fsregioncornerbeacons");
    // </FS:PP>
    // <FS:PP> FIRE-36767 Sync beacon settings when changed via debug settings
    LLPipeline::sRenderPhysicalBeacons = gSavedSettings.getBOOL("physicalbeacon");
    LLPipeline::sRenderScriptedBeacons = gSavedSettings.getBOOL("scriptsbeacon");
    LLPipeline::sRenderScriptedTouchBeacons = gSavedSettings.getBOOL("scripttouchbeacon");
    LLPipeline::sRenderSoundBeacons = gSavedSettings.getBOOL("soundsbeacon");
    LLPipeline::sRenderParticleBeacons = gSavedSettings.getBOOL("particlesbeacon");
    LLPipeline::sRenderMOAPBeacons = gSavedSettings.getBOOL("moapbeacon");
    LLPipeline::sRenderBeacons = gSavedSettings.getBOOL("renderbeacons");
    LLPipeline::sRenderHighlight = gSavedSettings.getBOOL("renderhighlights");
    // </FS:PP>

    LLPipeline::sUseOcclusion =
            (!gUseWireframe
            && LLFeatureManager::getInstance()->isFeatureAvailable("UseOcclusion")
            && gSavedSettings.getBOOL("UseOcclusion")) ? 2 : 0;

    WindLightUseAtmosShaders = true; // DEPRECATED -- gSavedSettings.getBOOL("WindLightUseAtmosShaders");
    RenderDeferred = true; // DEPRECATED -- gSavedSettings.getBOOL("RenderDeferred");
    RenderDeferredSunWash = gSavedSettings.getF32("RenderDeferredSunWash");
    RenderFSAAType = gSavedSettings.getU32("RenderFSAAType");
    // <FS:Firedodo> Initialize 3D-Guided Neural Rendering & DLSS Bridge
    FiredodoRenderBridge::getInstance().init();
    // </FS:Firedodo>
    RenderResolutionDivisor = gSavedSettings.getU32("RenderResolutionDivisor");
// [SL:KB] - Patch: Settings-RenderResolutionMultiplier | Checked: Catznip-5.4
    RenderResolutionMultiplier = gSavedSettings.getF32("RenderResolutionMultiplier");
// [/SL:KB]
    RenderUIBuffer = gSavedSettings.getBOOL("RenderUIBuffer");
    RenderShadowDetail = gSavedSettings.getS32("RenderShadowDetail");
    RenderShadowSplits = gSavedSettings.getS32("RenderShadowSplits");
    RenderDeferredSSAO = gSavedSettings.getBOOL("RenderDeferredSSAO");
    RenderShadowResolutionScale = gSavedSettings.getF32("RenderShadowResolutionScale");
    RenderDelayCreation = gSavedSettings.getBOOL("RenderDelayCreation");
//  RenderAnimateRes = gSavedSettings.getBOOL("RenderAnimateRes"); <FS:Beq> FIRE-23122 BUG-225920 Remove broken RenderAnimateRes functionality.
    FreezeTime = gSavedSettings.getBOOL("FreezeTime");
    DebugBeaconLineWidth = gSavedSettings.getS32("DebugBeaconLineWidth");
    RenderHighlightBrightness = gSavedSettings.getF32("RenderHighlightBrightness");
    RenderHighlightColor = gSavedSettings.getColor4("RenderHighlightColor");
    RenderHighlightThickness = gSavedSettings.getF32("RenderHighlightThickness");
    RenderSpotLightsInNondeferred = gSavedSettings.getBOOL("RenderSpotLightsInNondeferred");
    PreviewAmbientColor = gSavedSettings.getColor4("PreviewAmbientColor");
    PreviewDiffuse0 = gSavedSettings.getColor4("PreviewDiffuse0");
    PreviewSpecular0 = gSavedSettings.getColor4("PreviewSpecular0");
    PreviewDiffuse1 = gSavedSettings.getColor4("PreviewDiffuse1");
    PreviewSpecular1 = gSavedSettings.getColor4("PreviewSpecular1");
    PreviewDiffuse2 = gSavedSettings.getColor4("PreviewDiffuse2");
    PreviewSpecular2 = gSavedSettings.getColor4("PreviewSpecular2");
    PreviewDirection0 = gSavedSettings.getVector3("PreviewDirection0");
    PreviewDirection1 = gSavedSettings.getVector3("PreviewDirection1");
    PreviewDirection2 = gSavedSettings.getVector3("PreviewDirection2");
    RenderGlowMaxExtractAlpha = gSavedSettings.getF32("RenderGlowMaxExtractAlpha");
    RenderGlowWarmthAmount = gSavedSettings.getF32("RenderGlowWarmthAmount");
    RenderGlowLumWeights = gSavedSettings.getVector3("RenderGlowLumWeights");
    RenderGlowWarmthWeights = gSavedSettings.getVector3("RenderGlowWarmthWeights");
    RenderGlowResolutionPow = gSavedSettings.getS32("RenderGlowResolutionPow");
    RenderGlowIterations = gSavedSettings.getS32("RenderGlowIterations");
    RenderGlowWidth = gSavedSettings.getF32("RenderGlowWidth");
    RenderGlowStrength = gSavedSettings.getF32("RenderGlowStrength");
    RenderGlowNoise = gSavedSettings.getBOOL("RenderGlowNoise");
    RenderDepthOfField = gSavedSettings.getBOOL("RenderDepthOfField");
    RenderDepthOfFieldInEditMode = gSavedSettings.getBOOL("RenderDepthOfFieldInEditMode");
    // <FS:Beq> FIRE-16728 Add free aim mouse and focus lock
    FSFocusPointLocked = gSavedSettings.getBOOL("FSFocusPointLocked");
    FSFocusPointFollowsPointer = gSavedSettings.getBOOL("FSFocusPointFollowsPointer");
    // </FS:Beq>
    CameraFocusTransitionTime = gSavedSettings.getF32("CameraFocusTransitionTime");
    CameraFNumber = gSavedSettings.getF32("CameraFNumber");
    CameraFocalLength = gSavedSettings.getF32("CameraFocalLength");
    CameraFieldOfView = gSavedSettings.getF32("CameraFieldOfView");
    RenderShadowNoise = gSavedSettings.getF32("RenderShadowNoise");
    RenderShadowBlurSize = gSavedSettings.getF32("RenderShadowBlurSize");
    RenderSSAOScale = gSavedSettings.getF32("RenderSSAOScale");
    RenderSSAOMaxScale = gSavedSettings.getU32("RenderSSAOMaxScale");
    RenderSSAOFactor = gSavedSettings.getF32("RenderSSAOFactor");
    RenderSSAOEffect = gSavedSettings.getVector3("RenderSSAOEffect");
    RenderShadowOffsetError = gSavedSettings.getF32("RenderShadowOffsetError");
    RenderShadowBiasError = gSavedSettings.getF32("RenderShadowBiasError");
    RenderShadowOffset = gSavedSettings.getF32("RenderShadowOffset");
    RenderShadowBias = gSavedSettings.getF32("RenderShadowBias");
    RenderSpotShadowOffset = gSavedSettings.getF32("RenderSpotShadowOffset");
    RenderSpotShadowBias = gSavedSettings.getF32("RenderSpotShadowBias");
    RenderEdgeDepthCutoff = gSavedSettings.getF32("RenderEdgeDepthCutoff");
    RenderEdgeNormCutoff = gSavedSettings.getF32("RenderEdgeNormCutoff");
    RenderShadowGaussian = gSavedSettings.getVector3("RenderShadowGaussian");
    RenderShadowBlurDistFactor = gSavedSettings.getF32("RenderShadowBlurDistFactor");
    RenderDeferredAtmospheric = gSavedSettings.getBOOL("RenderDeferredAtmospheric");
    RenderHighlightFadeTime = gSavedSettings.getF32("RenderHighlightFadeTime");
    RenderFarClip = gSavedSettings.getF32("RenderFarClip");
    RenderShadowSplitExponent = gSavedSettings.getVector3("RenderShadowSplitExponent");
    RenderShadowErrorCutoff = gSavedSettings.getF32("RenderShadowErrorCutoff");
    RenderShadowFOVCutoff = gSavedSettings.getF32("RenderShadowFOVCutoff");
    CameraOffset = gSavedSettings.getBOOL("CameraOffset");
    CameraMaxCoF = gSavedSettings.getF32("CameraMaxCoF");
    CameraDoFResScale = gSavedSettings.getF32("CameraDoFResScale");
    RenderVignette = gSavedSettings.getVector3("FSRenderVignette"); // <FS:Beq/> redo the vignette

    RenderAutoHideSurfaceAreaLimit = gSavedSettings.getF32("RenderAutoHideSurfaceAreaLimit");
    RenderScreenSpaceReflections = gSavedSettings.getBOOL("RenderScreenSpaceReflections");
    RenderScreenSpaceReflectionIterations = gSavedSettings.getS32("RenderScreenSpaceReflectionIterations");
    RenderScreenSpaceReflectionRayStep = gSavedSettings.getF32("RenderScreenSpaceReflectionRayStep");
    RenderScreenSpaceReflectionDistanceBias = gSavedSettings.getF32("RenderScreenSpaceReflectionDistanceBias");
    RenderScreenSpaceReflectionDepthRejectBias = gSavedSettings.getF32("RenderScreenSpaceReflectionDepthRejectBias");
    RenderScreenSpaceReflectionAdaptiveStepMultiplier = gSavedSettings.getF32("RenderScreenSpaceReflectionAdaptiveStepMultiplier");
    RenderScreenSpaceReflectionGlossySamples = gSavedSettings.getS32("RenderScreenSpaceReflectionGlossySamples");
    RenderBufferVisualization = gSavedSettings.getS32("RenderBufferVisualization");
    RenderMirrors = gSavedSettings.getBOOL("RenderMirrors");
    RenderHeroProbeUpdateRate = gSavedSettings.getS32("RenderHeroProbeUpdateRate");
    RenderHeroProbeConservativeUpdateMultiplier = gSavedSettings.getS32("RenderHeroProbeConservativeUpdateMultiplier");
    RenderAvatarCloth = gSavedSettings.getBOOL("RenderAvatarCloth");
    RenderRTXContactShadows = gSavedSettings.getBOOL("RenderRTXContactShadows");
    RenderRTXReplaceShadows = gSavedSettings.getBOOL("RenderRTXReplaceShadows");
    RenderRTXShadowPenumbra = gSavedSettings.getF32("RenderRTXShadowPenumbra");
    RenderRTXShadowClarity = gSavedSettings.getF32("RenderRTXShadowClarity");
    RenderVolumetricRays = gSavedSettings.getBOOL("RenderVolumetricRays");
    RenderVolumetricDensity = gSavedSettings.getF32("RenderVolumetricDensity");
    RenderUseGTAO = gSavedSettings.getBOOL("RenderUseGTAO");
    RenderGTAORadius = gSavedSettings.getF32("RenderGTAORadius");
    RenderUseSSGI = gSavedSettings.getBOOL("RenderUseSSGI");
    RenderSSGIBounceIntensity = gSavedSettings.getF32("RenderSSGIBounceIntensity");
    RenderSSGIRadius = gSavedSettings.getF32("RenderSSGIRadius");
    RenderUseSSS = gSavedSettings.getBOOL("RenderUseSSS");
    RenderSSSSkinIntensity = gSavedSettings.getF32("RenderSSSSkinIntensity");
    RenderSSSFoliageIntensity = gSavedSettings.getF32("RenderSSSFoliageIntensity");
    RenderSSGIEmissiveBounce = gSavedSettings.getF32("RenderSSGIEmissiveBounce");
    RenderRTXLocalContactShadows = gSavedSettings.getBOOL("RenderRTXLocalContactShadows");
    RenderSpecularOcclusion = gSavedSettings.getBOOL("RenderSpecularOcclusion");
    RenderCinematicEyeAdaptation = gSavedSettings.getBOOL("RenderCinematicEyeAdaptation");
    RenderWaterCaustics = gSavedSettings.getBOOL("RenderWaterCaustics");
    RenderWaterCausticsIntensity = gSavedSettings.getF32("RenderWaterCausticsIntensity");
    RenderWaterPBRFresnel = gSavedSettings.getBOOL("RenderWaterPBRFresnel");
    RenderCloudShadows = gSavedSettings.getBOOL("RenderCloudShadows");
    RenderCloudShadowStrength = gSavedSettings.getF32("RenderCloudShadowStrength");
    RenderLitParticles = gSavedSettings.getBOOL("RenderLitParticles");
    if (gSavedSettings.controlExists("RenderDLSSMode"))
    {
        U32 dlssMode = gSavedSettings.getU32("RenderDLSSMode");
        FiredodoRenderBridge::getInstance().setDLSSMode(static_cast<EFiredodoDLSSMode>(dlssMode));
        if (dlssMode > 0 && RenderFSAAType != 3)
        {
            gSavedSettings.setU32("RenderFSAAType", 3);
            RenderFSAAType = 3;
        }
        else if (dlssMode == 0 && RenderFSAAType == 3)
        {
            gSavedSettings.setU32("RenderFSAAType", 0);
            RenderFSAAType = 0;
        }
    }

    sReflectionProbesEnabled = LLFeatureManager::getInstance()->isFeatureAvailable("RenderReflectionsEnabled") && gSavedSettings.getBOOL("RenderReflectionsEnabled");
    // <FS:Beq> [FIRE-35070] Instead of using the above we'll add a new static level variable to save some lookups. Making the above "work" with ProbeLevel will break everything.
    sReflectionProbeLevel = gSavedSettings.getS32("RenderReflectionProbeLevel");
    // <FS:Beq/>
    RenderSpotLight = nullptr;

    if (gNonInteractive)
    {
        LLVOAvatar::sMaxNonImpostors = 1;
        LLVOAvatar::updateImpostorRendering(LLVOAvatar::sMaxNonImpostors);
    }

    bool enable_buffers = gSavedSettings.getBOOL("CollectFontVertexBuffers");
    LLFontVertexBuffer::enableBufferCollection(enable_buffers);
    LLFontWidthBuffer::enableBufferCollection(enable_buffers);
}

void LLPipeline::releaseGLBuffers()
{
    assertInitialized();

    if (mNoiseMap)
    {
        LLImageGL::deleteTextures(1, &mNoiseMap);
        mNoiseMap = 0;
    }

    if (mTrueNoiseMap)
    {
        LLImageGL::deleteTextures(1, &mTrueNoiseMap);
        mTrueNoiseMap = 0;
    }

    if (mSMAAAreaMap)
    {
        LLImageGL::deleteTextures(1, &mSMAAAreaMap);
        mSMAAAreaMap = 0;
    }

    if (mSMAASearchMap)
    {
        LLImageGL::deleteTextures(1, &mSMAASearchMap);
        mSMAASearchMap = 0;
    }

    releaseLUTBuffers();

    mWaterDis.release();

    mSceneMap.release();

    mWaterExclusionMask.release();

    mPostPingMap.release();
    mPostPongMap.release();

    mFXAAMap.release();

    mUIScreen.release();

    mDownResMap.release();

    mBakeMap.release();

    for (U32 i = 0; i < 3; i++)
    {
        mGlow[i].release();
    }

    mHeroProbeManager.cleanup(); // release hero probes

    releaseScreenBuffers();

    gBumpImageList.destroyGL();
    LLVOAvatar::resetImpostors();
}

void LLPipeline::releaseLUTBuffers()
{
    if (mLightFunc)
    {
        LLImageGL::deleteTextures(1, &mLightFunc);
        mLightFunc = 0;
    }

    mPbrBrdfLut.release();

    mExposureMap.release();
    mLuminanceMap.release();
    mLastExposure.release();

}

void LLPipeline::releaseShadowBuffers()
{
    releaseSunShadowTargets();
    releaseSpotShadowTargets();
}

void LLPipeline::releaseScreenBuffers()
{
    mRT->screen.release();
    mRT->deferredScreen.release();
    mRT->deferredLight.release();
    // <FS:Firedodo>
    mRT->deferredVelocity.release();
    // </FS:Firedodo>

    mAuxillaryRT.screen.release();
    mAuxillaryRT.deferredScreen.release();
    mAuxillaryRT.deferredLight.release();
    // <FS:Firedodo>
    mAuxillaryRT.deferredVelocity.release();
    // </FS:Firedodo>

    mHeroProbeRT.screen.release();
    mHeroProbeRT.deferredScreen.release();
    mHeroProbeRT.deferredLight.release();
    // <FS:Firedodo>
    mHeroProbeRT.deferredVelocity.release();
    // </FS:Firedodo>

    mPreviewScreen.release(); // <FS:Beq/> dedicated preview target
    // <FS:Firedodo>
    mDLSSOutputTarget.release();
    if (mRT == &mMainRT)
    {
        sAllocatedMinimalD3D12FBOs = false;
    }
    // </FS:Firedodo>
}

void LLPipeline::releaseSunShadowTarget(U32 index)
{
    llassert(index < 4);
    mRT->shadow[index].release();
}

void LLPipeline::releaseSunShadowTargets()
{
    for (U32 i = 0; i < 4; i++)
    {
        releaseSunShadowTarget(i);
    }
}

void LLPipeline::releaseSpotShadowTargets()
{
    if (!gCubeSnapshot) // hack to avoid freeing spot shadows during ReflectionMapManager init
    {
        for (U32 i = 0; i < 2; i++)
        {
            mSpotShadow[i].release();
        }
    }
}

void LLPipeline::createGLBuffers()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    stop_glerror();
    assertInitialized();

    stop_glerror();

    GLuint resX = gViewerWindow->getWorldViewWidthRaw();
    GLuint resY = gViewerWindow->getWorldViewHeightRaw();

    // allocate screen space glow buffers
    const U32 glow_res = llmax(1, llmin(512, 1 << gSavedSettings.getS32("RenderGlowResolutionPow")));
    const bool glow_hdr = gSavedSettings.getBOOL("RenderGlowHDR");
    const U32 glow_color_fmt = glow_hdr ? GL_RGBA16F : GL_RGBA;
    for (U32 i = 0; i < 3; i++)
    {
        mGlow[i].allocate(512, glow_res, glow_color_fmt);
    }

    allocateScreenBuffer(resX, resY);
    // Do not zero out mRT dimensions here. allocateScreenBuffer() above
    // already sets the correct dimensions. Zeroing them caused resizeShadowTexture()
    // to fail if called immediately after createGLBuffers (e.g., post graphics change).
    // mRT->width = 0;
    // mRT->height = 0;


    if (!mNoiseMap)
    {
        const U32 noiseRes = 128;
        LLVector3 noise[noiseRes*noiseRes];

        F32 scaler = gSavedSettings.getF32("RenderDeferredNoise")/100.f;
        for (U32 i = 0; i < noiseRes*noiseRes; ++i)
        {
            noise[i] = LLVector3(ll_frand()-0.5f, ll_frand()-0.5f, 0.f);
            noise[i].normVec();
            noise[i].mV[2] = ll_frand()*scaler+1.f-scaler/2.f;
        }

        LLImageGL::generateTextures(1, &mNoiseMap);

        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mNoiseMap);
        LLImageGL::setManualImage(LLTexUnit::getInternalType(LLTexUnit::TT_TEXTURE), 0, GL_RGB16F, noiseRes, noiseRes, GL_RGB, GL_FLOAT, noise, false);
        gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_POINT);
    }

    if (!mTrueNoiseMap)
    {
        const U32 noiseRes = 128;
        F32 noise[noiseRes*noiseRes*3];
        for (U32 i = 0; i < noiseRes*noiseRes*3; i++)
        {
            noise[i] = ll_frand()*2.0f-1.0f;
        }

        LLImageGL::generateTextures(1, &mTrueNoiseMap);
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mTrueNoiseMap);
        LLImageGL::setManualImage(LLTexUnit::getInternalType(LLTexUnit::TT_TEXTURE), 0, GL_RGB16F, noiseRes, noiseRes, GL_RGB,GL_FLOAT, noise, false);
        gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_POINT);
    }

    if (!mSMAAAreaMap)
    {
        std::vector<U8> tempBuffer(AREATEX_SIZE);
        for (U32 y = 0; y < AREATEX_HEIGHT; y++)
        {
            U32 srcY = AREATEX_HEIGHT - 1 - y;
            // unsigned int srcY = y;
            memcpy(&tempBuffer[y * AREATEX_PITCH], areaTexBytes + srcY * AREATEX_PITCH, AREATEX_PITCH);
        }

        LLImageGL::generateTextures(1, &mSMAAAreaMap);
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mSMAAAreaMap);
        LLImageGL::setManualImage(LLTexUnit::getInternalType(LLTexUnit::TT_TEXTURE), 0, GL_RG8, AREATEX_WIDTH, AREATEX_HEIGHT, GL_RG,
            GL_UNSIGNED_BYTE, tempBuffer.data(), false);
        gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
        gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }

    if (!mSMAASearchMap)
    {
        std::vector<U8> tempBuffer(SEARCHTEX_SIZE);
        for (U32 y = 0; y < SEARCHTEX_HEIGHT; y++)
        {
            U32 srcY = SEARCHTEX_HEIGHT - 1 - y;
            // unsigned int srcY = y;
            memcpy(&tempBuffer[y * SEARCHTEX_PITCH], searchTexBytes + srcY * SEARCHTEX_PITCH, SEARCHTEX_PITCH);
        }

        LLImageGL::generateTextures(1, &mSMAASearchMap);
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mSMAASearchMap);
        LLImageGL::setManualImage(LLTexUnit::getInternalType(LLTexUnit::TT_TEXTURE), 0, GL_R8, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT,
            GL_RED, GL_UNSIGNED_BYTE, tempBuffer.data(), false);
        gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
        gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }

    if (!mSMAASampleMap)
    {
        LLPointer<LLImageRaw>               raw_image = new LLImageRaw;
        LLPointer<LLImagePNG>               png_image = new LLImagePNG;
        static LLCachedControl<std::string> sample_path(gSavedSettings, "SamplePath", "");
        if (gDirUtilp->fileExists(sample_path()) && png_image->load(sample_path()) && png_image->decode(raw_image, 0.0f))
        {
            U32 format = 0;
            switch (raw_image->getComponents())
            {
            case 1:
                format = GL_RED;
                break;
            case 2:
                format = GL_RG;
                break;
            case 3:
                format = GL_RGB;
                break;
            case 4:
                format = GL_RGBA;
                break;
            default:
                return;
            };
            LLImageGL::generateTextures(1, &mSMAASampleMap);
            gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mSMAASampleMap);
            LLImageGL::setManualImage(LLTexUnit::getInternalType(LLTexUnit::TT_TEXTURE), 0, GL_RGB, raw_image->getWidth(),
                raw_image->getHeight(), format, GL_UNSIGNED_BYTE, raw_image->getData(), false);
            stop_glerror();
            gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
            gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
        }
    }

    createLUTBuffers();

    gBumpImageList.restoreGL();
}

F32 lerpf(F32 a, F32 b, F32 w)
{
    return a + w * (b - a);
}

void LLPipeline::createLUTBuffers()
{
    if (!mLightFunc)
    {
        U32 lightResX = gSavedSettings.getU32("RenderSpecularResX");
        U32 lightResY = gSavedSettings.getU32("RenderSpecularResY");
        F32* ls = nullptr;
        try
        {
            ls = new F32[lightResX*lightResY];
        }
        catch (std::bad_alloc&)
        {
            LLError::LLUserWarningMsg::showOutOfMemory();
            // might be better to set the error into mFatalMessage and rethrow
            LL_ERRS() << "Bad memory allocation in createLUTBuffers! lightResX: "
                << lightResX << " lightResY: " << lightResY << LL_ENDL;
        }
        F32 specExp = gSavedSettings.getF32("RenderSpecularExponent");
        // Calculate the (normalized) blinn-phong specular lookup texture. (with a few tweaks)
        for (U32 y = 0; y < lightResY; ++y)
        {
            for (U32 x = 0; x < lightResX; ++x)
            {
                ls[y*lightResX+x] = 0;
                F32 sa = (F32) x/(lightResX-1);
                F32 spec = (F32) y/(lightResY-1);
                F32 n = spec * spec * specExp;

                // Nothing special here.  Just your typical blinn-phong term.
                spec = powf(sa, n);

                // Apply our normalization function.
                // Note: This is the full equation that applies the full normalization curve, not an approximation.
                // This is fine, given we only need to create our LUT once per buffer initialization.
                spec *= (((n + 2) * (n + 4)) / (8 * F_PI * (powf(2, -n/2) + n)));

                // Since we use R16F, we no longer have a dynamic range issue we need to work around here.
                // Though some older drivers may not like this, newer drivers shouldn't have this problem.
                ls[y*lightResX+x] = spec;
            }
        }

        U32 pix_format = GL_R16F;
#if LL_DARWIN
        if(!gGLManager.mIsApple)
        {
            // Need to work around limited precision with 10.6.8 and older drivers
            //
            pix_format = GL_R32F;
        }
#endif
        LLImageGL::generateTextures(1, &mLightFunc);
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mLightFunc);
        LLImageGL::setManualImage(LLTexUnit::getInternalType(LLTexUnit::TT_TEXTURE), 0, pix_format, lightResX, lightResY, GL_RED, GL_FLOAT, ls, false);
        gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
        gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_TRILINEAR);
#if !LL_WINDOWS
        if (!firedodoIsNativeD3D12ZeroGlModeActive())
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        }
#endif

        delete [] ls;
    }

    mPbrBrdfLut.allocate(512, 512, GL_RG16F);
    mPbrBrdfLut.bindTarget();

    if (gDeferredGenBrdfLutProgram.isComplete())
    {
        gDeferredGenBrdfLutProgram.bind();
        llassert_always(LLGLSLShader::sCurBoundShaderPtr != nullptr);

        gGL.begin(LLRender::TRIANGLE_STRIP);
        gGL.vertex2f(-1, -1);
        gGL.vertex2f(-1, 1);
        gGL.vertex2f(1, -1);
        gGL.vertex2f(1, 1);
        gGL.end();
        gGL.flush();
    }
    else
    {
        LL_WARNS("Brad") << gDeferredGenBrdfLutProgram.mName << " failed to load, cannot be used!" << LL_ENDL;
    }

    gDeferredGenBrdfLutProgram.unbind();
    mPbrBrdfLut.flush();

    mExposureMap.allocate(1, 1, GL_R16F);
    mExposureMap.bindTarget();
#if !LL_WINDOWS
    if (!firedodoIsNativeD3D12ZeroGlModeActive())
    {
        glClearColor(1, 1, 1, 0);
    }
#endif
    mExposureMap.clear();
#if !LL_WINDOWS
    if (!firedodoIsNativeD3D12ZeroGlModeActive())
    {
        glClearColor(0, 0, 0, 0);
    }
#endif
    mExposureMap.flush();

    mLuminanceMap.allocate(256, 256, GL_R16F, false, LLTexUnit::TT_TEXTURE, LLTexUnit::TMG_AUTO);

    mLastExposure.allocate(1, 1, GL_R16F);
}


void LLPipeline::restoreGL()
{
    assertInitialized();

    LLViewerShaderMgr::instance()->setShaders();

    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;
        for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
        {
            LLSpatialPartition* part = region->getSpatialPartition(i);
            if (part)
            {
                part->restoreGL();
        }
        }
    }
}

bool LLPipeline::shadersLoaded()
{
    return (assertInitialized() && mShadersLoaded);
}

bool LLPipeline::canUseWindLightShaders() const
{
    return true;
}

bool LLPipeline::canUseAntiAliasing() const
{
    return true;
}

void LLPipeline::unloadShaders()
{
    LLViewerShaderMgr::instance()->unloadShaders();
    mShadersLoaded = false;
}

void LLPipeline::assertInitializedDoError()
{
    LL_ERRS() << "LLPipeline used when uninitialized." << LL_ENDL;
}

//============================================================================

void LLPipeline::enableShadows(const bool enable_shadows)
{
    //should probably do something here to wrangle shadows....
}

class LLOctreeDirtyTexture : public OctreeTraveler
{
public:
    const std::set<LLViewerFetchedTexture*>& mTextures;

    LLOctreeDirtyTexture(const std::set<LLViewerFetchedTexture*>& textures) : mTextures(textures) { }

    virtual void visit(const OctreeNode* node)
    {
        LLSpatialGroup* group = (LLSpatialGroup*) node->getListener(0);

        if (!group->hasState(LLSpatialGroup::GEOM_DIRTY) && !group->isEmpty())
        {
            for (LLSpatialGroup::draw_map_t::iterator i = group->mDrawMap.begin(); i != group->mDrawMap.end(); ++i)
            {
                for (LLSpatialGroup::drawmap_elem_t::iterator j = i->second.begin(); j != i->second.end(); ++j)
                {
                    LLDrawInfo* params = *j;
                    LLViewerFetchedTexture* tex = LLViewerTextureManager::staticCastToFetchedTexture(params->mTexture);
                    if (tex && mTextures.find(tex) != mTextures.end())
                    {
                        group->setState(LLSpatialGroup::GEOM_DIRTY);
                    }
                }
            }
        }

        for (LLSpatialGroup::bridge_list_t::iterator i = group->mBridgeList.begin(); i != group->mBridgeList.end(); ++i)
        {
            LLSpatialBridge* bridge = *i;
            traverse(bridge->mOctree);
        }
    }
};

// Called when a texture changes # of channels (causes faces to move to alpha pool)
void LLPipeline::dirtyPoolObjectTextures(const std::set<LLViewerFetchedTexture*>& textures)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    assertInitialized();

    // *TODO: This is inefficient and causes frame spikes; need a better way to do this
    //        Most of the time is spent in dirty.traverse.

    for (pool_set_t::iterator iter = mPools.begin(); iter != mPools.end(); ++iter)
    {
        LLDrawPool *poolp = *iter;
        if (poolp->isFacePool())
        {
            ((LLFacePool*) poolp)->dirtyTextures(textures);
        }
    }

    LLOctreeDirtyTexture dirty(textures);
    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;
        for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
        {
            LLSpatialPartition* part = region->getSpatialPartition(i);
            if (part)
            {
                dirty.traverse(part->mOctree);
            }
        }
    }
}

LLDrawPool *LLPipeline::findPool(const U32 type, LLViewerTexture *tex0)
{
    assertInitialized();

    LLDrawPool *poolp = NULL;
    switch( type )
    {
    case LLDrawPool::POOL_SIMPLE:
        poolp = mSimplePool;
        break;

    case LLDrawPool::POOL_GRASS:
        poolp = mGrassPool;
        break;

    case LLDrawPool::POOL_ALPHA_MASK:
        poolp = mAlphaMaskPool;
        break;

    case LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK:
        poolp = mFullbrightAlphaMaskPool;
        break;

    case LLDrawPool::POOL_FULLBRIGHT:
        poolp = mFullbrightPool;
        break;

    case LLDrawPool::POOL_GLOW:
        poolp = mGlowPool;
        break;

    case LLDrawPool::POOL_TREE:
        poolp = get_if_there(mTreePools, (uintptr_t)tex0, (LLDrawPool*)0 );
        break;

    case LLDrawPool::POOL_TERRAIN:
        poolp = get_if_there(mTerrainPools, (uintptr_t)tex0, (LLDrawPool*)0 );
        break;

    case LLDrawPool::POOL_BUMP:
        poolp = mBumpPool;
        break;
    case LLDrawPool::POOL_MATERIALS:
        poolp = mMaterialsPool;
        break;
    case LLDrawPool::POOL_ALPHA_PRE_WATER:
        poolp = mAlphaPoolPreWater;
        break;
    case LLDrawPool::POOL_ALPHA_POST_WATER:
        poolp = mAlphaPoolPostWater;
        break;

    case LLDrawPool::POOL_AVATAR:
    case LLDrawPool::POOL_CONTROL_AV:
        break; // Do nothing

    case LLDrawPool::POOL_SKY:
        poolp = mSkyPool;
        break;

    case LLDrawPool::POOL_WATER:
        poolp = mWaterPool;
        break;

    case LLDrawPool::POOL_WL_SKY:
        poolp = mWLSkyPool;
        break;

    case LLDrawPool::POOL_GLTF_PBR:
        poolp = mPBROpaquePool;
        break;
    case LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK:
        poolp = mPBRAlphaMaskPool;
        break;

    case LLDrawPool::POOL_WATEREXCLUSION:
        poolp = mWaterExclusionPool;
        break;

    default:
        llassert(0);
        LL_ERRS() << "Invalid Pool Type in  LLPipeline::findPool() type=" << type << LL_ENDL;
        break;
    }

    return poolp;
}


LLDrawPool *LLPipeline::getPool(const U32 type, LLViewerTexture *tex0)
{
    LLDrawPool *poolp = findPool(type, tex0);
    if (poolp)
    {
        return poolp;
    }

    LLDrawPool *new_poolp = LLDrawPool::createPool(type, tex0);
    addPool( new_poolp );

    return new_poolp;
}


// static
LLDrawPool* LLPipeline::getPoolFromTE(const LLTextureEntry* te, LLViewerTexture* imagep)
{
    U32 type = getPoolTypeFromTE(te, imagep);
    return gPipeline.getPool(type, imagep);
}

//static
U32 LLPipeline::getPoolTypeFromTE(const LLTextureEntry* te, LLViewerTexture* imagep)
{
    if (!te || !imagep)
    {
        return 0;
    }

    LLMaterial* mat = te->getMaterialParams().get();
    LLGLTFMaterial* gltf_mat = te->getGLTFRenderMaterial();

    bool color_alpha = te->getColor().mV[3] < 0.999f;
    bool alpha = color_alpha;
    if (imagep)
    {
        alpha = alpha || (imagep->getComponents() == 4 && imagep->getType() != LLViewerTexture::MEDIA_TEXTURE) || (imagep->getComponents() == 2);
    }

    if (alpha && mat)
    {
        switch (mat->getDiffuseAlphaMode())
        {
            case 1:
                alpha = true; // Material's alpha mode is set to blend.  Toss it into the alpha draw pool.
                break;
            case 0: //alpha mode set to none, never go to alpha pool
            case 3: //alpha mode set to emissive, never go to alpha pool
                alpha = color_alpha;
                break;
            default: //alpha mode set to "mask", go to alpha pool if fullbright
                alpha = color_alpha; // Material's alpha mode is set to none, mask, or emissive.  Toss it into the opaque material draw pool.
                break;
        }
    }

    if (alpha || (gltf_mat && gltf_mat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND))
    {
        return LLDrawPool::POOL_ALPHA;
    }
    else if ((te->getBumpmap() || te->getShiny()) && (!mat || mat->getNormalID().isNull()))
    {
        return LLDrawPool::POOL_BUMP;
    }
    else if (gltf_mat)
    {
        return LLDrawPool::POOL_GLTF_PBR;
    }
    else if (mat && !alpha)
    {
        return LLDrawPool::POOL_MATERIALS;
    }
    else
    {
        return LLDrawPool::POOL_SIMPLE;
    }
}


void LLPipeline::addPool(LLDrawPool *new_poolp)
{
    assertInitialized();
    mPools.insert(new_poolp);
    addToQuickLookup( new_poolp );
}

void LLPipeline::allocDrawable(LLViewerObject *vobj)
{
    LLDrawable *drawable = new LLDrawable(vobj);
    vobj->mDrawable = drawable;

    //encompass completely sheared objects by taking
    //the most extreme point possible (<1,1,0.5>)
    drawable->setRadius(LLVector3(1,1,0.5f).scaleVec(vobj->getScale()).length());
    if (vobj->isOrphaned())
    {
        drawable->setState(LLDrawable::FORCE_INVISIBLE);
    }
    drawable->updateXform(true);
}


void LLPipeline::unlinkDrawable(LLDrawable *drawable)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;

    assertInitialized();

    LLPointer<LLDrawable> drawablep = drawable; // make sure this doesn't get deleted before we are done

    // Based on flags, remove the drawable from the queues that it's on.
    if (drawablep->isState(LLDrawable::ON_MOVE_LIST))
    {
        LLDrawable::drawable_vector_t::iterator iter = std::find(mMovedList.begin(), mMovedList.end(), drawablep);
        if (iter != mMovedList.end())
        {
            mMovedList.erase(iter);
        }
    }

    if (drawablep->getSpatialGroup())
    {
        if (!drawablep->getSpatialGroup()->getSpatialPartition()->remove(drawablep, drawablep->getSpatialGroup()))
        {
#ifdef LL_RELEASE_FOR_DOWNLOAD
            LL_WARNS() << "Couldn't remove object from spatial group!" << LL_ENDL;
#else
            LL_ERRS() << "Couldn't remove object from spatial group!" << LL_ENDL;
#endif
        }
    }

    mLights.erase(drawablep);

    for (light_set_t::iterator iter = mNearbyLights.begin();
                iter != mNearbyLights.end(); iter++)
    {
        if (iter->drawable == drawablep)
        {
            mNearbyLights.erase(iter);
            break;
        }
    }

    for (U32 i = 0; i < 2; ++i)
    {
        if (mShadowSpotLight[i] == drawablep)
        {
            mShadowSpotLight[i] = NULL;
        }

        if (mTargetShadowSpotLight[i] == drawablep)
        {
            mTargetShadowSpotLight[i] = NULL;
        }
    }
}

//static
void LLPipeline::removeMutedAVsLights(LLVOAvatar* muted_avatar)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    light_set_t::iterator iter = gPipeline.mNearbyLights.begin();
    while (iter != gPipeline.mNearbyLights.end())
    {
        const LLViewerObject* vobj = iter->drawable->getVObj();
        if (vobj
            && vobj->getAvatar()
            && vobj->isAttachment()
            && vobj->getAvatar() == muted_avatar)
        {
            gPipeline.mLights.erase(iter->drawable);
            iter = gPipeline.mNearbyLights.erase(iter);
        }
        else
        {
            iter++;
        }
    }
}

U32 LLPipeline::addObject(LLViewerObject *vobj)
{
    if (RenderDelayCreation)
    {
        mCreateQ.push_back(vobj);
    }
    else
    {
        createObject(vobj);
    }

    return 1;
}

void LLPipeline::createObjects(F32 max_dtime)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;

    // A snapshot may render several tiles without intervening normal frames.
    // Finish queued creation before its first tile instead of spreading it
    // across the image. gSnapshot retains the original display() request even
    // when deferred rendering rewrites the for_snapshot argument.
    const bool time_sliced = !gSnapshot;
    LLTimer update_timer;
    while (!mCreateQ.empty() && (!time_sliced || update_timer.getElapsedTimeF32() < max_dtime))
    {
        LLViewerObject* vobj = mCreateQ.front();
        if (!vobj->isDead())
        {
            createObject(vobj);
        }
        mCreateQ.pop_front();
    }


    //for (LLViewerObject::vobj_list_t::iterator iter = mCreateQ.begin(); iter != mCreateQ.end(); ++iter)
    //{
    //  createObject(*iter);
    //}

    if (!mCreateQ.empty())
    {
        for (auto it = mCreateQ.begin(); it != mCreateQ.end(); )
        {
            LLViewerObject* vobj = *it;
            if (vobj && !vobj->isDead() && vobj->isHUDAttachment())
            {
                createObject(vobj);
                it = mCreateQ.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
}

void LLPipeline::createObject(LLViewerObject* vobj)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LLDrawable* drawablep = vobj->mDrawable;

    if (!drawablep)
    {
        drawablep = vobj->createDrawable(this);
    }
    else
    {
        LL_ERRS() << "Redundant drawable creation!" << LL_ENDL;
    }

    llassert(drawablep);

    if (vobj->getParent())
    {
        vobj->setDrawableParent(((LLViewerObject*)vobj->getParent())->mDrawable); // LLPipeline::addObject 1
    }
    else
    {
        vobj->setDrawableParent(NULL); // LLPipeline::addObject 2
    }

    markRebuild(drawablep, LLDrawable::REBUILD_ALL);

    // <FS:Beq> FIRE-23122 BUG-225920 Remove broken RenderAnimateRes functionality.
    //if (drawablep->getVOVolume() && RenderAnimateRes)
    //{
    //  // fun animated res
    //  drawablep->updateXform(true);
    //  drawablep->clearState(LLDrawable::MOVE_UNDAMPED);
    //  drawablep->setScale(LLVector3(0,0,0));
    //  drawablep->makeActive();
    //}
}


void LLPipeline::resetFrameStats()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    assertInitialized();

    sCompiles        = 0;
    mNumVisibleFaces = 0;

    if (mOldRenderDebugMask != mRenderDebugMask)
    {
        gObjectList.clearDebugText();
        mOldRenderDebugMask = mRenderDebugMask;
    }
}

//external functions for asynchronous updating
void LLPipeline::updateMoveDampedAsync(LLDrawable* drawablep)
{
    LL_PROFILE_ZONE_SCOPED;
    if (FreezeTime)
    {
        return;
    }
    if (!drawablep)
    {
        LL_ERRS() << "updateMove called with NULL drawablep" << LL_ENDL;
        return;
    }
    if (drawablep->isState(LLDrawable::EARLY_MOVE))
    {
        return;
    }

    assertInitialized();

    // update drawable now
    drawablep->clearState(LLDrawable::MOVE_UNDAMPED); // force to DAMPED
    drawablep->updateMove(); // returns done
    drawablep->setState(LLDrawable::EARLY_MOVE); // flag says we already did an undamped move this frame
    // Put on move list so that EARLY_MOVE gets cleared
    if (!drawablep->isState(LLDrawable::ON_MOVE_LIST))
    {
        mMovedList.push_back(drawablep);
        drawablep->setState(LLDrawable::ON_MOVE_LIST);
    }
}

void LLPipeline::updateMoveNormalAsync(LLDrawable* drawablep)
{
    LL_PROFILE_ZONE_SCOPED;
    if (FreezeTime)
    {
        return;
    }
    if (!drawablep)
    {
        LL_ERRS() << "updateMove called with NULL drawablep" << LL_ENDL;
        return;
    }
    if (drawablep->isState(LLDrawable::EARLY_MOVE))
    {
        return;
    }

    assertInitialized();

    // update drawable now
    drawablep->setState(LLDrawable::MOVE_UNDAMPED); // force to UNDAMPED
    drawablep->updateMove();
    drawablep->setState(LLDrawable::EARLY_MOVE); // flag says we already did an undamped move this frame
    // Put on move list so that EARLY_MOVE gets cleared
    if (!drawablep->isState(LLDrawable::ON_MOVE_LIST))
    {
        mMovedList.push_back(drawablep);
        drawablep->setState(LLDrawable::ON_MOVE_LIST);
    }
}

void LLPipeline::updateMovedList(LLDrawable::drawable_vector_t& moved_list)
{
    LL_PROFILE_ZONE_SCOPED;
    std::size_t writeIdx = 0u;
    for (std::size_t idx = 0u; idx < moved_list.size(); ++idx)
    {
        LLDrawable *drawablep = moved_list[idx];
        if (!drawablep)
        {
            continue;
        }
        bool done = true;
        if (!drawablep->isDead() && (!drawablep->isState(LLDrawable::EARLY_MOVE)))
        {
            done = drawablep->updateMove();
        }
        drawablep->clearState(LLDrawable::EARLY_MOVE | LLDrawable::MOVE_UNDAMPED);
        if (done)
        {
            if (drawablep->isRoot() && !drawablep->isState(LLDrawable::ACTIVE))
            {
                drawablep->makeStatic();
            }
            drawablep->clearState(LLDrawable::ON_MOVE_LIST);
            if (drawablep->isState(LLDrawable::ANIMATED_CHILD))
            { //will likely not receive any future world matrix updates
                // -- this keeps attachments from getting stuck in space and falling off your avatar
                drawablep->clearState(LLDrawable::ANIMATED_CHILD);
                markRebuild(drawablep, LLDrawable::REBUILD_VOLUME);
                if (drawablep->getVObj())
                {
                    drawablep->getVObj()->dirtySpatialGroup();
                }
            }
        }
        else
        {
            moved_list[writeIdx++] = drawablep;
        }
    }
    moved_list.resize(writeIdx);
}

void LLPipeline::updateMove()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;

    if (FreezeTime)
    {
        return;
    }

    assertInitialized();

    for (LLDrawable::drawable_set_t::iterator iter = mRetexturedList.begin();
            iter != mRetexturedList.end(); ++iter)
    {
        LLDrawable* drawablep = *iter;
        if (drawablep && !drawablep->isDead())
        {
            drawablep->updateTexture();
        }
    }
    mRetexturedList.clear();

    updateMovedList(mMovedList);

    //balance octrees
    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
        iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;
        for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
        {
            LLSpatialPartition* part = region->getSpatialPartition(i);
            if (part)
            {
                part->mOctree->balance();
            }
        }

        //balance the VO Cache tree
        LLVOCachePartition* vo_part = region->getVOCachePartition();
        if(vo_part)
        {
            vo_part->mOctree->balance();
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
// Culling and occlusion testing
/////////////////////////////////////////////////////////////////////////////

//static
F32 LLPipeline::calcPixelArea(LLVector3 center, LLVector3 size, LLCamera &camera)
{
    llassert(!gCubeSnapshot); // shouldn't be doing ANY of this during cube snap shots
    LLVector3 lookAt = center - camera.getOrigin();
    F32 dist = lookAt.length();

    //ramp down distance for nearby objects
    //shrink dist by dist/16.
    if (dist < 16.f)
    {
        dist /= 16.f;
        dist *= dist;
        dist *= 16.f;
    }

    //get area of circle around node
    F32 app_angle = atanf(size.length()/dist);
    F32 radius = app_angle*LLDrawable::sCurPixelAngle;
    return radius*radius * F_PI;
}

//static
F32 LLPipeline::calcPixelArea(const LLVector4a& center, const LLVector4a& size, LLCamera &camera)
{
    LLVector4a origin;
    origin.load3(camera.getOrigin().mV);

    LLVector4a lookAt;
    lookAt.setSub(center, origin);
    F32 dist = lookAt.getLength3().getF32();

    //ramp down distance for nearby objects
    //shrink dist by dist/16.
    if (dist < 16.f)
    {
        dist /= 16.f;
        dist *= dist;
        dist *= 16.f;
    }

    //get area of circle around node
    F32 app_angle = atanf(size.getLength3().getF32() / dist);
    F32 radius = app_angle * LLDrawable::sCurPixelAngle;
    return radius * radius * F_PI;
}

void LLPipeline::grabReferences(LLCullResult& result)
{
    sCull = &result;
}

void LLPipeline::clearReferences()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    sCull = NULL;
    mGroupSaveQ1.clear();
}

void check_references(LLSpatialGroup* group, LLDrawable* drawable)
{
    for (LLSpatialGroup::element_iter i = group->getDataBegin(); i != group->getDataEnd(); ++i)
    {
        LLDrawable* drawablep = (LLDrawable*)(*i)->getDrawable();
        if (drawable == drawablep)
        {
            LL_ERRS() << "LLDrawable deleted while actively reference by LLPipeline." << LL_ENDL;
        }
    }
}

void check_references(LLDrawable* drawable, LLFace* face)
{
    for (S32 i = 0; i < drawable->getNumFaces(); ++i)
    {
        if (drawable->getFace(i) == face)
        {
            LL_ERRS() << "LLFace deleted while actively referenced by LLPipeline." << LL_ENDL;
        }
    }
}

void check_references(LLSpatialGroup* group, LLFace* face)
{
    for (LLSpatialGroup::element_iter i = group->getDataBegin(); i != group->getDataEnd(); ++i)
    {
        LLDrawable* drawable = (LLDrawable*)(*i)->getDrawable();
        if(drawable)
        {
        check_references(drawable, face);
    }
}
}

void LLPipeline::checkReferences(LLFace* face)
{
#if 0
    if (sCull)
    {
        for (LLCullResult::sg_iterator iter = sCull->beginVisibleGroups(); iter != sCull->endVisibleGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, face);
        }

        for (LLCullResult::sg_iterator iter = sCull->beginAlphaGroups(); iter != sCull->endAlphaGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, face);
        }

        for (LLCullResult::sg_iterator iter = sCull->beginDrawableGroups(); iter != sCull->endDrawableGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, face);
        }

        for (LLCullResult::drawable_iterator iter = sCull->beginVisibleList(); iter != sCull->endVisibleList(); ++iter)
        {
            LLDrawable* drawable = *iter;
            check_references(drawable, face);
        }
    }
#endif
}

void LLPipeline::checkReferences(LLDrawable* drawable)
{
#if 0
    if (sCull)
    {
        for (LLCullResult::sg_iterator iter = sCull->beginVisibleGroups(); iter != sCull->endVisibleGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, drawable);
        }

        for (LLCullResult::sg_iterator iter = sCull->beginAlphaGroups(); iter != sCull->endAlphaGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, drawable);
        }

        for (LLCullResult::sg_iterator iter = sCull->beginDrawableGroups(); iter != sCull->endDrawableGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, drawable);
        }

        for (LLCullResult::drawable_iterator iter = sCull->beginVisibleList(); iter != sCull->endVisibleList(); ++iter)
        {
            if (drawable == *iter)
            {
                LL_ERRS() << "LLDrawable deleted while actively referenced by LLPipeline." << LL_ENDL;
            }
        }
    }
#endif
}

void check_references(LLSpatialGroup* group, LLDrawInfo* draw_info)
{
    for (LLSpatialGroup::draw_map_t::iterator i = group->mDrawMap.begin(); i != group->mDrawMap.end(); ++i)
    {
        LLSpatialGroup::drawmap_elem_t& draw_vec = i->second;
        for (LLSpatialGroup::drawmap_elem_t::iterator j = draw_vec.begin(); j != draw_vec.end(); ++j)
        {
            LLDrawInfo* params = *j;
            if (params == draw_info)
            {
                LL_ERRS() << "LLDrawInfo deleted while actively referenced by LLPipeline." << LL_ENDL;
            }
        }
    }
}


void LLPipeline::checkReferences(LLDrawInfo* draw_info)
{
#if 0
    if (sCull)
    {
        for (LLCullResult::sg_iterator iter = sCull->beginVisibleGroups(); iter != sCull->endVisibleGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, draw_info);
        }

        for (LLCullResult::sg_iterator iter = sCull->beginAlphaGroups(); iter != sCull->endAlphaGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, draw_info);
        }

        for (LLCullResult::sg_iterator iter = sCull->beginDrawableGroups(); iter != sCull->endDrawableGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            check_references(group, draw_info);
        }
    }
#endif
}

void LLPipeline::checkReferences(LLSpatialGroup* group)
{
#if CHECK_PIPELINE_REFERENCES
    if (sCull)
    {
        for (LLCullResult::sg_iterator iter = sCull->beginVisibleGroups(); iter != sCull->endVisibleGroups(); ++iter)
        {
            if (group == *iter)
            {
                LL_ERRS() << "LLSpatialGroup deleted while actively referenced by LLPipeline." << LL_ENDL;
            }
        }

        if (sCull->referencesAlphaGroup(group))
        {
            LL_ERRS() << "LLSpatialGroup deleted while actively referenced by LLPipeline." << LL_ENDL;
        }

        for (LLCullResult::sg_iterator iter = sCull->beginDrawableGroups(); iter != sCull->endDrawableGroups(); ++iter)
        {
            if (group == *iter)
            {
                LL_ERRS() << "LLSpatialGroup deleted while actively referenced by LLPipeline." << LL_ENDL;
            }
        }
    }
#endif
}


bool LLPipeline::visibleObjectsInFrustum(LLCamera& camera)
{
    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;

        for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
        {
            LLSpatialPartition* part = region->getSpatialPartition(i);
            if (part)
            {
                if (hasRenderType(part->mDrawableType))
                {
                    if (part->visibleObjectsInFrustum(camera))
                    {
                        return true;
                    }
                }
            }
        }
    }

    return false;
}

bool LLPipeline::getVisibleExtents(LLCamera& camera, LLVector3& min, LLVector3& max)
{
    const F32 X = 65536.f;

    min = LLVector3(X,X,X);
    max = LLVector3(-X,-X,-X);

    LLViewerCamera::eCameraID saved_camera_id = LLViewerCamera::sCurCameraID;
    LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;

    bool res = true;

    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;

        for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
        {
            LLSpatialPartition* part = region->getSpatialPartition(i);
            if (part)
            {
                if (hasRenderType(part->mDrawableType))
                {
                    if (!part->getVisibleExtents(camera, min, max))
                    {
                        res = false;
                    }
                }
            }
        }
    }

    LLViewerCamera::sCurCameraID = saved_camera_id;
    return res;
}

static LLTrace::BlockTimerStatHandle FTM_CULL("Object Culling");

// static
bool LLPipeline::isWaterClip()
{
    // We always pretend that we're not clipping water when rendering mirrors.
    return (gPipeline.mHeroProbeManager.isMirrorPass()) ? false : (!sRenderTransparentWater || gCubeSnapshot) && !sRenderingHUDs;
}

bool firedodoIsNativeD3D12FullCutoverActive() noexcept;

namespace
{
    bool profileWorldCullRequested()
    {
        static const bool requested = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A_INPUTS");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        return requested;
    }

    struct WorldCullVisits
    {
        size_t explicitVisits = 0u;
        size_t legacyVisits = 0u;
        size_t explicitDrawVisits = 0u;
        size_t legacyDrawVisits = 0u;
        bool snapshotTile = false;
    };

    thread_local WorldCullVisits* sWorldCullVisits = nullptr;

    class ScopedWorldCullVisits
    {
    public:
        explicit ScopedWorldCullVisits(WorldCullVisits* visits)
            : mPrevious(visits ? sWorldCullVisits : nullptr), mActive(visits != nullptr)
        {
            if (mActive)
            {
                sWorldCullVisits = visits;
            }
        }

        ~ScopedWorldCullVisits()
        {
            if (mActive)
            {
                sWorldCullVisits = mPrevious;
            }
        }

    private:
        WorldCullVisits* const mPrevious;
        const bool mActive;
    };

    constexpr U64 kWorldCullDigestOffset = 14695981039346656037ull;

    // FNV-1a of ordered little-endian U32 values, independent of process addresses.
    void appendWorldCullDigestValue(U64& digest, U32 value)
    {
        for (U32 shift = 0u; shift < 32u; shift += 8u)
        {
            digest ^= (value >> shift) & 0xFFu;
            digest *= 1099511628211ull;
        }
    }

    void appendWorldCullDrawable(U64& digest, LLDrawable* drawable)
    {
        const LLViewerObject* object = drawable ? drawable->getVObj().get() : nullptr;
        appendWorldCullDigestValue(digest, object ? object->getLocalID() : 0u);
        appendWorldCullDigestValue(digest, drawable ? static_cast<U32>(drawable->getRenderType()) : 0u);
    }

    template<typename Iterator>
    size_t countWorldCullEntries(Iterator begin, Iterator end)
    {
        return begin == end ? 0u : static_cast<size_t>(end - begin);
    }

    template<typename Iterator>
    Iterator worldCullSuffix(Iterator begin, Iterator end, size_t prefix)
    {
        return prefix < countWorldCullEntries(begin, end) ? begin + prefix : end;
    }

    template<typename Iterator>
    size_t appendWorldCullGroups(U64& digest, U32 category, Iterator begin, Iterator end)
    {
        for (auto it = begin; it != end; ++it)
        {
            auto* group = *it;
            const auto* partition = group && !group->isDead() ? group->getSpatialPartition() : nullptr;
            const U64 region = partition && partition->mRegionp ? partition->mRegionp->getHandle() : 0u;
            appendWorldCullDigestValue(digest, category);
            appendWorldCullDigestValue(digest, partition ? partition->mPartitionType : LLViewerRegion::PARTITION_NONE);
            appendWorldCullDigestValue(digest, static_cast<U32>(region));
            appendWorldCullDigestValue(digest, static_cast<U32>(region >> 32u));
            appendWorldCullDigestValue(digest, partition ? group->getElementCount() : 0u);
            if (partition)
            {
                for (auto member = group->getDataBegin(); member != group->getDataEnd(); ++member)
                {
                    appendWorldCullDrawable(digest, static_cast<LLDrawable*>((*member)->getDrawable()));
                }
            }
        }
        return countWorldCullEntries(begin, end);
    }

    template<typename Iterator>
    size_t appendWorldCullDrawables(U64& digest, U32 category, Iterator begin, Iterator end)
    {
        for (auto it = begin; it != end; ++it)
        {
            appendWorldCullDigestValue(digest, category);
            appendWorldCullDrawable(digest, *it);
        }
        return countWorldCullEntries(begin, end);
    }

    void logWorldCullResult(LLCullResult& result, U32 viewerFrame, const WorldCullVisits& visits,
                            size_t beforeSkyDrawables)
    {
        U64 digest = kWorldCullDigestOffset;
        const size_t drawableGroups = appendWorldCullGroups(digest, 1u, result.beginDrawableGroups(), result.endDrawableGroups());
        const size_t visibleGroups = appendWorldCullGroups(digest, 2u, result.beginVisibleGroups(), result.endVisibleGroups());
        const auto drawablesBegin = result.beginVisibleList();
        const auto drawablesEnd = result.endVisibleList();
        const size_t skyDrawables = appendWorldCullDrawables(digest, 3u,
            worldCullSuffix(drawablesBegin, drawablesEnd, beforeSkyDrawables), drawablesEnd);

        struct WorldCullResultSample
        {
            U32 viewerFrame;
            WorldCullVisits visits;
            size_t drawableGroups;
            size_t visibleGroups;
            size_t skyDrawables;
            U64 orderedDigest;
        };
        static thread_local std::array<WorldCullResultSample, 16> samples{};
        static thread_local size_t sampleCount = 0u;
        samples[sampleCount++] = {viewerFrame, visits, drawableGroups, visibleGroups, skyDrawables, digest};
        if (sampleCount == samples.size())
        {
            std::ostringstream rows;
            rows.imbue(std::locale::classic());
            for (const auto& sample : samples)
            {
                rows << ' ' << sample.viewerFrame << ',' << sample.visits.explicitVisits << ',' << sample.visits.legacyVisits
                     << ',' << sample.drawableGroups << ',' << sample.visibleGroups << ',' << sample.skyDrawables
                     << ',' << sample.orderedDigest;
            }
            LL_INFOS("Firedodo") << "D3D12WorldCullResult v=1 fields=viewerFrame,explicitVisits,legacyVisits,"
                "drawableGroups,visibleGroups,skyDrawables,orderedDigest rows=" << rows.str() << LL_ENDL;
            sampleCount = 0u;
        }
    }

    struct WorldBridgeResultPrefix
    {
        size_t drawableGroups;
        size_t visibleGroups;
        size_t drawables;
        size_t bridges;
    };

    WorldBridgeResultPrefix worldBridgeResultPrefix(LLCullResult& result)
    {
        return {
            countWorldCullEntries(result.beginDrawableGroups(), result.endDrawableGroups()),
            countWorldCullEntries(result.beginVisibleGroups(), result.endVisibleGroups()),
            countWorldCullEntries(result.beginVisibleList(), result.endVisibleList()),
            countWorldCullEntries(result.beginVisibleBridge(), result.endVisibleBridge()),
        };
    }

    struct WorldBridgeResultSample
    {
        U32 viewerFrame;
        WorldCullVisits visits;
        size_t bridgeEntries;
        size_t nestedGroups;
        U64 orderedDigest;
    };

    WorldBridgeResultSample captureWorldBridgeResult(LLCullResult& result, U32 viewerFrame,
                                                    const WorldCullVisits& visits,
                                                    const WorldBridgeResultPrefix& prefix)
    {
        U64 digest = kWorldCullDigestOffset;
        const auto drawableGroupsEnd = result.endDrawableGroups();
        const auto visibleGroupsEnd = result.endVisibleGroups();
        const auto drawablesEnd = result.endVisibleList();
        const auto bridgesEnd = result.endVisibleBridge();

        const size_t drawableGroups = appendWorldCullGroups(digest, 1u,
            worldCullSuffix(result.beginDrawableGroups(), drawableGroupsEnd, prefix.drawableGroups), drawableGroupsEnd);
        const size_t visibleGroups = appendWorldCullGroups(digest, 2u,
            worldCullSuffix(result.beginVisibleGroups(), visibleGroupsEnd, prefix.visibleGroups), visibleGroupsEnd);
        appendWorldCullDrawables(digest, 3u,
            worldCullSuffix(result.beginVisibleList(), drawablesEnd, prefix.drawables), drawablesEnd);
        const size_t bridgeEntries = appendWorldCullDrawables(digest, 4u,
            worldCullSuffix(result.beginVisibleBridge(), bridgesEnd, prefix.bridges), bridgesEnd);
        return {viewerFrame, visits, bridgeEntries, drawableGroups + visibleGroups, digest};
    }

    void logWorldBridgeResult(const WorldBridgeResultSample& sample)
    {
        static thread_local std::array<WorldBridgeResultSample, 16> samples{};
        static thread_local size_t sampleCount = 0u;
        samples[sampleCount++] = sample;
        if (sampleCount == samples.size())
        {
            std::ostringstream rows;
            rows.imbue(std::locale::classic());
            for (const auto& current : samples)
            {
                rows << ' ' << current.viewerFrame << ',' << current.visits.explicitDrawVisits << ','
                     << current.visits.legacyDrawVisits << ',' << current.visits.explicitVisits << ','
                     << current.visits.legacyVisits << ',' << current.bridgeEntries << ','
                     << current.nestedGroups << ',' << current.orderedDigest;
            }
            LL_INFOS("Firedodo") << "D3D12WorldBridgeResult v=1 fields=viewerFrame,explicitDrawVisits,legacyDrawVisits,"
                "explicitNestedVisits,legacyNestedVisits,bridgeEntries,nestedGroups,orderedDigest rows="
                << rows.str() << LL_ENDL;
            sampleCount = 0u;
        }
    }

    struct VisibleGroupLodRouteSample
    {
        size_t nativeCalls = 0u;
        size_t legacyCalls = 0u;
        size_t bridgeFallbackCalls = 0u;
        size_t acceptedDrawables = 0u;
        S64 visibleFaceDelta = 0;
        U64 orderedAcceptedDigest = kWorldCullDigestOffset;
    };

    struct VisibleGroupLodProbe
    {
        const LLDrawable* drawable = nullptr;
        U32 viewerFrame = 0u;
        U32 nativeCalls = 0u;
        U32 legacyCalls = 0u;
        bool sampled = false;
    };

    thread_local VisibleGroupLodProbe sVisibleGroupLodProbe;

    struct LateBridgeResultProbeState
    {
        const LLSpatialBridge* bridge = nullptr;
        FiredodoLateBridgeResultProbe sample;
        bool sampled = false;
    };

    thread_local LateBridgeResultProbeState sLateBridgeResultProbe;

    template <typename PrepareDrawable>
    void prepareVisibleGroupDrawables(LLSpatialGroup* group, const PrepareDrawable& prepareDrawable, bool changeLodAlreadyVerified = false)
    {
        if (gCubeSnapshot || (!changeLodAlreadyVerified && !group->changeLOD()))
        {
            return;
        }

        for (auto iter = group->getDataBegin(); iter != group->getDataEnd(); ++iter)
        {
            prepareDrawable(static_cast<LLDrawable*>((*iter)->getDrawable()));
        }

        if (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && !gCubeSnapshot)
        {
            // Child distance updates still need the previous group distance while they run.
            group->mLastUpdateDistance = group->mDistance;
        }
    }
}

const LLDrawable* firedodoExchangeVisibleGroupLodProbeDrawableForTest(const LLDrawable* drawable) noexcept
{
    const LLDrawable* previous = sVisibleGroupLodProbe.drawable;
    sVisibleGroupLodProbe = {drawable};
    return previous;
}

bool firedodoGetVisibleGroupLodProbeCallsForTest(U32 viewerFrame, U32& nativeCalls, U32& legacyCalls) noexcept
{
    if (!sVisibleGroupLodProbe.sampled || sVisibleGroupLodProbe.viewerFrame != viewerFrame)
    {
        return false;
    }

    nativeCalls = sVisibleGroupLodProbe.nativeCalls;
    legacyCalls = sVisibleGroupLodProbe.legacyCalls;
    return true;
}

const LLSpatialBridge* firedodoExchangeLateBridgeResultProbeForTest(const LLSpatialBridge* bridge) noexcept
{
    const auto* previous = sLateBridgeResultProbe.bridge;
    sLateBridgeResultProbe = {};
    sLateBridgeResultProbe.bridge = bridge;
    return previous;
}

bool firedodoGetLateBridgeResultProbeForTest(U32 viewerFrame, FiredodoLateBridgeResultProbe& sample) noexcept
{
    if (!sLateBridgeResultProbe.sampled || sLateBridgeResultProbe.sample.viewerFrame != viewerFrame)
    {
        return false;
    }

    sample = sLateBridgeResultProbe.sample;
    return true;
}

static bool isCurrentSnapshotCullTile(LLCamera& camera, const FiredodoSnapshotCullTile* snapshot) noexcept
{
    return snapshot && snapshot->capture != 0 && &camera == LLViewerCamera::getInstance() &&
        snapshot->viewerFrame == LLFrameTimer::getFrameCount() && firedodoCanUseSnapshotFinalGroups();
}

static std::size_t countSnapshotCullGroup(LLCullResult& result, const LLSpatialGroup* group)
{
    if (!group)
    {
        return 0;
    }
    const auto count = [group](auto begin, auto end) {
        return begin == end ? 0u : static_cast<std::size_t>(std::count(begin, end, group));
    };
    return count(result.beginDrawableGroups(), result.endDrawableGroups())
        + count(result.beginVisibleGroups(), result.endVisibleGroups());
}

static bool firedodoCanUseNativeSkyCullWorld(LLCamera& camera, bool hudAttachments, bool nativeSkyDisplay) noexcept
{
#if LL_WINDOWS
    return nativeSkyDisplay && !hudAttachments && &camera == LLViewerCamera::getInstance() &&
        LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && gPipeline.mRT == &gPipeline.mMainRT &&
        !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender && !LLPipeline::sImpostorRender &&
        !LLPipeline::sRenderingHUDs && !gCubeSnapshot && firedodo_directional_shadow_capture::activeFrame == nullptr &&
        !gPipeline.mHeroProbeManager.isMirrorPass() && !gPipeline.mHeroProbeManager.isRenderingPlanarMirror();
#else
    (void)camera;
    (void)hudAttachments;
    (void)nativeSkyDisplay;
    return false;
#endif
}

static U32 historicalSkyDrawableRole(const LLDrawable* drawable)
{
    if (gSky.mVOSkyp.notNull() && drawable == gSky.mVOSkyp->mDrawable.get()) return 1u;
    if (gSky.mVOWLSkyp.notNull() && drawable == gSky.mVOWLSkyp->mDrawable.get()) return 2u;
    return 0u;
}

static void observeSkyCullGeometry(LLCullResult& result, U64& digest, U32& drawables, U32& drawableGroups, U32& visibleGroups)
{
    digest = kWorldCullDigestOffset;
    drawableGroups = static_cast<U32>(appendWorldCullGroups(digest, 1u, result.beginDrawableGroups(), result.endDrawableGroups()));
    visibleGroups = static_cast<U32>(appendWorldCullGroups(digest, 2u, result.beginVisibleGroups(), result.endVisibleGroups()));
    drawables = 0u;
    for (auto it = result.beginVisibleList(); it != result.endVisibleList(); ++it)
    {
        if (historicalSkyDrawableRole(*it) != 0u) continue;
        ++drawables;
        appendWorldCullDigestValue(digest, 3u);
        appendWorldCullDrawable(digest, *it);
    }
}

void LLPipeline::updateCull(LLCamera& camera, LLCullResult& result, bool hud_attachments)
{
    updateCull(camera, result, hud_attachments, nullptr);
}

void LLPipeline::updateCull(LLCamera& camera, LLCullResult& result, bool hud_attachments,
                            const FiredodoSnapshotCullTile* snapshot)
{
    updateCull(camera, result, hud_attachments, snapshot, false, nullptr);
}

void LLPipeline::updateCull(LLCamera& camera, LLCullResult& result, bool hud_attachments,
                            const FiredodoSnapshotCullTile* snapshot, bool nativeSkyDisplay, FiredodoSkyCullRow* skyCullRow)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE; //LL_RECORD_BLOCK_TIME(FTM_CULL);
    LL_PROFILE_GPU_ZONE("updateCull"); // should always be zero GPU time, but drop a timer to flush stuff out

    const bool nativeCutover = firedodoIsNativeD3D12FullCutoverActive();
    if (nativeCutover)
    {
        LLPipeline::sUseOcclusion = 0;
    }

#if LL_WINDOWS
    const bool ordinaryNativeWorld = nativeCutover && !hud_attachments &&
        !sShadowRender && !sReflectionRender && !sImpostorRender && !sRenderingHUDs &&
        !gSnapshot && !gCubeSnapshot && LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        firedodo_directional_shadow_capture::activeFrame == nullptr && firedodoIsNativeD3D12ZeroGlModeActive();
#else
    constexpr bool ordinaryNativeWorld = false;
#endif
    static const bool testLegacyWorldCullResult = profileWorldCullRequested() && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_CULL_RESULT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const bool snapshotRegion = !hud_attachments && isCurrentSnapshotCullTile(camera, snapshot);
    auto* const snapshotProof = snapshotRegion ? snapshot->regionProof : nullptr;
    const bool useExplicitResult = (ordinaryNativeWorld && !testLegacyWorldCullResult) ||
        (snapshotRegion && !(snapshotProof && snapshot->forceLegacyRegionCull));
    const bool profileWorldInputs = ordinaryNativeWorld && profileWorldCullRequested();
    static thread_local U64 lastProfiledFrame = std::numeric_limits<U64>::max();
    const U32 profileFrame = profileWorldInputs ? LLFrameTimer::getFrameCount() : 0u;
    const bool profileInputs = profileWorldInputs && profileFrame != lastProfiledFrame;
    WorldCullVisits visits;
    visits.snapshotTile = snapshotProof != nullptr;
    const auto cullPartition = [&](LLSpatialPartition& partition) {
        if (useExplicitResult)
        {
            if (snapshotProof) ++snapshotProof->explicitPartitions;
            partition.cull(camera, result);
        }
        else
        {
            if (snapshotProof) ++snapshotProof->legacyPartitions;
            partition.cull(camera);
        }
    };

    bool water_clip = isWaterClip();

    if (water_clip)
    {

        LLVector3 pnorm;

        F32 water_height = LLEnvironment::instance().getWaterHeight();

        if (sUnderWaterRender)
        {
            //camera is below water, cull above water
            pnorm.setVec(0, 0, 1);
        }
        else
        {
            //camera is above water, cull below water
            pnorm = LLVector3(0, 0, -1);
        }

        LLPlane plane;
        plane.setVec(LLVector3(0, 0, water_height), pnorm);

        camera.setUserClipPlane(plane);
    }
    else if (!gPipeline.mHeroProbeManager.isMirrorPass())
    {
        camera.disableUserClipPlane();
    }

    grabReferences(result);
    if (snapshotProof)
    {
        *snapshotProof = {};
        snapshotProof->viewerFrame = snapshot->viewerFrame;
        snapshotProof->capture = snapshot->capture;
    }

    const auto output = [&] { return useExplicitResult ? &result : sCull; };
    output()->clear();

    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;

        for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
        {
            LLSpatialPartition* part = region->getSpatialPartition(i);
            if (part)
            {
                if (!hud_attachments ? LLViewerRegion::PARTITION_BRIDGE == i || hasRenderType(part->mDrawableType) : hasRenderType(part->mDrawableType))
                {
                    if (profileInputs || snapshotProof)
                    {
                        const ScopedWorldCullVisits scopedVisits(&visits);
                        cullPartition(*part);
                    }
                    else
                    {
                        cullPartition(*part);
                    }
                }
            }
        }

        //scan the VO Cache tree
        if (!hud_attachments)
        {
            LLVOCachePartition* vo_part = region->getVOCachePartition();
            if(vo_part)
            {
                // <FS:Beq> Fix area search again
                //vo_part->cull(camera, sUseOcclusion > 0);
                vo_part->cull(camera, sUseOcclusion > 0 && !gAgent.getFSAreaSearchActive());
            }
        }
    }

    size_t beforeSkyDrawables = 0u;
    if (profileInputs || snapshotProof)
    {
        const auto begin = result.beginVisibleList();
        const auto end = result.endVisibleList();
        beforeSkyDrawables = begin == end ? 0u : static_cast<size_t>(end - begin);
    }

    const bool eligibleNativeWorld = firedodoCanUseNativeSkyCullWorld(camera, hud_attachments, nativeSkyDisplay);
    const bool legacyReference = skyCullRow ? skyCullRow->forceLegacy :
        (firedodo_legacy_main_dispatch::active != nullptr || firedodo_startup_sky::cullProbe != nullptr);
    const bool omitLegacySky = firedodoOmitLegacySkyDrawables(eligibleNativeWorld, legacyReference);
    if (skyCullRow)
    {
        ++skyCullRow->cullCalls;
        skyCullRow->eligible = eligibleNativeWorld;
        skyCullRow->omitted = omitLegacySky;
    }

    if (!omitLegacySky && hasRenderType(LLPipeline::RENDER_TYPE_SKY) &&
        gSky.mVOSkyp.notNull() &&
        gSky.mVOSkyp->mDrawable.notNull())
    {
        gSky.mVOSkyp->mDrawable->setVisible(camera);
        output()->pushDrawable(gSky.mVOSkyp->mDrawable);
        if (auto* proof = firedodo_legacy_main_dispatch::active) ++proof->skyPublications;
        if (skyCullRow)
        {
            ++skyCullRow->skyPublications;
            skyCullRow->appendOrder = (skyCullRow->appendOrder << 4u) | 1u;
        }
        gSky.updateCull();
        stop_glerror();
    }

    if (!omitLegacySky && hasRenderType(LLPipeline::RENDER_TYPE_WL_SKY) &&
        gPipeline.canUseWindLightShaders() &&
        gSky.mVOWLSkyp.notNull() &&
        gSky.mVOWLSkyp->mDrawable.notNull())
    {
        gSky.mVOWLSkyp->mDrawable->setVisible(camera);
        output()->pushDrawable(gSky.mVOWLSkyp->mDrawable);
        if (auto* proof = firedodo_legacy_main_dispatch::active) ++proof->windlightPublications;
        if (skyCullRow)
        {
            ++skyCullRow->windlightPublications;
            skyCullRow->appendOrder = (skyCullRow->appendOrder << 4u) | 2u;
        }
    }

    if (skyCullRow)
    {
        observeSkyCullGeometry(*output(), skyCullRow->cullGeometryDigest, skyCullRow->cullGeometryDrawables,
            skyCullRow->cullDrawableGroups, skyCullRow->cullVisibleGroups);
    }

    if (snapshotProof)
    {
        snapshotProof->explicitVisits = visits.explicitVisits;
        snapshotProof->legacyVisits = visits.legacyVisits;
        snapshotProof->orderedDigest = kWorldCullDigestOffset;
        auto& digest = snapshotProof->orderedDigest;
        const auto visibleEnd = result.endVisibleGroups();
        const auto drawableEnd = result.endDrawableGroups();
        const auto skyEnd = result.endVisibleList();
        snapshotProof->drawableGroups = appendWorldCullGroups(digest, 1u, result.beginDrawableGroups(), drawableEnd);
        snapshotProof->visibleGroups = appendWorldCullGroups(digest, 2u, result.beginVisibleGroups(), visibleEnd);
        const auto skyBegin = worldCullSuffix(result.beginVisibleList(), skyEnd, beforeSkyDrawables);
        snapshotProof->skyDrawables = appendWorldCullDrawables(digest, 3u, skyBegin, skyEnd);
        if (auto* proof = firedodo_startup_sky::cullProbe)
        {
            ++proof->samples;
            proof->viewerFrame = snapshotProof->viewerFrame;
            proof->capture = snapshotProof->capture;
            proof->ordered = snapshotProof->skyDrawables == 2u &&
                *skyBegin == proof->sky && *(skyBegin + 1) == proof->windlight;
        }
        snapshotProof->watchedGroups = countSnapshotCullGroup(result, snapshot->watchedRegionGroup);
    }
    if (profileInputs)
    {
        lastProfiledFrame = profileFrame;
        logWorldCullResult(result, profileFrame, visits, beforeSkyDrawables);
    }
}

void LLPipeline::markNotCulled(LLSpatialGroup* group, LLCamera& camera)
{
    if (sWorldCullVisits && (sWorldCullVisits->snapshotTile || profileWorldCullRequested()))
    {
        ++sWorldCullVisits->legacyVisits;
    }
    markNotCulledInResult(group, camera, sCull);
}

void LLPipeline::markNotCulled(LLSpatialGroup* group, LLCamera& camera, LLCullResult& result)
{
    if (sWorldCullVisits && (sWorldCullVisits->snapshotTile || profileWorldCullRequested()))
    {
        ++sWorldCullVisits->explicitVisits;
    }
    markNotCulledInResult(group, camera, &result);
}

void LLPipeline::markNotCulledInResult(LLSpatialGroup* group, LLCamera& camera, LLCullResult* result)
{
    if (group->isEmpty())
    {
        return;
    }

    group->setVisible();

    if (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && !gCubeSnapshot)
    {
        group->updateDistance(camera);
        if (!gSnapshot && !sShadowRender && !sReflectionRender && !sImpostorRender &&
            firedodoIsNativeD3D12FullCutoverActive() &&
            !group->needsUpdate() &&
            !group->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::OBJECT_DIRTY) &&
            group->mDistance > 32.0f && group->mPixelArea > 0.0f && group->mPixelArea < 3.14159f)
        {
            const LLSpatialPartition* part = group->getSpatialPartition();
            const U32 partType = part ? part->mPartitionType : LLViewerRegion::PARTITION_NONE;
            if (partType == LLViewerRegion::PARTITION_VOLUME ||
                partType == LLViewerRegion::PARTITION_BRIDGE ||
                partType == LLViewerRegion::PARTITION_GRASS ||
                partType == LLViewerRegion::PARTITION_PARTICLE)
            {
                return;
            }
        }
    }

    assertInitialized();

    if (!group->getSpatialPartition()->mRenderByGroup)
    { //render by drawable
        result->pushDrawableGroup(group);
    }
    else
    {   //render by group
        result->pushVisibleGroup(group);
    }

    if (sUseOcclusion > 1 &&
        (group->needsUpdate() ||
         group->getVisible(LLViewerCamera::sCurCameraID) < LLDrawable::getCurrentFrame() - 1))
    {
        // include this group in occlusion groups, not because it is an occluder, but because we want to run
        // an occlusion query to find out if it's an occluder
        markOccluderInResult(group, result);
    }
    mNumVisibleNodes++;
}

void LLPipeline::markOccluder(LLSpatialGroup* group)
{
    markOccluderInResult(group, sCull);
}

void LLPipeline::markOccluder(LLSpatialGroup* group, LLCullResult& result)
{
    markOccluderInResult(group, &result);
}

void LLPipeline::markOccluderInResult(LLSpatialGroup* group, LLCullResult* result)
{
    if (sUseOcclusion > 1 && group && !group->isOcclusionState(LLSpatialGroup::ACTIVE_OCCLUSION))
    {
        LLSpatialGroup* parent = group->getParent();

        if (!parent || !parent->isOcclusionState(LLSpatialGroup::OCCLUDED))
        { //only mark top most occluders as active occlusion
            result->pushOcclusionGroup(group);
            group->setOcclusionState(LLSpatialGroup::ACTIVE_OCCLUSION);

            if (parent &&
                !parent->isOcclusionState(LLSpatialGroup::ACTIVE_OCCLUSION) &&
                parent->getElementCount() == 0 &&
                parent->needsUpdate())
            {
                result->pushOcclusionGroup(group);
                parent->setOcclusionState(LLSpatialGroup::ACTIVE_OCCLUSION);
            }
        }
    }
}

void LLPipeline::doOcclusion(LLCamera& camera)
{
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (firedodoIsNativeD3D12ZeroGlModeActive())
    {
        return;
    }
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LL_PROFILE_GPU_ZONE("doOcclusion");
    llassert(!gCubeSnapshot);

    if (sReflectionProbesEnabled
        && sUseOcclusion > 1
        && !LLPipeline::sShadowRender
        && !gCubeSnapshot
        && !FiredodoRenderBridge::getInstance().isD3D12SwapChainActive())
    {
        gGL.setColorMask(false, false);
        LLGLDepthTest depth(GL_TRUE, GL_FALSE);
        LLGLDisable cull(GL_CULL_FACE);

        gOcclusionCubeProgram.bind();

        if (mCubeVB.isNull())
        { //cube VB will be used for issuing occlusion queries
            mCubeVB = ll_create_cube_vb(LLVertexBuffer::MAP_VERTEX);
        }
        mCubeVB->setBuffer();

        mReflectionMapManager.doOcclusion();
        mHeroProbeManager.doOcclusion();
        gOcclusionCubeProgram.unbind();

        gGL.setColorMask(true, true);
    }

    if (LLPipeline::sUseOcclusion > 1 &&
        (sCull->hasOcclusionGroups() || LLVOCachePartition::sNeedsOcclusionCheck))
    {
        LLVertexBuffer::unbind();

        gGL.setColorMask(false, false);

        LLGLDisable blend(GL_BLEND);
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        LLGLDepthTest depth(GL_TRUE, GL_FALSE);

        LLGLDisable cull(GL_CULL_FACE);

        gOcclusionCubeProgram.bind();

        if (mCubeVB.isNull())
        { //cube VB will be used for issuing occlusion queries
            mCubeVB = ll_create_cube_vb(LLVertexBuffer::MAP_VERTEX);
        }
        mCubeVB->setBuffer();

        for (LLCullResult::sg_iterator iter = sCull->beginOcclusionGroups(); iter != sCull->endOcclusionGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            if (!group->isDead())
            {
                group->doOcclusion(&camera);
                group->clearOcclusionState(LLSpatialGroup::ACTIVE_OCCLUSION);
            }
        }

        //apply occlusion culling to object cache tree
        for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
        {
            LLVOCachePartition* vo_part = (*iter)->getVOCachePartition();
            if(vo_part)
            {
                vo_part->processOccluders(&camera);
            }
        }

        gGL.setColorMask(true, true);
    }
}

static const LLDrawable* firedodoSkyWithoutLegacyGeometry(LLCamera& camera, bool nativeSkyQueue, bool late) noexcept
{
    if (!nativeSkyQueue || !firedodoCanUseNativeSkyCullWorld(camera, false, nativeSkyQueue) || !gSky.mVOSkyp)
    {
        return nullptr;
    }
    const auto* skyDrawable = gSky.mVOSkyp->mDrawable.get();
    if (auto* proof = firedodo_sky_geometry_queue::active; proof && skyDrawable)
    {
        if (late) ++proof->eligibleLatePasses;
        else ++proof->eligibleDisplays;
        if (proof->forceLegacy) return nullptr;
    }
    return skyDrawable;
}

bool LLPipeline::updateDrawableGeom(LLDrawable* drawablep, const LLDrawable* skyWithoutLegacyGeometry, bool lateSkyQueue)
{
    const bool skipLegacySky = drawablep == skyWithoutLegacyGeometry;
    if (skipLegacySky)
    {
        if (auto* proof = firedodo_sky_geometry_queue::active)
        {
            ++proof->skippedQueuedBuilds;
            if (lateSkyQueue) ++proof->skippedLateBuilds;
        }
    }
    const bool update_complete = skipLegacySky || drawablep->updateGeometry();
    if (update_complete && assertInitialized())
    {
        drawablep->setState(LLDrawable::BUILT);
    }
    return update_complete;
}

void LLPipeline::updateGL()
{
    updateGL(nullptr);
}

firedodo_display_geometry::Queues LLPipeline::displayGeometryQueues() const noexcept
{
    return {mCreateQ.size(), mPartitionQ.size(), mBuildQ1.size(), mGroupQ1.size()};
}

void LLPipeline::updateGL(firedodo_display_geometry::Sample* profile)
{
    using namespace firedodo_display_geometry;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    const bool time_sliced = firedodoIsNativeD3D12ZeroGlModeActive();
    LLTimer update_timer;
    constexpr F32 kMaxUpdateGLSec = 0.0015f;
    if (profile) profile->queueStart = LLGLUpdate::sGLQ.size();
    while (!LLGLUpdate::sGLQ.empty())
    {
        LLGLUpdate* glu = LLGLUpdate::sGLQ.front();
        if (profile)
        {
            Interval* family = &profile->other;
            if (dynamic_cast<LLVOAvatar*>(glu)) family = &profile->avatar;
            else if (dynamic_cast<LLVOSurfacePatch*>(glu)) family = &profile->terrain;
            else if (dynamic_cast<LLViewerParcelOverlay*>(glu)) family = &profile->parcel;
            struct RestoreQueue
            {
                Sample* previous;
                ~RestoreQueue() { currentQueue = previous; }
            } restore{currentQueue};
            currentQueue = profile;
            const auto start = Clock::now();
            glu->updateGL();
            family->wallNs += elapsedNs(start);
            ++family->calls;
        }
        else
        {
            glu->updateGL();
        }
        glu->mInQ = false;
        LLGLUpdate::sGLQ.pop_front();
        if (time_sliced && update_timer.getElapsedTimeF32().value() >= kMaxUpdateGLSec)
        {
            break;
        }
    }
    if (profile) profile->queueEnd = LLGLUpdate::sGLQ.size();
}

void LLPipeline::clearRebuildGroups()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LLSpatialGroup::sg_vector_t hudGroups;

    mGroupQ1Locked = true;
    // Iterate through all drawables on the priority build queue,
    for (LLSpatialGroup::sg_vector_t::iterator iter = mGroupQ1.begin();
         iter != mGroupQ1.end(); ++iter)
    {
        LLSpatialGroup* group = *iter;

        if (!group || group->isDead())
        {
            continue;
        }
        // If the group contains HUD objects, save the group
        if (group->isHUDGroup())
        {
            hudGroups.push_back(group);
        }
        // Else, no HUD objects so clear the build state
        else
        {
            group->clearState(LLSpatialGroup::IN_BUILD_Q1);
        }
    }

    // Clear the group
    mGroupQ1.clear();
    for (LLSpatialGroup* group : sDeferredSuppressedQ1)
    {
        if (!group || group->isDead())
        {
            continue;
        }
        if (group->isHUDGroup())
        {
            hudGroups.push_back(group);
        }
        else
        {
            group->clearState(LLSpatialGroup::IN_BUILD_Q1);
        }
    }
    sDeferredSuppressedQ1.clear();
    sD3D12PriorityRebuildScheduler.reset();

    // Copy the saved HUD groups back in
    mGroupQ1.assign(hudGroups.begin(), hudGroups.end());
    mGroupQ1Locked = false;
}

void LLPipeline::clearRebuildDrawables()
{
    sUrgentSelfBuildQ.clear();
    for (LLDrawable* drawablep : sDeferredSuppressedBuildQ1)
    {
        if (drawablep && !drawablep->isDead())
        {
            drawablep->clearState(LLDrawable::IN_REBUILD_Q);
        }
    }
    sDeferredSuppressedBuildQ1.clear();
    // Clear all drawables on the priority build queue,
    for (LLDrawable::drawable_list_t::iterator iter = mBuildQ1.begin();
         iter != mBuildQ1.end(); ++iter)
    {
        LLDrawable* drawablep = *iter;
        if (drawablep && !drawablep->isDead())
        {
            drawablep->clearState(LLDrawable::IN_REBUILD_Q);
        }
    }
    mBuildQ1.clear();

    //clear all moving bridges
    for (LLDrawable::drawable_vector_t::iterator iter = mMovedBridge.begin();
         iter != mMovedBridge.end(); ++iter)
    {
        LLDrawable *drawablep = *iter;
        drawablep->clearState(LLDrawable::EARLY_MOVE | LLDrawable::MOVE_UNDAMPED | LLDrawable::ON_MOVE_LIST | LLDrawable::ANIMATED_CHILD);
    }
    mMovedBridge.clear();

    //clear all moving drawables
    for (LLDrawable::drawable_vector_t::iterator iter = mMovedList.begin();
         iter != mMovedList.end(); ++iter)
    {
        LLDrawable *drawablep = *iter;
        drawablep->clearState(LLDrawable::EARLY_MOVE | LLDrawable::MOVE_UNDAMPED | LLDrawable::ON_MOVE_LIST | LLDrawable::ANIMATED_CHILD);
    }
    mMovedList.clear();

    for (LLDrawable::drawable_vector_t::iterator iter = mShiftList.begin();
        iter != mShiftList.end(); ++iter)
    {
        LLDrawable *drawablep = *iter;
        drawablep->clearState(LLDrawable::EARLY_MOVE | LLDrawable::MOVE_UNDAMPED | LLDrawable::ON_MOVE_LIST | LLDrawable::ANIMATED_CHILD | LLDrawable::ON_SHIFT_LIST);
    }
    mShiftList.clear();
}

namespace
{
constexpr F32 kD3D12CombinedRebuildFrameBudgetSec = 0.0035f;
constexpr F32 kD3D12CombinedRebuildFrameBudgetOptSec = 0.0015f;
static U64 sD3D12RebuildBudgetFrame = 0xFFFFFFFFFFFFFFFFULL;
static F32 sD3D12RebuildSpentThisFrameSec = 0.0f;
static size_t sD3D12PriorityGroupsRebuiltThisFrame = 0;

inline bool firedodoStateSortBudgetOptEnabled() noexcept
{
    static const bool sEnabled = []() noexcept -> bool {
        const char* env = std::getenv("FIREDODO_D3D12_STATESORT_BUDGET_OPT");
        if (!env || env[0] == '\0')
        {
            return true;
        }
        return !(env[0] == '0' && env[1] == '\0');
    }();
    return sEnabled;
}

inline F32 getD3D12CombinedRebuildFrameBudgetSec() noexcept
{
    return firedodoStateSortBudgetOptEnabled()
        ? kD3D12CombinedRebuildFrameBudgetOptSec
        : kD3D12CombinedRebuildFrameBudgetSec;
}

inline void syncD3D12RebuildBudgetFrame() noexcept
{
    const U64 cur_frame =
        (static_cast<U64>(LLFrameTimer::getFrameCount()) << 32u) ^
        (static_cast<U64>(static_cast<U32>(gFrameCount)) << 16u) ^
        static_cast<U64>(LLDrawable::getCurrentFrame());
    if (sD3D12RebuildBudgetFrame != cur_frame)
    {
        sD3D12RebuildBudgetFrame = cur_frame;
        sD3D12RebuildSpentThisFrameSec = 0.0f;
        sD3D12PriorityGroupsRebuiltThisFrame = 0;
    }
}

inline F32 getD3D12RemainingRebuildBudgetSec() noexcept
{
    syncD3D12RebuildBudgetFrame();
    return llmax(0.0f, getD3D12CombinedRebuildFrameBudgetSec() - sD3D12RebuildSpentThisFrameSec);
}

inline F32 getD3D12SpentRebuildTimeSec() noexcept
{
    syncD3D12RebuildBudgetFrame();
    return sD3D12RebuildSpentThisFrameSec;
}

inline void addD3D12SpentRebuildTimeSec(F32 elapsed_sec) noexcept
{
    syncD3D12RebuildBudgetFrame();
    if (elapsed_sec > 0.0f)
    {
        sD3D12RebuildSpentThisFrameSec += elapsed_sec;
    }
}

inline const LLSpatialGroup* firedodoGetCurrentHoverSpatialGroup() noexcept
{
    if (!LLSelectMgr::instanceExists())
    {
        return nullptr;
    }
    LLSelectNode* hover_node = LLSelectMgr::getInstance()->getPrimaryHoverNode();
    LLViewerObject* hover_obj = hover_node ? hover_node->getObject() : nullptr;
    if (!hover_obj || hover_obj->isDead() || hover_obj->mDrawable.isNull())
    {
        return nullptr;
    }
    return hover_obj->mDrawable->getSpatialGroup();
}

struct FiredodoOwnerMemoCache
{
    static constexpr std::size_t kTableSize = 2048u;
    static constexpr std::size_t kMask = kTableSize - 1u;

    struct AttachOwnerEntry
    {
        std::uintptr_t vobjPtr = 0u;
        std::uint64_t epoch = 0u;
        LLVOAvatar* owner = nullptr;
    };

    struct AvatarGateEntry
    {
        std::uintptr_t avPtr = 0u;
        std::uint64_t suppressedEpoch = 0u;
        std::uint64_t cloudEpoch = 0u;
        std::uint64_t visualMuteEpoch = 0u;
        bool suppressed = false;
        bool cloudGated = false;
        bool visualMutedOrComplex = false;
    };

    struct BridgeGroupEntry
    {
        std::uintptr_t groupPtr = 0u;
        std::uint64_t epoch = 0u;
        bool suppressedOrGated = false;
        bool settledSuppressed = false;
    };

    std::uint64_t activeEpoch = 0u;
    std::uint64_t nextEpoch = 0u;
    std::array<AttachOwnerEntry, kTableSize> attachOwners{};
    std::array<AvatarGateEntry, kTableSize> avatarGates{};
    std::array<BridgeGroupEntry, kTableSize> bridgeGroups{};

    static std::size_t slotIndex(const void* ptr) noexcept
    {
        const std::uint64_t raw = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ptr)) >> 3u;
        return static_cast<std::size_t>((raw * 11400714819323198485ULL) >> 53u) & kMask;
    }
};

thread_local FiredodoOwnerMemoCache sFiredodoOwnerMemoCache;

struct ScopedFiredodoOwnerMemoPass
{
    std::uint64_t prevEpoch = 0u;

    ScopedFiredodoOwnerMemoPass() noexcept
        : prevEpoch(sFiredodoOwnerMemoCache.activeEpoch)
    {
        std::uint64_t next = ++sFiredodoOwnerMemoCache.nextEpoch;
        if (next == 0u)
        {
            next = ++sFiredodoOwnerMemoCache.nextEpoch;
        }
        sFiredodoOwnerMemoCache.activeEpoch = next;
    }

    ~ScopedFiredodoOwnerMemoPass() noexcept
    {
        sFiredodoOwnerMemoCache.activeEpoch = prevEpoch;
    }
};

inline LLVOAvatar* firedodoResolveAttachmentOwningAvatar(const LLViewerObject* vobj) noexcept
{
    if (!vobj || vobj->isDead() || !vobj->isAttachment() || vobj->isHUDAttachment())
    {
        return nullptr;
    }
    const std::uint64_t memoEpoch = sFiredodoOwnerMemoCache.activeEpoch;
    const std::uintptr_t vobjKey = reinterpret_cast<std::uintptr_t>(vobj);
    if (memoEpoch != 0u)
    {
        const auto& slot = sFiredodoOwnerMemoCache.attachOwners[FiredodoOwnerMemoCache::slotIndex(vobj)];
        if (slot.epoch == memoEpoch && slot.vobjPtr == vobjKey)
        {
            return slot.owner;
        }
    }
    LLVOAvatar* av = vobj->getAvatar();
    if (av && av->isControlAvatar())
    {
        if (LLVOAvatar* ancestor = const_cast<LLViewerObject*>(vobj)->getAvatarAncestor())
        {
            av = ancestor;
        }
    }
    if (memoEpoch != 0u)
    {
        auto& slot = sFiredodoOwnerMemoCache.attachOwners[FiredodoOwnerMemoCache::slotIndex(vobj)];
        slot.vobjPtr = vobjKey;
        slot.epoch = memoEpoch;
        slot.owner = av;
    }
    return av;
}

inline bool firedodoIsSettledD3D12SuppressedAvatar(const LLVOAvatar* av) noexcept
{
    if (!av || av->isSelf())
    {
        return false;
    }
    const std::uint64_t memoEpoch = sFiredodoOwnerMemoCache.activeEpoch;
    const std::uintptr_t avKey = reinterpret_cast<std::uintptr_t>(av);
    if (memoEpoch != 0u)
    {
        const auto& slot = sFiredodoOwnerMemoCache.avatarGates[FiredodoOwnerMemoCache::slotIndex(av)];
        if (slot.suppressedEpoch == memoEpoch && slot.avPtr == avKey)
        {
            return slot.suppressed;
        }
    }
    const bool suppressed =
        (av->isFullyLoaded() || av->isControlAvatar()) &&
        (firedodoIsAvatarD3D12Suppressed3D(av->getID()) ||
         firedodoIsAvatarD3D12SettledAnimatedProxy(av->getID()));
    if (memoEpoch != 0u)
    {
        auto& slot = sFiredodoOwnerMemoCache.avatarGates[FiredodoOwnerMemoCache::slotIndex(av)];
        if (slot.avPtr != avKey)
        {
            slot.cloudEpoch = 0u;
            slot.visualMuteEpoch = 0u;
            slot.avPtr = avKey;
        }
        slot.suppressedEpoch = memoEpoch;
        slot.suppressed = suppressed;
    }
    return suppressed;
}

inline bool firedodoIsDistantCloudGatedThisFrame(const LLVOAvatar* av) noexcept
{
    if (!av || gHeadlessClient || av->isSelf() || av->isControlAvatar() || av->isUIAvatar() ||
        av->isFullyLoaded() || av->isDead())
    {
        return false;
    }
    const std::uint64_t memoEpoch = sFiredodoOwnerMemoCache.activeEpoch;
    const std::uintptr_t avKey = reinterpret_cast<std::uintptr_t>(av);
    if (memoEpoch != 0u)
    {
        const auto& slot = sFiredodoOwnerMemoCache.avatarGates[FiredodoOwnerMemoCache::slotIndex(av)];
        if (slot.cloudEpoch == memoEpoch && slot.avPtr == avKey)
        {
            return slot.cloudGated;
        }
    }
    constexpr F32 kNearCloudRadiusSq = 20.0f * 20.0f;
    bool gated = false;
    const LLVector3 avPos = av->getRenderPosition();
    const F32 camDistSq = (avPos - LLViewerCamera::getInstance()->getOrigin()).lengthSquared();
    if (camDistSq > kNearCloudRadiusSq)
    {
        const LLVector3 selfPos = isAgentAvatarValid()
            ? gAgentAvatarp->getRenderPosition()
            : gAgent.getPositionAgent();
        if ((avPos - selfPos).lengthSquared() > kNearCloudRadiusSq)
        {
            const U32 frameNum = static_cast<U32>(LLFrameTimer::getFrameCount());
            const U32 localId = static_cast<U32>(av->getLocalID());
            gated = ((frameNum + localId) & 7u) != 0u;
        }
    }
    if (memoEpoch != 0u)
    {
        auto& slot = sFiredodoOwnerMemoCache.avatarGates[FiredodoOwnerMemoCache::slotIndex(av)];
        if (slot.avPtr != avKey)
        {
            slot.suppressedEpoch = 0u;
            slot.visualMuteEpoch = 0u;
            slot.avPtr = avKey;
        }
        slot.cloudEpoch = memoEpoch;
        slot.cloudGated = gated;
    }
    return gated;
}

inline bool firedodoIsAvatarVisualMutedOrComplex(LLVOAvatar* av) noexcept
{
    if (!av || av->isSelf())
    {
        return false;
    }
    const std::uint64_t memoEpoch = sFiredodoOwnerMemoCache.activeEpoch;
    const std::uintptr_t avKey = reinterpret_cast<std::uintptr_t>(av);
    if (memoEpoch != 0u)
    {
        const auto& slot = sFiredodoOwnerMemoCache.avatarGates[FiredodoOwnerMemoCache::slotIndex(av)];
        if (slot.visualMuteEpoch == memoEpoch && slot.avPtr == avKey)
        {
            return slot.visualMutedOrComplex;
        }
    }
    const auto aoa = av->getOverallAppearance();
    const bool mutedOrComplex =
        (aoa == LLVOAvatar::AOA_JELLYDOLL) ||
        (aoa == LLVOAvatar::AOA_INVISIBLE) ||
        av->isTooComplex() ||
        av->isVisuallyMuted() ||
        av->isInMuteList() ||
        av->isRlvSilhouette();
    if (memoEpoch != 0u)
    {
        auto& slot = sFiredodoOwnerMemoCache.avatarGates[FiredodoOwnerMemoCache::slotIndex(av)];
        if (slot.avPtr != avKey)
        {
            slot.suppressedEpoch = 0u;
            slot.cloudEpoch = 0u;
            slot.avPtr = avKey;
        }
        slot.visualMuteEpoch = memoEpoch;
        slot.visualMutedOrComplex = mutedOrComplex;
    }
    return mutedOrComplex;
}

inline bool firedodoIsSuppressedImpostorBridge(LLSpatialBridge* bridge) noexcept
{
    if (!bridge || bridge->isDead())
    {
        return false;
    }
    LLDrawable* rootD = bridge->mDrawable;
    LLViewerObject* vobj = (rootD && !rootD->isDead())
        ? rootD->getVObj()
        : bridge->getVObj();
    LLVOAvatar* av = firedodoResolveAttachmentOwningAvatar(vobj);
    return firedodoIsSettledD3D12SuppressedAvatar(av) ||
           firedodoIsDistantCloudGatedThisFrame(av);
}

inline LLVOAvatar* firedodoResolveBridgeGroupOwningAvatar(LLSpatialGroup* group) noexcept
{
    LLSpatialPartition* part = group->getSpatialPartition();
    LLSpatialBridge* bridge = part ? part->asBridge() : nullptr;
    if (!bridge || bridge->isDead())
    {
        return nullptr;
    }
    LLViewerObject* vobj = (bridge->mDrawable && !bridge->mDrawable->isDead())
        ? bridge->mDrawable->getVObj()
        : bridge->getVObj();
    return (vobj && vobj->isAttachment() && !vobj->isHUDAttachment())
        ? firedodoResolveAttachmentOwningAvatar(vobj)
        : (vobj ? vobj->getAvatar() : nullptr);
}

// Round 21: bounded rebuild priority for the (at most two) avatars whose first
// impostor is blocked on attachment face VBOs. Without it their drawables and
// groups wait behind thousands of queued crowd groups under the shared budget.
constexpr std::size_t kFiredodoFirstBakeFocusGroupsPerFrame = 12u;
constexpr U32 kFiredodoFirstBakeFocusDrawablesPerFrame = 24u;
constexpr F32 kFiredodoFirstBakeFocusExtraSec = 0.0020f;

struct FiredodoFirstBakeFocusSnapshot
{
    std::array<LLUUID, 4> ids{};
    std::size_t count = 0u;

    void refresh() noexcept
    {
        count = firedodoCopyFirstBakeFocusAvatars(ids.data(), ids.size());
    }

    bool contains(const LLVOAvatar* av) const noexcept
    {
        if (!count || !av || av->isDead() || av->isSelf())
        {
            return false;
        }
        const LLUUID& id = av->getID();
        for (std::size_t i = 0u; i < count; ++i)
        {
            if (ids[i] == id)
            {
                return true;
            }
        }
        return false;
    }

    bool ownsGroup(LLSpatialGroup* group) const noexcept
    {
        if (!count || !group || group->isDead())
        {
            return false;
        }
        if (group->mAvatarp)
        {
            return contains(group->mAvatarp);
        }
        return contains(firedodoResolveBridgeGroupOwningAvatar(group));
    }
};

struct FiredodoFirstBakeFocusStats
{
    U64 focusFrames = 0u;
    U64 groupsGranted = 0u;
    U64 drawablesGranted = 0u;
    std::size_t maxGroupQ1 = 0u;
    std::size_t maxBuildQ1 = 0u;
};
static FiredodoFirstBakeFocusStats sFiredodoFirstBakeFocusStats;

inline FiredodoOwnerMemoCache::BridgeGroupEntry firedodoEvalBridgeGroupSuppression(LLSpatialGroup* group) noexcept
{
    const std::uint64_t memoEpoch = sFiredodoOwnerMemoCache.activeEpoch;
    const std::uintptr_t groupKey = reinterpret_cast<std::uintptr_t>(group);
    if (memoEpoch != 0u)
    {
        const auto& slot = sFiredodoOwnerMemoCache.bridgeGroups[FiredodoOwnerMemoCache::slotIndex(group)];
        if (slot.epoch == memoEpoch && slot.groupPtr == groupKey)
        {
            return slot;
        }
    }
    LLVOAvatar* av = firedodoResolveBridgeGroupOwningAvatar(group);
    const bool settled = firedodoIsSettledD3D12SuppressedAvatar(av);
    const bool suppressedOrGated = settled || firedodoIsDistantCloudGatedThisFrame(av);
    FiredodoOwnerMemoCache::BridgeGroupEntry entry{groupKey, memoEpoch, suppressedOrGated, settled};
    if (memoEpoch != 0u)
    {
        sFiredodoOwnerMemoCache.bridgeGroups[FiredodoOwnerMemoCache::slotIndex(group)] = entry;
    }
    return entry;
}

inline bool firedodoIsSuppressedImpostorBridgeGroup(LLSpatialGroup* group) noexcept
{
    if (!group || group->isDead())
    {
        return false;
    }
    return firedodoEvalBridgeGroupSuppression(group).suppressedOrGated;
}

inline bool firedodoIsSettledSuppressedImpostorBridgeGroup(LLSpatialGroup* group) noexcept
{
    if (!group || group->isDead() || group->isHUDGroup())
    {
        return false;
    }
    return firedodoEvalBridgeGroupSuppression(group).settledSuppressed;
}

inline firedodo_step2a_cache::StateSortGroupThrottleInput firedodoBuildStateSortGroupQuickInput(
    LLSpatialGroup* group,
    U32 frameNum,
    const LLSpatialGroup* hoverGroup,
    F32 minDistantMeters,
    bool& outNeedsElementScan) noexcept
{
    outNeedsElementScan = false;
    firedodo_step2a_cache::StateSortGroupThrottleInput in{};
    in.frameNum = frameNum;
    if (!group || group->isDead())
    {
        in.hasUrgentDrawable = true;
        return in;
    }
    in.groupHash = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(group));
    in.groupDistance = group->mDistance;
    in.lastUpdateDistance = group->mLastUpdateDistance;
    LLSpatialPartition* part = group->getSpatialPartition();
    in.isVolumePartition = (part != nullptr && part->mPartitionType == LLViewerRegion::PARTITION_VOLUME);
    in.isBridge = (part != nullptr && part->asBridge() != nullptr);
    in.isHud = group->isHUDGroup();
    in.isSelfAvatar = (isAgentAvatarValid() &&
                       group->mAvatarp == static_cast<const LLVOAvatar*>(gAgentAvatarp.get()));
    in.hasDrawMap = !group->mDrawMap.empty();
    in.hasNewDrawInfo = group->hasState(LLSpatialGroup::NEW_DRAWINFO);
    in.hasGeomOrMeshDirty = group->hasState(
        LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY |
        LLSpatialGroup::ALPHA_DIRTY | LLSpatialGroup::OBJECT_DIRTY);
    if (hoverGroup != nullptr && group == hoverGroup)
    {
        in.hasUrgentDrawable = true;
        return in;
    }
    if (!in.isVolumePartition || in.isBridge || in.isHud || in.isSelfAvatar ||
        !in.hasDrawMap || in.hasNewDrawInfo ||
        !std::isfinite(in.groupDistance) || in.groupDistance <= minDistantMeters)
    {
        return in;
    }
    if (group->mDrawMap.find(LLRenderPass::PASS_GLOW) != group->mDrawMap.end() ||
        group->mDrawMap.find(LLRenderPass::PASS_GLTF_GLOW) != group->mDrawMap.end())
    {
        in.hasUrgentDrawable = true;
        return in;
    }
    if (group->getElementCount() > 256u)
    {
        in.hasUrgentDrawable = true;
        return in;
    }
    outNeedsElementScan = true;
    return in;
}

inline void firedodoScanStateSortGroupUrgentElements(
    LLSpatialGroup* group,
    firedodo_step2a_cache::StateSortGroupThrottleInput& ioIn) noexcept
{
    if (!group || group->isDead() || ioIn.hasUrgentDrawable || ioIn.isSelfAvatar)
    {
        return;
    }
    for (LLSpatialGroup::element_iter it = group->getDataBegin(), endIt = group->getDataEnd();
         it != endIt;
         ++it)
    {
        LLViewerOctreeEntry* octEntry = *it;
        LLDrawable* drawablep = octEntry ? static_cast<LLDrawable*>(octEntry->getDrawable()) : nullptr;
        if (!drawablep || drawablep->isDead())
        {
            continue;
        }
        if (firedodoIsSelfOrSelfAttachmentDrawable(drawablep))
        {
            ioIn.isSelfAvatar = true;
            return;
        }
        if (drawablep->isSpatialBridge() ||
            drawablep->isActive() ||
            drawablep->isNew() ||
            drawablep->isState(LLDrawable::ANIMATED_CHILD | LLDrawable::REBUILD_RIGGED | LLDrawable::REBUILD_ALL))
        {
            ioIn.hasUrgentDrawable = true;
            return;
        }
        LLViewerObject* vobj = drawablep->getVObj();
        if (!vobj || vobj->isDead())
        {
            continue;
        }
        if (vobj->isSelected() || vobj->isAnySelected() ||
            vobj->isAttachment() || vobj->isAvatar() || vobj->isHUDAttachment())
        {
            ioIn.hasUrgentDrawable = true;
            return;
        }
        if (vobj->getPCode() == LL_PCODE_VOLUME)
        {
            const LLVOVolume* vov = static_cast<const LLVOVolume*>(vobj);
            if (vov->isRiggedMesh() || vov->isAnimatedObject() || vov->mTextureAnimp != nullptr)
            {
                ioIn.hasUrgentDrawable = true;
                return;
            }
        }
    }
}

inline firedodo_step2a_cache::StateSortGroupThrottleInput firedodoBuildStateSortGroupThrottleInput(
    LLSpatialGroup* group,
    U32 frameNum,
    const LLSpatialGroup* hoverGroup,
    F32 minDistantMeters = 32.0f) noexcept
{
    bool needsElementScan = false;
    auto in = firedodoBuildStateSortGroupQuickInput(group, frameNum, hoverGroup, minDistantMeters, needsElementScan);
    if (needsElementScan)
    {
        firedodoScanStateSortGroupUrgentElements(group, in);
    }
    return in;
}
} // namespace

void LLPipeline::rebuildPriorityGroups()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LL_PROFILE_GPU_ZONE("rebuildPriorityGroups");
    assertInitialized();
    if (firedodo_directional_shadow_capture::activeFrame != nullptr)
    {
        return;
    }
    const ScopedFiredodoOwnerMemoPass ownerMemoScope;

    LLTimer rebuild_timer;
    const bool d3d12_cutover = firedodoIsNativeD3D12FullCutoverActive();
    const bool zero_gl_started =
        firedodoIsNativeD3D12ZeroGlModeActive() && (LLStartUp::getStartupState() >= STATE_STARTED);
    const bool skip_settled_suppressed_groups =
        zero_gl_started && !gGLManager.mIsDisabled &&
        !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot && !gSnapshot;
    if (!d3d12_cutover && !sRenderingHUDs)
    {
        gMeshRepo.notifyLoadedMeshes();
    }
    const F32 mesh_delivery_time = rebuild_timer.getElapsedTimeF32().value();

    const bool use_frame_budget =
        !gCubeSnapshot && !gSnapshot &&
        (zero_gl_started || (firedodo_directional_shadow_capture::activeFrame == nullptr));
    const bool use_d3d12_combined_budget =
        (d3d12_cutover || zero_gl_started) && use_frame_budget && !sRenderingHUDs;
    const bool state_sort_budget_opt =
        use_d3d12_combined_budget && firedodoStateSortBudgetOptEnabled();
    const F32 prior_spent_sec = use_d3d12_combined_budget ? getD3D12SpentRebuildTimeSec() : 0.0f;
    static LLVector3 sLastPriorityRebuildCamOrigin;
    static LLVector3 sLastPriorityRebuildCamAt(0.0f, 1.0f, 0.0f);
    static F32 sLastPriorityRebuildCamFov = 1.0472f;
    static U32 sPriorityRebuildCamMoveTail = 0u;
    static bool sHasLastPriorityRebuildCamOrigin = false;
    bool is_priority_rebuild_cam_moving = false;
    if (zero_gl_started)
    {
        LLViewerCamera* prioCam = LLViewerCamera::getInstance();
        const LLVector3& curCamOrigin = prioCam->getOrigin();
        const LLVector3& curCamAt = prioCam->getAtAxis();
        const F32 curCamFov = prioCam->getView();
        if (curCamOrigin.isFinite())
        {
            bool camMovedNow = false;
            if (sHasLastPriorityRebuildCamOrigin)
            {
                const F32 moveSq = (curCamOrigin - sLastPriorityRebuildCamOrigin).lengthSquared();
                camMovedNow = std::isfinite(moveSq) && (moveSq > (0.04f * 0.04f));
                if (!camMovedNow && curCamAt.isFinite())
                {
                    const F32 atDot = curCamAt * sLastPriorityRebuildCamAt;
                    if (std::isfinite(atDot) && atDot < 0.9994f)
                    {
                        camMovedNow = true;
                    }
                }
                if (!camMovedNow && std::isfinite(curCamFov) &&
                    std::fabs(curCamFov - sLastPriorityRebuildCamFov) > 0.004f)
                {
                    camMovedNow = true;
                }
            }
            if (camMovedNow)
            {
                sPriorityRebuildCamMoveTail = 6u;
            }
            else if (sPriorityRebuildCamMoveTail > 0u)
            {
                --sPriorityRebuildCamMoveTail;
            }
            is_priority_rebuild_cam_moving = camMovedNow || (sPriorityRebuildCamMoveTail > 0u);
            sLastPriorityRebuildCamOrigin = curCamOrigin;
            if (curCamAt.isFinite()) sLastPriorityRebuildCamAt = curCamAt;
            if (std::isfinite(curCamFov)) sLastPriorityRebuildCamFov = curCamFov;
            sHasLastPriorityRebuildCamOrigin = true;
        }
    }
    F32 kMaxPriorityRebuildBudgetSec = use_d3d12_combined_budget
        ? getD3D12RemainingRebuildBudgetSec()
        : (zero_gl_started ? 0.0035f : (d3d12_cutover ? 0.0025f : 0.004f));
    size_t min_urgent_groups_per_frame = state_sort_budget_opt ? 2u : (zero_gl_started ? 16u : 1u);
    if (zero_gl_started && is_priority_rebuild_cam_moving)
    {
        kMaxPriorityRebuildBudgetSec = llmin(kMaxPriorityRebuildBudgetSec, state_sort_budget_opt ? 0.0018f : 0.0035f);
        min_urgent_groups_per_frame = state_sort_budget_opt
            ? 2u
            : std::max<size_t>(1u, std::min<size_t>(min_urgent_groups_per_frame, 4u));
    }
    const LLSpatialGroup* hover_group = state_sort_budget_opt ? firedodoGetCurrentHoverSpatialGroup() : nullptr;
    const U32 cur_frame_num = static_cast<U32>(LLFrameTimer::getFrameCount());
    FiredodoFirstBakeFocusSnapshot first_bake_focus;
    if (zero_gl_started && !sRenderingHUDs)
    {
        first_bake_focus.refresh();
    }
    std::size_t first_bake_focus_groups = 0u;
    auto grantFirstBakeFocusGroup = [&](LLSpatialGroup* g) noexcept -> bool {
        if (!first_bake_focus.count ||
            first_bake_focus_groups >= kFiredodoFirstBakeFocusGroupsPerFrame ||
            !first_bake_focus.ownsGroup(g) ||
            rebuild_timer.getElapsedTimeF32().value() >= kMaxPriorityRebuildBudgetSec + kFiredodoFirstBakeFocusExtraSec)
        {
            return false;
        }
        ++first_bake_focus_groups;
        return true;
    };
    if (use_d3d12_combined_budget)
    {
        syncD3D12RebuildBudgetFrame();
    }

    mGroupQ1Locked = true;
    size_t groups_rebuilt = 0;
    if (!sRenderingHUDs)
    {
        static std::size_t sDeferredSuppressedDrainCursor = 0u;
        const bool checkSuppression = state_sort_budget_opt && skip_settled_suppressed_groups;
        const std::size_t queueSize = sDeferredSuppressedQ1.size();
        const std::size_t maxChecks = checkSuppression
            ? std::min<std::size_t>(queueSize, is_priority_rebuild_cam_moving ? 32u : 128u)
            : queueSize;
        for (std::size_t inspected = 0u; inspected < maxChecks && !sDeferredSuppressedQ1.empty(); ++inspected)
        {
            if (sDeferredSuppressedDrainCursor >= sDeferredSuppressedQ1.size())
            {
                sDeferredSuppressedDrainCursor = 0u;
            }
            const std::size_t i = sDeferredSuppressedDrainCursor;
            LLSpatialGroup* g = sDeferredSuppressedQ1[i].get();
            if (!g || g->isDead() || !g->hasState(LLSpatialGroup::GEOM_DIRTY))
            {
                if (g)
                {
                    g->clearState(LLSpatialGroup::IN_BUILD_Q1);
                    mGroupSaveQ1.push_back(std::move(sDeferredSuppressedQ1[i]));
                }
            }
            else if (!checkSuppression || (!firedodoIsSettledSuppressedImpostorBridgeGroup(g) &&
                                           !firedodoIsSuppressedImpostorBridgeGroup(g)))
            {
                mGroupQ1.push_back(std::move(sDeferredSuppressedQ1[i]));
            }
            else
            {
                ++sDeferredSuppressedDrainCursor;
                continue;
            }
            if (i + 1u < sDeferredSuppressedQ1.size())
            {
                sDeferredSuppressedQ1[i] = std::move(sDeferredSuppressedQ1.back());
            }
            sDeferredSuppressedQ1.pop_back();
        }
    }
    if (sRenderingHUDs)
    {
        // HUD pass: rebuild ONLY HUD spatial groups without draining sDeferredSuppressedQ1
        // or resetting the main world's sD3D12PriorityRebuildScheduler!
        bool anyHudOrDeadInQ1 = false;
        for (const auto& gPtr : mGroupQ1)
        {
            LLSpatialGroup* g = gPtr.get();
            if (!g || g->isDead() || g->isHUDGroup())
            {
                anyHudOrDeadInQ1 = true;
                break;
            }
        }
        if (anyHudOrDeadInQ1)
        {
            const std::size_t prevDeferredPrefix = sD3D12PriorityRebuildScheduler.deferredPrefixCount();
            bool removedBeforePrefix = false;
            std::size_t writeIdx = 0u;
            for (std::size_t readIdx = 0u; readIdx < mGroupQ1.size(); ++readIdx)
            {
                LLSpatialGroup* group = mGroupQ1[readIdx].get();
                if (!group)
                {
                    if (readIdx < prevDeferredPrefix) removedBeforePrefix = true;
                    continue;
                }
                if (group->isDead())
                {
                    if (readIdx < prevDeferredPrefix) removedBeforePrefix = true;
                    group->clearState(LLSpatialGroup::IN_BUILD_Q1);
                    mGroupSaveQ1.push_back(std::move(mGroupQ1[readIdx]));
                    continue;
                }
                if (group->isHUDGroup())
                {
                    if (readIdx < prevDeferredPrefix) removedBeforePrefix = true;
                    group->rebuildGeom();
                    group->clearState(LLSpatialGroup::IN_BUILD_Q1);
                    mGroupSaveQ1.push_back(std::move(mGroupQ1[readIdx]));
                    ++groups_rebuilt;
                    continue;
                }
                if (writeIdx != readIdx)
                {
                    mGroupQ1[writeIdx] = std::move(mGroupQ1[readIdx]);
                }
                ++writeIdx;
            }
            mGroupQ1.resize(writeIdx);
            if (removedBeforePrefix)
            {
                sD3D12PriorityRebuildScheduler.reset();
            }
            else
            {
                sD3D12PriorityRebuildScheduler.syncQueueSize(mGroupQ1.size());
            }
        }
    }
    else if (state_sort_budget_opt)
    {
        if (skip_settled_suppressed_groups)
        {
            sD3D12PriorityRebuildScheduler.syncQueueSize(mGroupQ1.size());
            const std::size_t prefixCount = sD3D12PriorityRebuildScheduler.deferredPrefixCount();
            for (std::size_t idx = prefixCount; idx < mGroupQ1.size();)
            {
                LLSpatialGroup* g = mGroupQ1[idx].get();
                if (g && !g->isDead() && g->hasState(LLSpatialGroup::GEOM_DIRTY) &&
                    (firedodoIsSettledSuppressedImpostorBridgeGroup(g) ||
                     firedodoIsSuppressedImpostorBridgeGroup(g)))
                {
                    sDeferredSuppressedQ1.push_back(std::move(mGroupQ1[idx]));
                    if (idx + 1u < mGroupQ1.size())
                    {
                        mGroupQ1[idx] = std::move(mGroupQ1.back());
                    }
                    mGroupQ1.pop_back();
                    continue;
                }
                ++idx;
            }
        }
        firedodo_step2a_cache::PriorityRebuildQueuePolicy policy{};
        policy.nearDistMeters = 32.0f;
        policy.maxNewTailElementScansPerFrame = 16u;
        policy.maxDeferredInspectBatchPerFrame = 32u;
        policy.maxDistantStaticRebuildsPerFrame = 8u;
        policy.minUrgentGroupsPerFrame = min_urgent_groups_per_frame;
        policy.maxVisibleForwardProgressPerFrame = 1u;
        if (use_d3d12_combined_budget && kMaxPriorityRebuildBudgetSec <= 0.0f)
        {
            policy.minUrgentGroupsPerFrame = 0u;
            policy.maxVisibleForwardProgressPerFrame = 0u;
        }

        auto isExemptParticleGroup = [&](LLSpatialGroup* group) noexcept -> bool {
            const LLSpatialPartition* group_part = group->getSpatialPartition();
            const U32 group_part_type = group_part ? group_part->mPartitionType : LLViewerRegion::PARTITION_NONE;
            if (group_part_type == LLViewerRegion::PARTITION_HUD_PARTICLE)
            {
                return true;
            }
            if (group_part_type == LLViewerRegion::PARTITION_PARTICLE && group->mDrawMap.empty())
            {
                return rebuild_timer.getElapsedTimeF32().value() < kMaxPriorityRebuildBudgetSec;
            }
            return false;
        };
        auto isFrustumVisibleGroup = [](LLSpatialGroup* group) noexcept -> bool {
            const LLSpatialPartition* group_part = group->getSpatialPartition();
            const U32 group_part_type = group_part ? group_part->mPartitionType : LLViewerRegion::PARTITION_NONE;
            const bool is_particle_group =
                (group_part_type == LLViewerRegion::PARTITION_PARTICLE ||
                 group_part_type == LLViewerRegion::PARTITION_HUD_PARTICLE);
            return !is_particle_group && (group->isVisible() || group->isRecentlyVisible());
        };

        sD3D12PriorityRebuildScheduler.processQueue(
            mGroupQ1,
            policy,
            use_frame_budget,
            kMaxPriorityRebuildBudgetSec,
            prior_spent_sec,
            sD3D12PriorityGroupsRebuiltThisFrame,
            sRenderingHUDs,
            [](LLSpatialGroup* g) noexcept { return g->isDead(); },
            [&](LLSpatialGroup* g) {
                g->clearState(LLSpatialGroup::IN_BUILD_Q1);
                mGroupSaveQ1.push_back(g);
            },
            [](LLSpatialGroup* g) noexcept { return g->isHUDGroup(); },
            isExemptParticleGroup,
            isFrustumVisibleGroup,
            [&, nearRemoteAvatarUrgentBridges = U32{0u}](LLSpatialGroup* g) mutable noexcept {
                if (grantFirstBakeFocusGroup(g))
                {
                    return true;
                }
                if (sD3D12PriorityGroupsRebuiltThisFrame + groups_rebuilt >= min_urgent_groups_per_frame &&
                    rebuild_timer.getElapsedTimeF32().value() >= kMaxPriorityRebuildBudgetSec)
                {
                    return false;
                }
                if (isAgentAvatarValid() &&
                    g->mAvatarp == static_cast<const LLVOAvatar*>(gAgentAvatarp.get()))
                {
                    return true;
                }
                if (LLSpatialPartition* part = g->getSpatialPartition())
                {
                    if (LLSpatialBridge* bridge = part->asBridge())
                    {
                        if (firedodoIsSelfOrSelfAttachmentDrawable(bridge))
                        {
                            return true;
                        }
                        // Round 11: Give approached near-3D remote avatars (<=12m) bounded urgent
                        // rebuild priority (up to 2 bridge groups/frame) so mesh attachments don't
                        // starve behind 72-avatar mGroupQ1 backlogs.
                        if (nearRemoteAvatarUrgentBridges < 2u &&
                            g->mDistance <= 12.0f &&
                            bridge->mDrawable && !bridge->mDrawable->isDead())
                        {
                            if (LLViewerObject* bObj = bridge->mDrawable->getVObj();
                                bObj && !bObj->isDead() && bObj->isAttachment())
                            {
                                if (LLVOAvatar* bAv = bObj->getAvatar();
                                    bAv && !bAv->isDead() && !bAv->isSelf() &&
                                    bAv->isD3D12Near3D())
                                {
                                    ++nearRemoteAvatarUrgentBridges;
                                    return true;
                                }
                            }
                        }
                    }
                }
                return false;
            },
            [&](LLSpatialGroup* g) noexcept {
                if (firedodoIsSuppressedImpostorBridgeGroup(g))
                {
                    return true;
                }
                bool needsElementScan = false;
                const auto qIn = firedodoBuildStateSortGroupQuickInput(
                    g, cur_frame_num, hover_group, policy.nearDistMeters, needsElementScan);
                return needsElementScan &&
                    !firedodo_step2a_cache::isPriorityRebuildGroupUrgent(qIn, policy.nearDistMeters);
            },
            [&](LLSpatialGroup* g, bool& outIsSelfAvatar) noexcept {
                if (firedodoIsSuppressedImpostorBridgeGroup(g))
                {
                    outIsSelfAvatar = false;
                    return false;
                }
                firedodo_step2a_cache::StateSortGroupThrottleInput scanIn{};
                scanIn.frameNum = cur_frame_num;
                scanIn.isVolumePartition = true;
                scanIn.hasDrawMap = true;
                scanIn.groupDistance = g->mDistance;
                firedodoScanStateSortGroupUrgentElements(g, scanIn);
                outIsSelfAvatar = scanIn.isSelfAvatar;
                return scanIn.hasUrgentDrawable || scanIn.isSelfAvatar;
            },
            [&]() noexcept { return rebuild_timer.getElapsedTimeF32().value(); },
            [&](LLSpatialGroup* g) {
                g->rebuildGeom();
                g->clearState(LLSpatialGroup::IN_BUILD_Q1);
                mGroupSaveQ1.push_back(g);
                ++groups_rebuilt;
            });
    }
    else
    {
        sD3D12PriorityRebuildScheduler.reset();
        LLSpatialGroup::sg_vector_t deferred_groups;
        size_t visible_groups_rebuilt = 0;
        // Iterate through drawables on the priority build queue within frame budget
        for (LLSpatialGroup::sg_vector_t::iterator iter = mGroupQ1.begin();
             iter != mGroupQ1.end(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            if (!group)
            {
                continue;
            }
            if (group->isDead())
            {
                group->clearState(LLSpatialGroup::IN_BUILD_Q1);
                mGroupSaveQ1.push_back(group);
                continue;
            }
            if (sRenderingHUDs && !group->isHUDGroup())
            {
                deferred_groups.push_back(group);
                continue;
            }
            if (skip_settled_suppressed_groups &&
                group->hasState(LLSpatialGroup::GEOM_DIRTY) &&
                firedodoIsSettledSuppressedImpostorBridgeGroup(group))
            {
                deferred_groups.push_back(group);
                continue;
            }
            const size_t total_urgent_this_frame = use_d3d12_combined_budget
                ? (sD3D12PriorityGroupsRebuiltThisFrame + groups_rebuilt)
                : groups_rebuilt;
            const LLSpatialPartition* group_part = group->getSpatialPartition();
            const U32 group_part_type = group_part ? group_part->mPartitionType : LLViewerRegion::PARTITION_NONE;
            const bool is_particle_group =
                (group_part_type == LLViewerRegion::PARTITION_PARTICLE ||
                 group_part_type == LLViewerRegion::PARTITION_HUD_PARTICLE);
            const bool exempt_particle_group =
                is_particle_group &&
                (group->mDrawMap.empty() || group->isVisible() || group->isRecentlyVisible() ||
                 group_part_type == LLViewerRegion::PARTITION_HUD_PARTICLE);
            const bool is_frustum_visible_group =
                !is_particle_group && (group->isVisible() || group->isRecentlyVisible());
            const bool allow_visible_forward_progress =
                is_frustum_visible_group && (visible_groups_rebuilt < 2u);
            const F32 elapsed_now_sec = use_frame_budget ? rebuild_timer.getElapsedTimeF32().value() : 0.0f;
            if (use_frame_budget && !group->isHUDGroup() && !exempt_particle_group &&
                !allow_visible_forward_progress &&
                total_urgent_this_frame >= min_urgent_groups_per_frame &&
                (groups_rebuilt > 0 || (use_d3d12_combined_budget && prior_spent_sec > 0.0f)) &&
                elapsed_now_sec >= kMaxPriorityRebuildBudgetSec &&
                !firedodoIsSelfAvatarSpatialGroup(group) &&
                !grantFirstBakeFocusGroup(group))
            {
                deferred_groups.push_back(group);
                continue;
            }
            group->rebuildGeom();
            group->clearState(LLSpatialGroup::IN_BUILD_Q1);
            mGroupSaveQ1.push_back(group);
            ++groups_rebuilt;
            if (is_frustum_visible_group)
            {
                ++visible_groups_rebuilt;
            }
        }
        mGroupQ1.swap(deferred_groups);
    }
    mGroupQ1Locked = false;

    if (zero_gl_started && !sRenderingHUDs)
    {
        auto& stats = sFiredodoFirstBakeFocusStats;
        if (first_bake_focus.count) ++stats.focusFrames;
        stats.groupsGranted += first_bake_focus_groups;
        stats.maxGroupQ1 = std::max(stats.maxGroupQ1, mGroupQ1.size() + sDeferredSuppressedQ1.size());
        stats.maxBuildQ1 = std::max(stats.maxBuildQ1, mBuildQ1.size());
        static LLTimer sFirstBakeFocusReportTimer;
        if (sFirstBakeFocusReportTimer.getElapsedTimeF32() >= 2.f)
        {
            sFirstBakeFocusReportTimer.reset();
            if (stats.focusFrames || stats.maxGroupQ1 >= 64u)
            {
                LL_INFOS("Firedodo") << "D3D12RebuildQueueFocus frame=" << cur_frame_num
                    << " focusAvatars=" << first_bake_focus.count
                    << " focusFrames=" << stats.focusFrames
                    << " groupsGranted=" << stats.groupsGranted
                    << " drawablesGranted=" << stats.drawablesGranted
                    << " maxGroupQ1=" << stats.maxGroupQ1
                    << " maxBuildQ1=" << stats.maxBuildQ1 << LL_ENDL;
            }
            stats = FiredodoFirstBakeFocusStats{};
        }
    }

    // Separate mesh delivery from group rebuilding before changing either
    // queue's scheduling. Log only after releasing the rebuild-list lock.
    const F32 total_time = rebuild_timer.getElapsedTimeF32().value();
    if (use_d3d12_combined_budget)
    {
        sD3D12PriorityGroupsRebuiltThisFrame += groups_rebuilt;
        addD3D12SpentRebuildTimeSec(total_time);
    }
    if (!gCubeSnapshot && !gSnapshot && total_time > 0.008f)
    {
        static LLTimer report_timer;
        static bool reported = false;
        if (!reported || report_timer.getElapsedTimeF32() >= 2.f)
        {
            report_timer.reset();
            reported = true;
            LL_WARNS("Firedodo") << "GeometryRebuildSlow frame=" << LLFrameTimer::getFrameCount()
                << " camera=" << static_cast<S32>(LLViewerCamera::sCurCameraID)
                << " totalMs=" << total_time * 1000.f
                << " meshDeliveryMs=" << mesh_delivery_time * 1000.f
                << " groupRebuildMs=" << (total_time - mesh_delivery_time) * 1000.f
                << " groupsRebuilt=" << groups_rebuilt
                << " groupsDeferred=" << mGroupQ1.size()
                << " cpuWallTime=1 gpuWaitAdded=0" << LL_ENDL;
        }
    }
}

static U32 sFiredodoLastUpdateGeomMeshNotifyFrame = 0xFFFFFFFFu;

void LLPipeline::updateGeom(F32 max_dtime)
{
    updateGeom(max_dtime, false);
}

void LLPipeline::updateGeom(F32 max_dtime, bool nativeSkyQueue)
{
    LLTimer update_timer;
    LL_RECORD_BLOCK_TIME(FTM_GEO_UPDATE);
    if (gCubeSnapshot)
    {
        return;
    }

    assertInitialized();
    const ScopedFiredodoOwnerMemoPass ownerMemoScope;
    const auto* skyWithoutLegacyGeometry = nativeSkyQueue
        ? firedodoSkyWithoutLegacyGeometry(*LLViewerCamera::getInstance(), nativeSkyQueue, false)
        : nullptr;
    if (firedodoIsNativeD3D12FullCutoverActive())
    {
        sFiredodoLastUpdateGeomMeshNotifyFrame = gFrameCount;
    }
    if (firedodoIsNativeD3D12FullCutoverActive())
    {
        gMeshRepo.notifyLoadedMeshes();
    }
    LLVOVolume::preUpdateGeom();

    if (!sUrgentSelfBuildQ.empty())
    {
        std::vector<LLPointer<LLDrawable>> pendingSelf;
        pendingSelf.swap(sUrgentSelfBuildQ);
        for (LLPointer<LLDrawable>& drawablep : pendingSelf)
        {
            if (!drawablep || drawablep->isDead() || !drawablep->isState(LLDrawable::IN_REBUILD_Q))
            {
                continue;
            }
            if (drawablep->isUnload())
            {
                drawablep->unload();
                drawablep->clearState(LLDrawable::FOR_UNLOAD);
            }
            if (updateDrawableGeom(drawablep, skyWithoutLegacyGeometry))
            {
                drawablep->clearState(LLDrawable::IN_REBUILD_Q);
            }
            else
            {
                firedodoQueueUrgentSelfBuildDrawable(drawablep);
            }
        }
    }

    // Mesh/LOD arrivals can enqueue thousands of drawables while moving through
    // a detailed region. Keep unfinished work queued instead of draining it all
    // on the render thread. One attempt per frame guarantees forward progress.
    // Snapshot tiles must visit the whole pending queue; incomplete work still
    // gets only one attempt per call so a failed rebuild cannot spin forever.
    const bool time_sliced = !gSnapshot;
    const F32 effective_max_dtime = firedodoIsNativeD3D12FullCutoverActive()
        ? llmax(max_dtime, 0.004f)
        : max_dtime;
    // Round 136: Lazily wake unsuppressed drawables from sDeferredSuppressedBuildQ1 (and scan all
    // immediately on snapshot or Proxy/Impostor->3D near promotion so promotion has zero lag!).
    if (!sRenderingHUDs && !sDeferredSuppressedBuildQ1.empty())
    {
        static std::size_t sDeferredBuildQ1DrainCursor = 0u;
        const bool drainAllNow =
            !time_sliced ||
            gHeadlessClient ||
            !firedodoIsNativeD3D12ZeroGlModeActive() ||
            (gFrameCount - LLVOAvatar::sD3D12NearPromotionFrame <= 8u);
        const std::size_t maxChecks = drainAllNow
            ? sDeferredSuppressedBuildQ1.size()
            : std::min<std::size_t>(sDeferredSuppressedBuildQ1.size(), 128u);
        for (std::size_t inspected = 0u; inspected < maxChecks && !sDeferredSuppressedBuildQ1.empty(); ++inspected)
        {
            if (sDeferredBuildQ1DrainCursor >= sDeferredSuppressedBuildQ1.size())
            {
                sDeferredBuildQ1DrainCursor = 0u;
            }
            const std::size_t i = sDeferredBuildQ1DrainCursor;
            LLDrawable* d = sDeferredSuppressedBuildQ1[i].get();
            bool removeFromDeferred = false;
            bool requeueToBuildQ1 = false;
            if (!d || d->isDead() || !d->isState(LLDrawable::IN_REBUILD_Q))
            {
                removeFromDeferred = true;
            }
            else if (drainAllNow && (!time_sliced || gHeadlessClient || !firedodoIsNativeD3D12ZeroGlModeActive()))
            {
                removeFromDeferred = true;
                requeueToBuildQ1 = true;
            }
            else
            {
                const LLViewerObject* vobj = d->getVObj();
                const LLVOAvatar* av = (vobj && vobj->isAttachment() && !vobj->isHUDAttachment())
                    ? firedodoResolveAttachmentOwningAvatar(vobj)
                    : nullptr;
                if (!av ||
                    (!firedodoIsSettledD3D12SuppressedAvatar(av) &&
                     !firedodoIsDistantCloudGatedThisFrame(av)))
                {
                    removeFromDeferred = true;
                    requeueToBuildQ1 = true;
                }
            }
            if (removeFromDeferred)
            {
                if (requeueToBuildQ1)
                {
                    mBuildQ1.push_back(std::move(sDeferredSuppressedBuildQ1[i]));
                }
                if (i + 1u < sDeferredSuppressedBuildQ1.size())
                {
                    sDeferredSuppressedBuildQ1[i] = std::move(sDeferredSuppressedBuildQ1.back());
                }
                sDeferredSuppressedBuildQ1.pop_back();
            }
            else
            {
                ++sDeferredBuildQ1DrainCursor;
            }
        }
    }
    const std::size_t initial_q_size = mBuildQ1.size();
    std::size_t visited_in_main_pass = 0u;
    firedodo_frame_work::processQueue(mBuildQ1,
        [this, skyWithoutLegacyGeometry, time_sliced, &visited_in_main_pass](const LLPointer<LLDrawable>& queued)
        {
            ++visited_in_main_pass;
            LLPointer<LLDrawable> drawablep = queued;
            if (!drawablep || drawablep->isDead() || !drawablep->isState(LLDrawable::IN_REBUILD_Q)) return true;

            if (drawablep->isUnload())
            {
                drawablep->unload();
                drawablep->clearState(LLDrawable::FOR_UNLOAD);
            }
            if (time_sliced && !gHeadlessClient && !sRenderingHUDs &&
                firedodoIsNativeD3D12ZeroGlModeActive() &&
                !firedodoIsSelfOrSelfAttachmentDrawable(drawablep))
            {
                const LLViewerObject* vobj = drawablep->getVObj();
                if (vobj && vobj->isAttachment() && !vobj->isHUDAttachment())
                {
                    const LLVOAvatar* av = firedodoResolveAttachmentOwningAvatar(vobj);
                    if (firedodoIsSettledD3D12SuppressedAvatar(av) ||
                        firedodoIsDistantCloudGatedThisFrame(av))
                    {
                        sDeferredSuppressedBuildQ1.push_back(std::move(drawablep));
                        return true;
                    }
                }
            }
            if (!updateDrawableGeom(drawablep, skyWithoutLegacyGeometry)) return false;

            drawablep->clearState(LLDrawable::IN_REBUILD_Q);
            return true;
        },
        [&] { return time_sliced && update_timer.getElapsedTimeF32() >= effective_max_dtime; });

    if (!mBuildQ1.empty() && visited_in_main_pass < initial_q_size)
    {
        const bool has_near_promotion = gFrameCount - LLVOAvatar::sD3D12NearPromotionFrame <= 1u;
        const bool zero_gl_q1 = firedodoIsNativeD3D12ZeroGlModeActive();
        F32 urgent_near_att_sec = 0.0f;
        F32 urgent_particle_sec = 0.0f;
        U32 urgent_near_att_done = 0u;
        U32 urgent_particle_done = 0u;
        F32 focus_att_sec = 0.0f;
        U32 focus_att_done = 0u;
        FiredodoFirstBakeFocusSnapshot first_bake_focus;
        if (zero_gl_q1 && !sRenderingHUDs)
        {
            first_bake_focus.refresh();
        }
        std::size_t remaining_unvisited = initial_q_size - visited_in_main_pass;
        U32 scanned_since_timer_check = 0u;
        LLTimer urgent_pass_timer;
        constexpr F32 kMaxUrgentPassSec = 0.0025f;
        LLDrawable::drawable_list_t retained_prefix;
        LLDrawable::drawable_list_t discarded_prefix;
        while (!mBuildQ1.empty() && remaining_unvisited > 0u)
        {
            --remaining_unvisited;
            auto it = mBuildQ1.begin();
            LLPointer<LLDrawable> drawablep = *it;
            if (!drawablep || drawablep->isDead() || !drawablep->isState(LLDrawable::IN_REBUILD_Q))
            {
                discarded_prefix.splice(discarded_prefix.end(), mBuildQ1, it);
                continue;
            }
            const LLViewerObject* vobj = drawablep->getVObj();
            const U32 dtype = drawablep->getRenderType();
            const bool is_particle_drawable =
                (dtype == LLPipeline::RENDER_TYPE_PARTICLES ||
                 dtype == LLPipeline::RENDER_TYPE_HUD_PARTICLES);
            LLSpatialGroup* sg = drawablep->getSpatialGroup();
            const bool is_hud_or_self =
                (vobj && vobj->isHUDAttachment()) ||
                firedodoIsSelfOrSelfAttachmentDrawable(drawablep);
            const bool urgent_particle_drawable =
                is_particle_drawable &&
                (dtype == LLPipeline::RENDER_TYPE_HUD_PARTICLES ||
                 drawablep->isVisible() ||
                 !sg ||
                 (!sg->isDead() && (sg->isVisible() || sg->isRecentlyVisible())));
            const LLVOAvatar* nearby_avatar = has_near_promotion && vobj && vobj->isAttachment()
                ? vobj->getAvatar() : nullptr;
            const bool urgent_near_attachment = nearby_avatar &&
                gFrameCount - nearby_avatar->mD3D12NearPromotionFrame <= 1u;

            bool allow_urgent = is_hud_or_self;
            bool track_near_att = false;
            bool track_particle = false;
            bool track_focus_att = false;
            if (!allow_urgent && first_bake_focus.count &&
                focus_att_done < kFiredodoFirstBakeFocusDrawablesPerFrame &&
                focus_att_sec < kFiredodoFirstBakeFocusExtraSec &&
                vobj && vobj->isAttachment() && !vobj->isHUDAttachment() &&
                first_bake_focus.contains(firedodoResolveAttachmentOwningAvatar(vobj)))
            {
                allow_urgent = true;
                track_focus_att = true;
            }
            if (!allow_urgent)
            {
                if (urgent_near_attachment)
                {
                    if (gHeadlessClient || urgent_near_att_done == 0u || urgent_near_att_sec < 0.0025f)
                    {
                        allow_urgent = true;
                        track_near_att = !gHeadlessClient;
                    }
                }
                else if (urgent_particle_drawable)
                {
                    if (!zero_gl_q1 || gHeadlessClient ||
                        dtype == LLPipeline::RENDER_TYPE_HUD_PARTICLES ||
                        urgent_particle_done == 0u || urgent_particle_sec < 0.0015f)
                    {
                        allow_urgent = true;
                        track_particle = zero_gl_q1 && !gHeadlessClient &&
                            (dtype != LLPipeline::RENDER_TYPE_HUD_PARTICLES);
                    }
                }
            }
            bool rebuilt = false;
            if (allow_urgent)
            {
                if (drawablep->isUnload())
                {
                    drawablep->unload();
                    drawablep->clearState(LLDrawable::FOR_UNLOAD);
                }
                LLTimer urgent_item_timer;
                rebuilt = updateDrawableGeom(drawablep, skyWithoutLegacyGeometry);
                const F32 item_sec = urgent_item_timer.getElapsedTimeF32().value();
                if (track_focus_att)
                {
                    focus_att_sec += item_sec;
                    ++focus_att_done;
                }
                else if (track_near_att)
                {
                    urgent_near_att_sec += item_sec;
                    ++urgent_near_att_done;
                }
                else if (track_particle)
                {
                    urgent_particle_sec += item_sec;
                    ++urgent_particle_done;
                }
            }
            if (rebuilt)
            {
                drawablep->clearState(LLDrawable::IN_REBUILD_Q);
                discarded_prefix.splice(discarded_prefix.end(), mBuildQ1, it);
            }
            else
            {
                retained_prefix.splice(retained_prefix.end(), mBuildQ1, it);
            }
            if (time_sliced && !gHeadlessClient &&
                (rebuilt || (++scanned_since_timer_check >= 64u)))
            {
                scanned_since_timer_check = 0u;
                if (urgent_pass_timer.getElapsedTimeF32().value() >= kMaxUrgentPassSec)
                {
                    break;
                }
            }
        }
        if (!retained_prefix.empty())
        {
            mBuildQ1.splice(mBuildQ1.begin(), retained_prefix);
        }
        sFiredodoFirstBakeFocusStats.drawablesGranted += focus_att_done;
    }
    updateMovedList(mMovedBridge);
}

void LLPipeline::markVisible(LLDrawable *drawablep, LLCamera& camera)
{
    if (sWorldCullVisits && (sWorldCullVisits->snapshotTile || profileWorldCullRequested()))
    {
        ++sWorldCullVisits->legacyDrawVisits;
    }
    markVisibleInResult(drawablep, camera, sCull, false);
}

void LLPipeline::markVisible(LLDrawable* drawablep, LLCamera& camera, LLCullResult& result)
{
    if (sWorldCullVisits && (sWorldCullVisits->snapshotTile || profileWorldCullRequested()))
    {
        ++sWorldCullVisits->explicitDrawVisits;
    }
    markVisibleInResult(drawablep, camera, &result, true);
}

void LLPipeline::markVisibleInResult(LLDrawable* drawablep, LLCamera& camera, LLCullResult* result, bool explicitResult)
{
    if(drawablep && !drawablep->isDead())
    {
        if (drawablep->isSpatialBridge())
        {
            auto* bridge = static_cast<LLSpatialBridge*>(drawablep);
            const LLDrawable* root = bridge->mDrawable;
            llassert(root); // trying to catch a bad assumption

            if (root && //  // this test may not be needed, see above
                    root->getVObj()->isAttachment())
            {
                LLVOAvatar* av = firedodoResolveAttachmentOwningAvatar(root->getVObj());
                LLDrawable* rootparent = root->getParent();
                if (!av && rootparent) // this IS sometimes NULL
                {
                    LLViewerObject *vobj = rootparent->getVObj();
                    llassert(vobj); // trying to catch a bad assumption
                    if (vobj) // this test may not be needed, see above
                    {
                        av = vobj->asAvatar();
                        if (!av)
                        {
                            av = vobj->getAvatar();
                        }
                    }
                }
                if (av)
                {
                    {
                        const bool zeroGl = firedodoIsNativeD3D12ZeroGlModeActive();
                        const bool isSelfAv = av->isSelf();
                        if (zeroGl && !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot &&
                            firedodoIsDistantCloudGatedThisFrame(av))
                        {
                            return;
                        }
                        const bool d3d12Suppressed3D =
                            zeroGl && !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot &&
                            firedodoIsSettledD3D12SuppressedAvatar(av);
                        const bool impostorSuppressed =
                            !sImpostorRender && ((!zeroGl && av->isImpostor()) || d3d12Suppressed3D);
                        const bool naturalSuppressed = !isSelfAv &&
                            (zeroGl
                                ? (d3d12Suppressed3D ||
                                   impostorSuppressed ||
                                   firedodoIsAvatarVisualMutedOrComplex(av))
                                : impostorSuppressed);
                        if (naturalSuppressed //ignore impostor flag during impostor pass
                             //|| av->isInMuteList() // <FS:Ansariel> Partially undo MAINT-5700: Draw imposter for muted avatars
                             || (!isSelfAv && !zeroGl && LLVOAvatar::AOA_JELLYDOLL == av->getOverallAppearance() && !av->needsImpostorUpdate()))
                        {
                            if (impostorSuppressed)
                            {
                                if (auto* nativeBridge = FiredodoRenderBridge::getExistingInstance())
                                {
                                    nativeBridge->observeNativeImpostorWorldAttachmentCull(av->getID(), av,
                                        root->getVObj(), drawablep, true);
                                }
                            }
                            return;
                        }
                    }
                }
            }
            result->pushBridge(bridge);
            if (explicitResult)
            {
                bridge->setVisible(camera, *result);
            }
            else
            {
                drawablep->setVisible(camera);
            }
        }
        else
        {
            if (!drawablep->isAvatar() &&
                drawablep->isState(LLDrawable::RIGGED) &&
                firedodoIsNativeD3D12ZeroGlModeActive() &&
                !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot)
            {
                LLViewerObject* vobj = drawablep->getVObj();
                if (LLVOAvatar* av = firedodoResolveAttachmentOwningAvatar(vobj))
                {
                    if (firedodoIsSettledD3D12SuppressedAvatar(av) ||
                        firedodoIsDistantCloudGatedThisFrame(av))
                    {
                        return;
                    }
                }
            }
            result->pushDrawable(drawablep);
            drawablep->setVisible(camera);
        }
    }
}

void LLPipeline::markMoved(LLDrawable *drawablep, bool damped_motion)
{
    if (!drawablep)
    {
        //LL_ERRS() << "Sending null drawable to moved list!" << LL_ENDL;
        return;
    }

    if (drawablep->isDead())
    {
        LL_WARNS() << "Marking NULL or dead drawable moved!" << LL_ENDL;
        return;
    }

    if (drawablep->getParent())
    {
        //ensure that parent drawables are moved first
        markMoved(drawablep->getParent(), damped_motion);
    }

    assertInitialized();

    if (!drawablep->isState(LLDrawable::ON_MOVE_LIST))
    {
        if (drawablep->isSpatialBridge())
        {
            mMovedBridge.push_back(drawablep);
        }
        else
        {
            mMovedList.push_back(drawablep);
        }
        drawablep->setState(LLDrawable::ON_MOVE_LIST);
    }
    if (! damped_motion)
    {
        drawablep->setState(LLDrawable::MOVE_UNDAMPED); // UNDAMPED trumps DAMPED
    }
    else if (drawablep->isState(LLDrawable::MOVE_UNDAMPED))
    {
        drawablep->clearState(LLDrawable::MOVE_UNDAMPED);
    }
}

void LLPipeline::markShift(LLDrawable *drawablep)
{
    if (!drawablep || drawablep->isDead() || !drawablep->getVObj())
    {
        return;
    }

    assertInitialized();

    if (!drawablep->isState(LLDrawable::ON_SHIFT_LIST))
    {
        drawablep->getVObj()->setChanged(LLXform::SHIFTED | LLXform::SILHOUETTE);
        if (drawablep->getParent())
        {
            markShift(drawablep->getParent());
        }
        mShiftList.push_back(drawablep);
        drawablep->setState(LLDrawable::ON_SHIFT_LIST);
    }
}

void LLPipeline::shiftObjects(const LLVector3 &offset)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    assertInitialized();

#if !LL_WINDOWS
    if (!firedodoIsNativeD3D12FullCutoverActive())
    {
        glClear(GL_DEPTH_BUFFER_BIT);
    }
#endif
    gDepthDirty = true;

    LLVector4a offseta;
    offseta.load3(offset.mV);

    for (LLDrawable::drawable_vector_t::iterator iter = mShiftList.begin();
            iter != mShiftList.end(); iter++)
    {
        LLDrawable *drawablep = *iter;
        if (drawablep->isDead() || !drawablep->getVObj())
        {
            continue;
        }
        drawablep->shiftPos(offseta);
        drawablep->clearState(LLDrawable::ON_SHIFT_LIST);
    }
    mShiftList.resize(0);

    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;
        for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
        {
            LLSpatialPartition* part = region->getSpatialPartition(i);
            if (part)
            {
                part->shift(offseta);
            }
        }
    }

    mReflectionMapManager.shift(offseta);

    LLHUDText::shiftAll(offset);
    LLHUDNameTag::shiftAll(offset);

    display_update_camera();
}

void LLPipeline::markTextured(LLDrawable *drawablep)
{
    if (drawablep && !drawablep->isDead() && assertInitialized())
    {
        mRetexturedList.insert(drawablep);
    }
}

void LLPipeline::markGLRebuild(LLGLUpdate* glu)
{
    if (glu && !glu->mInQ)
    {
        LLGLUpdate::sGLQ.push_back(glu);
        glu->mInQ = true;
    }
}

void LLPipeline::markPartitionMove(LLDrawable* drawable)
{
    if (!drawable->isState(LLDrawable::PARTITION_MOVE) &&
        !drawable->getPositionGroup().equals3(LLVector4a::getZero()))
    {
        drawable->setState(LLDrawable::PARTITION_MOVE);
        mPartitionQ.push_back(drawable);
    }
}

void LLPipeline::processPartitionQ()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;

    // <FS:ND> A vector is much better suited for the use case of mPartitionQ
    // for (LLDrawable::drawable_list_t::iterator iter = mPartitionQ.begin(); iter != mPartitionQ.end(); ++iter)
    for (LLDrawable::drawable_vector_t::iterator iter = mPartitionQ.begin(); iter != mPartitionQ.end(); ++iter)
    // </FS:ND>
    {
        LLDrawable* drawable = *iter;
        if (!drawable->isDead())
        {
            drawable->updateBinRadius();
            drawable->movePartition();
        }
        drawable->clearState(LLDrawable::PARTITION_MOVE);
    }

    mPartitionQ.clear();
}

void LLPipeline::markMeshDirty(LLSpatialGroup* group)
{
    mMeshDirtyGroup.push_back(group);
}

extern void firedodoInvalidateRetainedSpatialGroup(const LLSpatialGroup* group) noexcept;

void LLPipeline::markRebuild(LLSpatialGroup* group)
{
    if (group && !group->isDead() && group->getSpatialPartition())
    {
        firedodoInvalidateRetainedSpatialGroup(group);
        if (!group->hasState(LLSpatialGroup::IN_BUILD_Q1))
        {
            llassert_always(!mGroupQ1Locked);

            mGroupQ1.push_back(group);
            group->setState(LLSpatialGroup::IN_BUILD_Q1);
        }
    }
}

void LLPipeline::markRebuild(LLDrawable *drawablep, LLDrawable::EDrawableFlags flag)
{
    if (drawablep && !drawablep->isDead() && assertInitialized())
    {
        if (LLSpatialGroup* sg = drawablep->getSpatialGroup())
        {
            firedodoInvalidateRetainedSpatialGroup(sg);
        }
        if (!drawablep->isState(LLDrawable::IN_REBUILD_Q))
        {
            mBuildQ1.push_back(drawablep);
            drawablep->setState(LLDrawable::IN_REBUILD_Q); // mark drawable as being in priority queue
        }
        if (firedodoIsSelfOrSelfAttachmentDrawable(drawablep))
        {
            firedodoQueueUrgentSelfBuildDrawable(drawablep);
        }

        // <FS:Ansariel> FIRE-16485: Crash when calling texture refresh on an object that has a blacklisted copy
        //if (flag & (LLDrawable::REBUILD_VOLUME | LLDrawable::REBUILD_POSITION))
        if ((flag & (LLDrawable::REBUILD_VOLUME | LLDrawable::REBUILD_POSITION)) && drawablep->getVObj().notNull())
        // </FS:Ansariel>
        {
            drawablep->getVObj()->setChanged(LLXform::SILHOUETTE);
        }
        drawablep->setState(flag);
    }
}

namespace
{
    std::atomic<std::uint32_t> sP23CleanStateSortRebuildMeshCalls{0u};
    std::atomic<std::uint32_t> sP23StationaryNonAvatarUpdateLodCalls{0u};
    std::atomic<std::uint32_t> sP23LodChangeUpdateLodCalls{0u};
}

void firedodoNoteP23UpdateLodCall(bool stationaryUnchangedGroup) noexcept
{
    if (stationaryUnchangedGroup)
    {
        sP23StationaryNonAvatarUpdateLodCalls.fetch_add(1u, std::memory_order_relaxed);
    }
    else
    {
        sP23LodChangeUpdateLodCalls.fetch_add(1u, std::memory_order_relaxed);
    }
}

void firedodoQueryP23PipelineSortCounters(
    std::uint32_t& outCleanRebuildMeshCalls,
    std::uint32_t& outStationaryUpdateLodCalls,
    std::uint32_t& outLodChangeUpdateLodCalls) noexcept
{
    outCleanRebuildMeshCalls = sP23CleanStateSortRebuildMeshCalls.load(std::memory_order_relaxed);
    outStationaryUpdateLodCalls = sP23StationaryNonAvatarUpdateLodCalls.load(std::memory_order_relaxed);
    outLodChangeUpdateLodCalls = sP23LodChangeUpdateLodCalls.load(std::memory_order_relaxed);
}

#if LL_WINDOWS
bool firedodoShouldSamplePeriodicPerfPhases() noexcept;
void firedodoNoteStateSortPhaseStats(
    double tot,
    double drwG,
    double brg,
    double visG,
    double visD,
    double pQ,
    double pDG,
    double pPrio,
    double pMap,
    double pMsh) noexcept;
#endif

namespace
{
thread_local FiredodoPostSortCullResultProof* sPostSortCullResultProof = nullptr;
#if LL_WINDOWS
struct PeriodicStateSortSample
{
    bool active = false;
    double pQ = 0.0;
    double pDG = 0.0;
    double pPrio = 0.0;
    double pMap = 0.0;
    double pMsh = 0.0;
};
thread_local PeriodicStateSortSample sPeriodicStateSortSample{};
#endif
}

FiredodoPostSortCullResultProof* firedodoExchangePostSortCullResultProofForTest(
    FiredodoPostSortCullResultProof* proof) noexcept
{
    return std::exchange(sPostSortCullResultProof, proof);
}

void LLPipeline::stateSort(LLCamera& camera, LLCullResult &result, FiredodoHudGltfInputs* hudGltfInputs)
{
    stateSort(camera, result, hudGltfInputs, nullptr, nullptr);
}

void LLPipeline::stateSort(LLCamera& camera, LLCullResult& result, FiredodoHudGltfInputs* hudGltfInputs,
                           const FiredodoSnapshotCullTile* snapshot)
{
    stateSort(camera, result, hudGltfInputs, snapshot, nullptr);
}

void LLPipeline::stateSort(LLCamera& camera, LLCullResult& result, FiredodoHudGltfInputs* hudGltfInputs,
                           const FiredodoSnapshotCullTile* snapshot, FiredodoMorphFullbrightPreviewInputs* morphInputs)
{
    stateSort(camera, result, hudGltfInputs, snapshot, morphInputs, nullptr);
}

void LLPipeline::stateSort(LLCamera& camera, LLCullResult& result, FiredodoHudGltfInputs* hudGltfInputs,
                           const FiredodoSnapshotCullTile* snapshot, FiredodoMorphFullbrightPreviewInputs* morphInputs,
                           FiredodoSkyCullRow* skyCullRow)
{
    stateSort(camera, result, hudGltfInputs, snapshot, morphInputs, skyCullRow, false);
}

void LLPipeline::stateSort(LLCamera& camera, LLCullResult& result, FiredodoHudGltfInputs* hudGltfInputs,
                           const FiredodoSnapshotCullTile* snapshot, FiredodoMorphFullbrightPreviewInputs* morphInputs,
                           FiredodoSkyCullRow* skyCullRow, bool nativeSkyQueue)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LL_PROFILE_GPU_ZONE("stateSort");
    const ScopedFiredodoOwnerMemoPass ownerMemoScope;

    using StateSortClock = std::chrono::steady_clock;
    using StateSortMs = std::chrono::duration<F64, std::milli>;
    static const bool profileStep2aInputs = [] {
        const char* value = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A_INPUTS");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyDrawableRoute = profileStep2aInputs && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_DRAWABLE_ROUTE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyBridgeResult = profileStep2aInputs && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_BRIDGE_RESULT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyVisibleGroupRoute = profileStep2aInputs && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_VISIBLE_GROUP_ROUTE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool profileLateBridgeRequested = profileStep2aInputs && [] {
        const char* value = std::getenv("FIREDODO_D3D12_PROFILE_LATE_BRIDGE_RESULT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyLateBridgeResult = profileLateBridgeRequested && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_LATE_BRIDGE_RESULT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const auto isMainWorldCamera = [] {
        return !sShadowRender && !sReflectionRender && !sImpostorRender && !sRenderingHUDs &&
            !gSnapshot && !gCubeSnapshot && LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
            firedodo_directional_shadow_capture::activeFrame == nullptr;
    };
    const bool profileWorldInputs = profileStep2aInputs && isMainWorldCamera() &&
        firedodoIsNativeD3D12FullCutoverActive();
    static thread_local U64 lastProfiledFrame = std::numeric_limits<U64>::max();
    const U32 profileFrame = profileWorldInputs ? LLFrameTimer::getFrameCount() : 0u;
    const bool profileInputs = profileWorldInputs && profileFrame != lastProfiledFrame;
    const auto profileNow = [profileInputs] {
        return profileInputs ? StateSortClock::now() : StateSortClock::time_point{};
    };
    const auto countInputs = [](auto begin, auto end) -> size_t {
        return begin == end ? 0u : static_cast<size_t>(end - begin);
    };
    const auto sortBegin = profileNow();

    if (!gCubeSnapshot && !gSnapshot && !sRenderingHUDs && !sShadowRender &&
        LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        firedodo_directional_shadow_capture::activeFrame == nullptr)
    {
        sP23CleanStateSortRebuildMeshCalls.store(0u, std::memory_order_relaxed);
        sP23StationaryNonAvatarUpdateLodCalls.store(0u, std::memory_order_relaxed);
        sP23LodChangeUpdateLodCalls.store(0u, std::memory_order_relaxed);
    }

    const bool nativeCutover = firedodoIsNativeD3D12FullCutoverActive();
    if (nativeCutover)
    {
        LLPipeline::sUseOcclusion = 0;
    }

    const bool skip_legacy_pool_sort =
        firedodoIsNativeD3D12ZeroGlModeActive() && !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot;

    if (!skip_legacy_pool_sort &&
        hasAnyRenderType(LLPipeline::RENDER_TYPE_AVATAR,
                      LLPipeline::RENDER_TYPE_CONTROL_AV,
                      LLPipeline::RENDER_TYPE_TERRAIN,
                      LLPipeline::RENDER_TYPE_TREE,
                      LLPipeline::RENDER_TYPE_SKY,
                      LLPipeline::RENDER_TYPE_VOIDWATER,
                      LLPipeline::RENDER_TYPE_WATER,
                      LLPipeline::END_RENDER_TYPES))
    {
        //clear faces from face pools
        gPipeline.resetDrawOrders();
    }

    //LLVertexBuffer::unbind();

    grabReferences(result);
    const bool ordinaryWorldSortInput = &camera == LLViewerCamera::getInstance() && firedodoCanUseFinalWorldGroups();
    auto* const sortInputProof = ordinaryWorldSortInput ? sPostSortCullResultProof : nullptr;
    const bool snapshotSort = isCurrentSnapshotCullTile(camera, snapshot);
    auto* const snapshotProof = snapshotSort ? snapshot->stateSortProof : nullptr;
    const bool useExplicitSnapshotSort = snapshotSort && !(snapshotProof && snapshot->forceLegacyStateSort);
    const bool useExplicitSortInput = useExplicitSnapshotSort ||
        (ordinaryWorldSortInput && !(sortInputProof && sortInputProof->forceLegacyStateSortInput));
    // The isolated proof can expose an independent, live ambient result during these reads.
    struct RestoreAmbientSortInput
    {
        LLCullResult* original = nullptr;
        void restore()
        {
            if (original)
            {
                sCull = original;
                original = nullptr;
            }
        }
        ~RestoreAmbientSortInput() { restore(); }
    } ambientScope;
    const bool ambientRebound = sortInputProof && sortInputProof->ambientStateSortInput &&
        sortInputProof->ambientStateSortInput != &result;
    if (ambientRebound)
    {
        ambientScope.original = sCull;
        sCull = sortInputProof->ambientStateSortInput;
    }
    LLCullResult* const explicitSortInput = &result;
    // The compatibility reference follows the ambient pointer if a callback rebinds it.
    LLCullResult* const& sortInput = useExplicitSortInput ? explicitSortInput : sCull;
    if (sortInputProof)
    {
        sortInputProof->stateSortInput = {LLFrameTimer::getFrameCount(),
                                        useExplicitSortInput ? 1u : 0u, useExplicitSortInput ? 0u : 1u, ambientRebound};
    }

    if (snapshotProof)
    {
        *snapshotProof = {};
        snapshotProof->viewerFrame = snapshot->viewerFrame;
        snapshotProof->capture = snapshot->capture;
        snapshotProof->explicitReads = useExplicitSortInput ? 1u : 0u;
        snapshotProof->legacyReads = useExplicitSortInput ? 0u : 1u;
        snapshotProof->watchedBeforeSort = countSnapshotCullGroup(*sortInput, snapshot->watchedNestedGroup);
    }

    const auto drawableGroupsBegin = profileNow();
    const size_t drawableGroupEntries = profileInputs
        ? countInputs(sortInput->beginDrawableGroups(), sortInput->endDrawableGroups()) : 0u;
#if LL_WINDOWS
    const bool mainWorldStateSort = nativeCutover && skip_legacy_pool_sort && isMainWorldCamera();
    const bool periodicSampleStateSort = mainWorldStateSort && firedodoShouldSamplePeriodicPerfPhases();
    sPeriodicStateSortSample = {};
    sPeriodicStateSortSample.active = periodicSampleStateSort;
    const auto ssPeriodicStart = periodicSampleStateSort ? StateSortClock::now() : StateSortClock::time_point{};
    const auto ssPeriodicDrwG0 = ssPeriodicStart;
#else
    constexpr bool mainWorldStateSort = false;
    constexpr bool periodicSampleStateSort = false;
#endif
    const bool useExplicitBridgeResult = useExplicitSnapshotSort || (mainWorldStateSort && !testLegacyBridgeResult);
    const bool profileBridgeInputs = profileInputs && mainWorldStateSort;
    WorldCullVisits bridgeVisits;
    bridgeVisits.snapshotTile = snapshotProof != nullptr;
    const auto bridgePrefix = profileBridgeInputs ? worldBridgeResultPrefix(result) : WorldBridgeResultPrefix{};
    {
        const ScopedWorldCullVisits scopedVisits(profileBridgeInputs || snapshotProof ? &bridgeVisits : nullptr);
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("checkOcclusionAndRebuildMesh");
    for (LLCullResult::sg_iterator iter = sortInput->beginDrawableGroups(); iter != sortInput->endDrawableGroups(); ++iter)
    {
        LLSpatialGroup* group = *iter;
        if (group->isDead())
        {
            continue;
        }
        const bool watched = sortInputProof && group == sortInputProof->watchedStateSortGroup;
        if (watched) ++sortInputProof->stateSortInput.groupVisits;
        if (sUseOcclusion > 1)
        {
            group->checkOcclusion();
        }
        if (sUseOcclusion > 1 && group->isOcclusionState(LLSpatialGroup::OCCLUDED))
        {
            if (useExplicitBridgeResult)
            {
                markOccluder(group, result);
            }
            else
            {
                markOccluder(group);
            }
        }
        else
        {
            group->setVisible();
            if (watched) ++sortInputProof->stateSortInput.groupStamps;
            for (LLSpatialGroup::element_iter i = group->getDataBegin(); i != group->getDataEnd(); ++i)
            {
                LLDrawable* drawablep = (LLDrawable*)(*i)->getDrawable();
                if (useExplicitBridgeResult)
                {
                    markVisible(drawablep, camera, result);
                }
                else
                {
                    markVisible(drawablep, camera);
                }
            }

            //rebuild mesh as soon as we know it's visible
            if (firedodo_directional_shadow_capture::activeFrame == nullptr)
            {
                if (firedodoIsNativeD3D12FullCutoverActive() && !gCubeSnapshot && !gSnapshot && !sRenderingHUDs && !sShadowRender &&
                    !group->isHUDGroup())
                {
                    if (group->hasState(LLSpatialGroup::MESH_DIRTY) && !group->hasState(LLSpatialGroup::GEOM_DIRTY))
                    {
                        if (!firedodoIsSuppressedImpostorBridgeGroup(group) &&
                            (firedodoIsSelfAvatarSpatialGroup(group) ||
                             (getD3D12RemainingRebuildBudgetSec() > 0.0f &&
                              getD3D12SpentRebuildTimeSec() < 0.0010f) ||
                             getD3D12SpentRebuildTimeSec() <= 0.0f))
                        {
                            LLTimer state_sort_mesh_timer;
                            group->rebuildMesh();
                            ++sD3D12PriorityGroupsRebuiltThisFrame;
                            addD3D12SpentRebuildTimeSec(state_sort_mesh_timer.getElapsedTimeF32().value());
                        }
                        else
                        {
                            markMeshDirty(group);
                        }
                    }
                }
                else
                {
                    if (!group->hasState(LLSpatialGroup::MESH_DIRTY))
                    {
                        sP23CleanStateSortRebuildMeshCalls.fetch_add(1u, std::memory_order_relaxed);
                    }
                    group->rebuildMesh();
                }
            }
        }
    }
    }

    if (snapshotProof)
    {
        snapshotProof->explicitEarlyDraws = bridgeVisits.explicitDrawVisits;
        snapshotProof->legacyEarlyDraws = bridgeVisits.legacyDrawVisits;
        snapshotProof->explicitEarlyGroups = bridgeVisits.explicitVisits;
        snapshotProof->legacyEarlyGroups = bridgeVisits.legacyVisits;
        snapshotProof->watchedAfterEarly = countSnapshotCullGroup(*sortInput, snapshot->watchedNestedGroup);
    }

    const auto bridgeCaptureBegin = profileBridgeInputs ? profileNow() : StateSortClock::time_point{};
    const auto bridgeSample = profileBridgeInputs
        ? captureWorldBridgeResult(result, profileFrame, bridgeVisits, bridgePrefix) : WorldBridgeResultSample{};
    const auto visibleBridgesBegin = profileNow();
#if LL_WINDOWS
    const auto ssPeriodicDrwG1 = periodicSampleStateSort ? StateSortClock::now() : StateSortClock::time_point{};
#endif
    const auto drawableGroupsEnd = profileBridgeInputs ? bridgeCaptureBegin : visibleBridgesBegin;
    const size_t visibleBridgeEntries = profileInputs
        ? countInputs(sortInput->beginVisibleBridge(), sortInput->endVisibleBridge()) : 0u;
    if (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && !gCubeSnapshot)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("WorldCamera");
        LLSpatialGroup* last_group = NULL;
        bool fov_changed = LLViewerCamera::getInstance()->isDefaultFOVChanged();
        const bool zeroGlBridgeBudget =
            firedodoIsNativeD3D12ZeroGlModeActive() && !sImpostorRender && !sRenderingHUDs && !fov_changed;
        LLTimer bridge_sort_timer;
        U32 bridge_updates_checked = 0u;
        bool bridge_budget_exceeded = false;
        for (LLCullResult::bridge_iterator i = sortInput->beginVisibleBridge(); i != sortInput->endVisibleBridge(); ++i)
        {
            LLCullResult::bridge_iterator cur_iter = i;
            LLSpatialBridge* bridge = *cur_iter;
            LLSpatialGroup* group = bridge->getSpatialGroup();

            if (last_group == NULL)
            {
                last_group = group;
            }

            if (!bridge->isDead() && group && (!sUseOcclusion || !group->isOcclusionState(LLSpatialGroup::OCCLUDED)))
            {
                if (zeroGlBridgeBudget &&
                    (firedodoIsSuppressedImpostorBridge(bridge) || firedodoIsSuppressedImpostorBridgeGroup(group)))
                {
                    // Suppressed impostor avatar bridges are rendered via 2D impostor billboards, not 3D bridge draw maps.
                }
                else if (zeroGlBridgeBudget && bridge_budget_exceeded)
                {
                    if (firedodoIsSelfOrSelfAttachmentDrawable(bridge))
                    {
                        stateSort(bridge, camera, fov_changed);
                    }
                }
                else
                {
                    stateSort(bridge, camera, fov_changed);
                    if (zeroGlBridgeBudget && ((++bridge_updates_checked & 3u) == 0u) &&
                        bridge_sort_timer.getElapsedTimeF32().value() >= 0.0012f)
                    {
                        bridge_budget_exceeded = true;
                    }
                }
            }

            if (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
                !bridge_budget_exceeded &&
                last_group != group && last_group->changeLOD())
            {
                last_group->mLastUpdateDistance = last_group->mDistance;
            }

            last_group = group;
        }

        if (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
            !bridge_budget_exceeded &&
            last_group && last_group->changeLOD())
        {
            last_group->mLastUpdateDistance = last_group->mDistance;
        }
    }
    const auto visibleGroupsBegin = profileNow();
#if LL_WINDOWS
    const auto ssPeriodicBrg1 = periodicSampleStateSort ? StateSortClock::now() : StateSortClock::time_point{};
#endif
    const bool useNativeVisibleGroupRoute = mainWorldStateSort && !testLegacyVisibleGroupRoute;
    const bool useExplicitLateBridgeResult = useNativeVisibleGroupRoute && !testLegacyLateBridgeResult;
    const bool profileGroupRoute = profileInputs && mainWorldStateSort;
    auto& visibleGroupResult = (useExplicitSnapshotSort || useNativeVisibleGroupRoute) ? result : *sCull;
    const size_t visibleGroupEntries = profileInputs
        ? countInputs(visibleGroupResult.beginVisibleGroups(), visibleGroupResult.endVisibleGroups()) : 0u;
    const auto prepareWorldDrawable = [&](LLDrawable* drawablep, LLCullResult* bridgeResult = nullptr) {
        if (!prepareDrawableForStateSort(drawablep, camera, bridgeResult))
        {
            return false;
        }
        mNumVisibleFaces += drawablep->getNumFaces();
        return true;
    };
    VisibleGroupLodRouteSample groupLodRoute;
    const S32 visibleFacesBeforeGroups = profileGroupRoute ? mNumVisibleFaces : 0;
    const bool profileGroupRouteProbe = profileGroupRoute && sVisibleGroupLodProbe.drawable;
    if (profileGroupRouteProbe)
    {
        sVisibleGroupLodProbe = {sVisibleGroupLodProbe.drawable, profileFrame, 0u, 0u, true};
    }
    const auto* watchedLateBridge = profileGroupRoute && profileLateBridgeRequested
        ? sLateBridgeResultProbe.bridge : nullptr;
    const auto* watchedLatePartition = static_cast<const LLSpatialPartition*>(watchedLateBridge);
    if (watchedLateBridge)
    {
        sLateBridgeResultProbe.sample = {};
        sLateBridgeResultProbe.sample.viewerFrame = profileFrame;
        sLateBridgeResultProbe.sample.orderedNestedGroupDigest = kWorldCullDigestOffset;
        sLateBridgeResultProbe.sampled = true;
    }
    const auto prepareGroupChild = [&](LLDrawable* drawablep) {
        // A newly created bridge can still be in the region volume partition before relocation.
        const bool bridgeChild = drawablep && drawablep->isSpatialBridge();
        const bool native = useExplicitSnapshotSort ||
            (bridgeChild ? useExplicitLateBridgeResult : useNativeVisibleGroupRoute);
        const auto prepareChild = [&] {
            if (native)
            {
                return prepareWorldDrawable(drawablep, bridgeChild ? &visibleGroupResult : nullptr);
            }
            return stateSortLegacyDrawable(drawablep, camera);
        };
        bool accepted = false;
        if (watchedLateBridge && drawablep == watchedLateBridge)
        {
            auto& probe = sLateBridgeResultProbe.sample;
            const auto prefix = worldBridgeResultPrefix(visibleGroupResult);
            const auto bridgeEnd = visibleGroupResult.endVisibleBridge();
            probe.listedBeforeLatePublication |= std::find(visibleGroupResult.beginVisibleBridge(), bridgeEnd,
                                                          watchedLateBridge) != bridgeEnd;
            WorldCullVisits lateVisits;
            {
                const ScopedWorldCullVisits scopedVisits(&lateVisits);
                accepted = prepareChild();
            }
            ++(native ? probe.explicitCalls : probe.legacyCalls);
            probe.explicitNestedVisits += static_cast<U32>(lateVisits.explicitVisits);
            probe.legacyNestedVisits += static_cast<U32>(lateVisits.legacyVisits);

            const auto drawableEnd = visibleGroupResult.endDrawableGroups();
            const auto visibleEnd = visibleGroupResult.endVisibleGroups();
            probe.drawableGroupsAppended += static_cast<U32>(appendWorldCullGroups(probe.orderedNestedGroupDigest, 1u,
                worldCullSuffix(visibleGroupResult.beginDrawableGroups(), drawableEnd, prefix.drawableGroups), drawableEnd));
            probe.visibleGroupsAppended += static_cast<U32>(appendWorldCullGroups(probe.orderedNestedGroupDigest, 2u,
                worldCullSuffix(visibleGroupResult.beginVisibleGroups(), visibleEnd, prefix.visibleGroups), visibleEnd));
        }
        else
        {
            accepted = prepareChild();
        }
        if (profileGroupRoute)
        {
            if (bridgeChild && !native)
            {
                ++groupLodRoute.bridgeFallbackCalls;
            }
            else if (native)
            {
                ++groupLodRoute.nativeCalls;
            }
            else
            {
                ++groupLodRoute.legacyCalls;
            }

            if (accepted)
            {
                ++groupLodRoute.acceptedDrawables;
                appendWorldCullDrawable(groupLodRoute.orderedAcceptedDigest, drawablep);
            }
            if (profileGroupRouteProbe && drawablep == sVisibleGroupLodProbe.drawable)
            {
                ++(native ? sVisibleGroupLodProbe.nativeCalls : sVisibleGroupLodProbe.legacyCalls);
            }
        }
    };
    WorldCullVisits snapshotLateVisits;
    snapshotLateVisits.snapshotTile = snapshotProof != nullptr;
    {
        const ScopedWorldCullVisits scopedVisits(snapshotProof ? &snapshotLateVisits : nullptr);
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("StateSort: visible groups");
        const bool enableDistantStaticLodThrottle =
            firedodoStateSortBudgetOptEnabled() &&
            mainWorldStateSort &&
            firedodoIsNativeD3D12ZeroGlModeActive() &&
            !gSnapshot && !gCubeSnapshot && !sRenderingHUDs && !sShadowRender &&
            !sReflectionRender && !sImpostorRender &&
            firedodo_directional_shadow_capture::activeFrame == nullptr &&
            !profileGroupRoute && !sortInputProof && !snapshotProof &&
            watchedLateBridge == nullptr && watchedLatePartition == nullptr &&
            sVisibleGroupLodProbe.drawable == nullptr;
        const LLSpatialGroup* stateSortHoverGroup =
            enableDistantStaticLodThrottle ? firedodoGetCurrentHoverSpatialGroup() : nullptr;
        const U32 stateSortFrameNum = static_cast<U32>(LLFrameTimer::getFrameCount());
        constexpr F32 kMaxDistantStaticLodBudgetSec = 0.0006f;
        constexpr size_t kMaxDistantStaticLodGroupsPerFrame = 12u;
        constexpr size_t kMaxLodThrottleElementScansPerFrame = 64u;
        F32 distantStaticLodSpentSec = 0.0f;
        size_t distantStaticLodGroupsRun = 0u;
        size_t lodThrottleElementScans = 0u;
    // A late bridge may append groups to this same list and invalidate its iterators.
    for (size_t groupIndex = 0u;
         groupIndex < countInputs(visibleGroupResult.beginVisibleGroups(), visibleGroupResult.endVisibleGroups());
         ++groupIndex)
    {
        LLSpatialGroup* group = visibleGroupResult.beginVisibleGroups()[groupIndex];
        if (group->isDead())
        {
            continue;
        }
        if (watchedLatePartition && group->getSpatialPartition() == watchedLatePartition)
        {
            ++sLateBridgeResultProbe.sample.visibleGroupsProcessed;
        }
        if (sUseOcclusion > 1)
        {
            group->checkOcclusion();
        }
        if (sUseOcclusion > 1 && group->isOcclusionState(LLSpatialGroup::OCCLUDED))
        {
            if (useExplicitSnapshotSort)
            {
                markOccluder(group, visibleGroupResult);
            }
            else
            {
                markOccluder(group);
            }
        }
        else
        {
            group->setVisible();
            bool runVisibleGroupLod = true;
            bool changeLodChecked = false;
            bool changeLodResult = false;
            bool countedDistantStaticLod = false;
            if (enableDistantStaticLodThrottle && !gCubeSnapshot)
            {
                changeLodChecked = true;
                changeLodResult = group->changeLOD();
                if (!changeLodResult)
                {
                    runVisibleGroupLod = false;
                }
                else
                {
                    const bool lodBudgetRemaining =
                        (distantStaticLodGroupsRun < kMaxDistantStaticLodGroupsPerFrame) &&
                        (distantStaticLodSpentSec < kMaxDistantStaticLodBudgetSec);
                    bool needsElementScan = false;
                    auto throttleIn = firedodoBuildStateSortGroupQuickInput(
                        group, stateSortFrameNum, stateSortHoverGroup, 32.0f, needsElementScan);
                    if (needsElementScan)
                    {
                        if (firedodo_step2a_cache::canSkipStateSortElementWalkForLod(
                                throttleIn, lodBudgetRemaining, 2u, 32.0f))
                        {
                            countedDistantStaticLod =
                                firedodo_step2a_cache::isDistantStaticGroupThrottleableForLod(throttleIn, 32.0f);
                        }
                        else if (lodThrottleElementScans < kMaxLodThrottleElementScansPerFrame &&
                                 firedodo_step2a_cache::shouldScanStateSortLodGroupWindow(
                                     groupIndex,
                                     countInputs(visibleGroupResult.beginVisibleGroups(), visibleGroupResult.endVisibleGroups()),
                                     stateSortFrameNum,
                                     kMaxLodThrottleElementScansPerFrame))
                        {
                            ++lodThrottleElementScans;
                            firedodoScanStateSortGroupUrgentElements(group, throttleIn);
                            if (firedodo_step2a_cache::isDistantStaticGroupThrottleableForLod(throttleIn, 32.0f))
                            {
                                runVisibleGroupLod = firedodo_step2a_cache::shouldRunDistantStaticGroupLodThisFrame(
                                    throttleIn, lodBudgetRemaining, 2u, 32.0f);
                                countedDistantStaticLod = runVisibleGroupLod;
                            }
                        }
                        else
                        {
                            runVisibleGroupLod = false;
                        }
                    }
                }
            }
            if (runVisibleGroupLod)
            {
                LLTimer distantLodOneTimer;
                if (useExplicitSnapshotSort || useNativeVisibleGroupRoute || profileGroupRoute)
                {
                    prepareVisibleGroupDrawables(group, prepareGroupChild, changeLodChecked && changeLodResult);
                }
                else
                {
                    stateSort(group, camera);
                }
                if (countedDistantStaticLod)
                {
                    distantStaticLodSpentSec += distantLodOneTimer.getElapsedTimeF32().value();
                    ++distantStaticLodGroupsRun;
                }
            }

            //rebuild mesh as soon as we know it's visible
            if (firedodo_directional_shadow_capture::activeFrame == nullptr)
            {
                if (firedodoIsNativeD3D12FullCutoverActive() && !gCubeSnapshot && !gSnapshot && !sRenderingHUDs && !sShadowRender &&
                    !group->isHUDGroup())
                {
                    if (group->hasState(LLSpatialGroup::MESH_DIRTY) && !group->hasState(LLSpatialGroup::GEOM_DIRTY))
                    {
                        if (!firedodoIsSuppressedImpostorBridgeGroup(group) &&
                            (firedodoIsSelfAvatarSpatialGroup(group) ||
                             (getD3D12RemainingRebuildBudgetSec() > 0.0f &&
                              getD3D12SpentRebuildTimeSec() < 0.0010f) ||
                             getD3D12SpentRebuildTimeSec() <= 0.0f))
                        {
                            LLTimer state_sort_mesh_timer;
                            group->rebuildMesh();
                            ++sD3D12PriorityGroupsRebuiltThisFrame;
                            addD3D12SpentRebuildTimeSec(state_sort_mesh_timer.getElapsedTimeF32().value());
                        }
                        else
                        {
                            markMeshDirty(group);
                        }
                    }
                }
                else
                {
                    if (!group->hasState(LLSpatialGroup::MESH_DIRTY))
                    {
                        sP23CleanStateSortRebuildMeshCalls.fetch_add(1u, std::memory_order_relaxed);
                    }
                    group->rebuildMesh();
                }
            }
        }
    }}

    const auto visibleDrawablesBegin = profileNow();
#if LL_WINDOWS
    const auto ssPeriodicVisG1 = periodicSampleStateSort ? StateSortClock::now() : StateSortClock::time_point{};
#endif
    if (profileGroupRoute)
    {
        groupLodRoute.visibleFaceDelta = static_cast<S64>(mNumVisibleFaces) - visibleFacesBeforeGroups;
    }
    if (snapshotProof)
    {
        snapshotProof->explicitLateGroups = snapshotLateVisits.explicitVisits;
        snapshotProof->legacyLateGroups = snapshotLateVisits.legacyVisits;
        snapshotProof->watchedAfterLate = countSnapshotCullGroup(visibleGroupResult, snapshot->watchedNestedGroup);
    }
    const size_t visibleDrawableEntries = profileInputs
        ? countInputs(sortInput->beginVisibleList(), sortInput->endVisibleList()) : 0u;
    // Use shared preparation and face accounting on the admitted native routes.
    const auto* const directProof = snapshotProof ? snapshot->directDrawablesForTest : nullptr;
    const bool useSnapshotDrawableRoute = useExplicitSnapshotSort && !(directProof && directProof->forceLegacy);
    const bool useNativeDrawableRoute = useSnapshotDrawableRoute ||
        (skip_legacy_pool_sort && !testLegacyDrawableRoute && isMainWorldCamera());
    const bool observeDirectDrawables = profileInputs || directProof;
    const S32 visibleFacesAtStart = observeDirectDrawables ? mNumVisibleFaces : 0;
    size_t nativeCalls = 0u;
    size_t legacyCalls = 0u;
    size_t acceptedDrawables = 0u;
    U64 orderedAcceptedDigest = kWorldCullDigestOffset;
    if (skyCullRow)
    {
        ++skyCullRow->sortCalls;
        observeSkyCullGeometry(*sortInput, skyCullRow->sortGeometryDigest, skyCullRow->sortGeometryDrawables,
            skyCullRow->sortDrawableGroups, skyCullRow->sortVisibleGroups);
    }
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWABLE("stateSort"); // LL_RECORD_BLOCK_TIME(FTM_STATESORT_DRAWABLE);
        for (LLCullResult::drawable_iterator iter = sortInput->beginVisibleList();
             iter != sortInput->endVisibleList(); ++iter)
        {
            LLDrawable *drawablep = *iter;
            if (skyCullRow)
            {
                const auto role = historicalSkyDrawableRole(drawablep);
                if (role != 0u)
                {
                    skyCullRow->skySortVisits += role == 1u ? 1u : 0u;
                    skyCullRow->windlightSortVisits += role == 2u ? 1u : 0u;
                    skyCullRow->sortOrder = (skyCullRow->sortOrder << 4u) | role;
                }
            }
            if (drawablep->isDead())
            {
                continue;
            }
            const bool watched = sortInputProof && drawablep == sortInputProof->watchedDrawable;
            if (watched) ++sortInputProof->stateSortInput.drawableVisits;
            bool accepted = false;
            if (useNativeDrawableRoute)
            {
                accepted = prepareWorldDrawable(drawablep);
            }
            else
            {
                accepted = stateSortLegacyDrawable(drawablep, camera);
            }
            if (watched && accepted) ++sortInputProof->stateSortInput.drawableAccepted;
            if (observeDirectDrawables)
            {
                if (directProof && drawablep == directProof->drawable)
                {
                    ++snapshotProof->directDrawables.watchedVisits;
                    snapshotProof->directDrawables.watchedAccepted += accepted ? 1u : 0u;
                }
                if (useNativeDrawableRoute)
                {
                    ++nativeCalls;
                }
                else
                {
                    ++legacyCalls;
                }
                if (accepted)
                {
                    ++acceptedDrawables;
                    appendWorldCullDrawable(orderedAcceptedDigest, drawablep);
                }
            }
        }
    }

    const auto drawableGroupLodBegin = profileNow();
    const auto* const watchedLodGroup = sortInputProof ? sortInputProof->watchedStateSortGroup : nullptr;
    if (watchedLodGroup && !watchedLodGroup->hasState(LLViewerOctreeGroup::DEAD))
    {
        sortInputProof->stateSortInput.watchedLodBefore = watchedLodGroup->mLastUpdateDistance;
    }
    const S64 visibleFaceDelta = observeDirectDrawables ? static_cast<S64>(mNumVisibleFaces) - visibleFacesAtStart : 0;
    if (directProof)
    {
        auto& direct = snapshotProof->directDrawables;
        direct.nativeCalls = nativeCalls;
        direct.legacyCalls = legacyCalls;
        direct.acceptedDrawables = acceptedDrawables;
        direct.visibleFaceDelta = visibleFaceDelta;
        direct.orderedDigest = orderedAcceptedDigest;
    }
    if (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && !gCubeSnapshot)
    {
        for (LLCullResult::sg_iterator iter = sortInput->beginDrawableGroups(); iter != sortInput->endDrawableGroups(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            if (group && !group->isDead() && group->changeLOD())
            {
                group->mLastUpdateDistance = group->mDistance;
                if (sortInputProof && group == sortInputProof->watchedStateSortGroup)
                {
                    ++sortInputProof->stateSortInput.lodCommits;
                }
            }
        }
    }

    if (watchedLodGroup && !watchedLodGroup->hasState(LLViewerOctreeGroup::DEAD))
    {
        sortInputProof->stateSortInput.watchedLodAfter = watchedLodGroup->mLastUpdateDistance;
    }
    ambientScope.restore();
    if (sortInputProof) sortInputProof->stateSortInput.ambientRestored = sCull == &result;
    const auto beforePostSort = profileNow();
#if LL_WINDOWS
    const auto ssPeriodicVisD1 = periodicSampleStateSort ? StateSortClock::now() : StateSortClock::time_point{};
#endif
    const bool ordinaryWorldPostSort = &camera == LLViewerCamera::getInstance() && firedodoCanUseFinalWorldGroups();
    std::optional<FiredodoPostSortCullResultProof> snapshotPostSortProof;
    if (snapshotProof)
    {
        snapshotPostSortProof.emplace();
    }
    auto* const postSortProof = ordinaryWorldPostSort ? sPostSortCullResultProof :
        snapshotPostSortProof ? &*snapshotPostSortProof : nullptr;
    const bool currentSnapshotPostSort = useExplicitSnapshotSort && isCurrentSnapshotCullTile(camera, snapshot);
    const auto* const snapshotRebuild = currentSnapshotPostSort && snapshotPostSortProof
        ? snapshot->postSortRebuildForTest : nullptr;
    const bool useExplicitPostSortResult = (currentSnapshotPostSort &&
        !(snapshotRebuild && snapshotRebuild->forceLegacyPostSort)) ||
        (ordinaryWorldPostSort && !(postSortProof && postSortProof->forceLegacy));
    if (snapshotRebuild)
    {
        snapshotPostSortProof->watchedDrawable = snapshotRebuild->drawable;
        auto& input = useExplicitPostSortResult ? result : *sCull;
        auto& witness = snapshotProof->rebuild;
        witness.sourceBefore = countSnapshotCullGroup(input, snapshotRebuild->source);
        witness.destinationBefore = countSnapshotCullGroup(input, snapshotRebuild->destination);
        if (snapshotRebuild->prepare)
        {
            snapshotRebuild->prepare(snapshotRebuild->context, input);
        }
        witness.queuedBefore = snapshotRebuild->drawable->isState(LLDrawable::IN_REBUILD_Q);
    }
    if (ordinaryWorldPostSort)
    {
        if (auto* queueProof = firedodo_sky_geometry_queue::active; queueProof && queueProof->prepareOrdinaryLate)
        {
            queueProof->prepareOrdinaryLate(queueProof->ordinaryLateContext, result);
        }
    }
    const bool explicitMorph = morphInputs &&
        (morphInputs->owns || morphInputs->ownsMask || morphInputs->ownsRiggedMask);
    postSort(camera, hudGltfInputs, (useExplicitPostSortResult || explicitMorph) ? &result : nullptr,
        postSortProof, morphInputs, nativeSkyQueue);
#if LL_WINDOWS
    if (periodicSampleStateSort)
    {
        const auto ssPeriodicEnd = StateSortClock::now();
        firedodoNoteStateSortPhaseStats(
            StateSortMs(ssPeriodicEnd - ssPeriodicStart).count(),
            StateSortMs(ssPeriodicDrwG1 - ssPeriodicDrwG0).count(),
            StateSortMs(ssPeriodicBrg1 - ssPeriodicDrwG1).count(),
            StateSortMs(ssPeriodicVisG1 - ssPeriodicBrg1).count(),
            StateSortMs(ssPeriodicVisD1 - ssPeriodicVisG1).count(),
            sPeriodicStateSortSample.pQ,
            sPeriodicStateSortSample.pDG,
            sPeriodicStateSortSample.pPrio,
            sPeriodicStateSortSample.pMap,
            sPeriodicStateSortSample.pMsh);
        sPeriodicStateSortSample.active = false;
    }
#endif
    if (snapshotPostSortProof)
    {
        const auto& post = snapshotPostSortProof->sample;
        snapshotProof->explicitPostSort = post.explicitSelections;
        snapshotProof->legacyPostSort = post.legacySelections;
        snapshotProof->postSortDrawableAppends = post.lateDrawableGroups;
        snapshotProof->postSortVisibleAppends = post.lateVisibleGroups;
        snapshotProof->orderedDigest = post.orderedGroupDigest;
        auto& output = useExplicitPostSortResult ? result : *sCull;
        snapshotProof->watchedAfterPostSort = countSnapshotCullGroup(output, snapshot->watchedNestedGroup);
        if (snapshotRebuild)
        {
            auto& witness = snapshotProof->rebuild;
            const auto countDestination = [snapshotRebuild](auto begin, auto end) {
                return begin == end ? 0u :
                    static_cast<std::size_t>(std::count(begin, end, snapshotRebuild->destination));
            };
            witness.destinationVisibleAfter = countDestination(output.beginVisibleGroups(), output.endVisibleGroups());
            witness.destinationDrawableAfter = countDestination(output.beginDrawableGroups(), output.endDrawableGroups());
            witness.watchedRebuilds = post.watchedRebuilds;
            witness.watchedVisibleAppends = post.watchedVisibleAppends;
            witness.watchedDrawableAppends = post.watchedDrawableAppends;
            witness.oldGroupMatched = post.watchedOldGroup == snapshotRebuild->source;
            witness.lateGroupMatched = post.watchedLateGroup == snapshotRebuild->destination;
            witness.queueDrained = !snapshotRebuild->drawable->isState(LLDrawable::IN_REBUILD_Q);
            auto* const destination = snapshotRebuild->drawable->getSpatialGroup();
            witness.destinationMember = destination && destination == snapshotRebuild->destination &&
                !destination->isDead() && destination->isVisible();
        }
    }

    if (profileInputs)
    {
        lastProfiledFrame = profileFrame;
        if (profileBridgeInputs)
        {
            logWorldBridgeResult(bridgeSample);
        }
        struct StateSortInputSample
        {
            U32 viewerFrame;
            F64 stateSortBeforePostSortMs;
            F64 setupMs;
            F64 drawableGroupsMs;
            F64 visibleBridgesMs;
            F64 visibleGroupsMs;
            F64 visibleDrawablesMs;
            F64 drawableGroupLodMs;
            size_t drawableGroupEntries;
            size_t visibleBridgeEntries;
            size_t visibleGroupEntries;
            size_t visibleDrawableEntries;
            size_t nativeCalls;
            size_t legacyCalls;
            size_t acceptedDrawables;
            S64 visibleFaceDelta;
            U64 orderedAcceptedDigest;
            VisibleGroupLodRouteSample groupLodRoute;
        };
        static thread_local std::array<StateSortInputSample, 16> samples{};
        static thread_local size_t sampleCount = 0u;
        samples[sampleCount++] = {
            profileFrame,
            // The ordered result receipt is sampled between the two phases.
            StateSortMs((beforePostSort - sortBegin) - (visibleBridgesBegin - drawableGroupsEnd)).count(),
            StateSortMs(drawableGroupsBegin - sortBegin).count(),
            StateSortMs(drawableGroupsEnd - drawableGroupsBegin).count(),
            StateSortMs(visibleGroupsBegin - visibleBridgesBegin).count(),
            StateSortMs(visibleDrawablesBegin - visibleGroupsBegin).count(),
            StateSortMs(drawableGroupLodBegin - visibleDrawablesBegin).count(),
            StateSortMs(beforePostSort - drawableGroupLodBegin).count(),
            drawableGroupEntries, visibleBridgeEntries, visibleGroupEntries, visibleDrawableEntries,
            nativeCalls, legacyCalls, acceptedDrawables, visibleFaceDelta, orderedAcceptedDigest,
            groupLodRoute,
        };
        if (sampleCount == samples.size())
        {
            std::ostringstream rows;
            rows.imbue(std::locale::classic());
            rows << std::fixed << std::setprecision(6);
            std::ostringstream routeRows;
            routeRows.imbue(std::locale::classic());
            std::ostringstream groupLodRows;
            groupLodRows.imbue(std::locale::classic());
            for (const auto& sample : samples)
            {
                rows << ' ' << sample.viewerFrame << ',' << sample.stateSortBeforePostSortMs
                     << ',' << sample.setupMs << ',' << sample.drawableGroupsMs << ',' << sample.visibleBridgesMs
                     << ',' << sample.visibleGroupsMs << ',' << sample.visibleDrawablesMs << ',' << sample.drawableGroupLodMs
                     << ',' << sample.drawableGroupEntries << ',' << sample.visibleBridgeEntries
                     << ',' << sample.visibleGroupEntries << ',' << sample.visibleDrawableEntries;
                routeRows << ' ' << sample.viewerFrame << ',' << sample.nativeCalls << ',' << sample.legacyCalls
                          << ',' << sample.acceptedDrawables << ',' << sample.visibleFaceDelta << ',' << sample.orderedAcceptedDigest;
                const auto& groupLod = sample.groupLodRoute;
                groupLodRows << ' ' << sample.viewerFrame << ',' << groupLod.nativeCalls << ','
                             << groupLod.legacyCalls << ',' << groupLod.bridgeFallbackCalls << ','
                             << groupLod.acceptedDrawables << ',' << groupLod.visibleFaceDelta << ','
                             << groupLod.orderedAcceptedDigest;
            }
            LL_INFOS("Firedodo") << "D3D12StateSortInputs v=1 fields=viewerFrame,stateSortBeforePostSortMs,setupMs,"
                "drawableGroupsMs,visibleBridgesMs,visibleGroupsMs,visibleDrawablesMs,drawableGroupLodMs,"
                "drawableGroupEntries,visibleBridgeEntries,visibleGroupEntries,visibleDrawableEntries rows="
                << rows.str() << LL_ENDL;
            LL_INFOS("Firedodo") << "D3D12VisibleDrawableRoute v=1 fields=viewerFrame,nativeCalls,legacyCalls,"
                "acceptedDrawables,visibleFaceDelta,orderedAcceptedDigest rows=" << routeRows.str() << LL_ENDL;
            LL_INFOS("Firedodo") << "D3D12VisibleGroupLodRoute v=1 fields=viewerFrame,nativeCalls,legacyCalls,bridgeFallbackCalls,"
                "acceptedDrawables,visibleFaceDelta,orderedAcceptedDigest rows=" << groupLodRows.str() << LL_ENDL;
            sampleCount = 0u;
        }
    }
}

void LLPipeline::stateSort(LLSpatialGroup* group, LLCamera& camera)
{
    prepareVisibleGroupDrawables(group, [&](LLDrawable* drawablep) { stateSort(drawablep, camera); });
}

void LLPipeline::stateSort(LLSpatialBridge* bridge, LLCamera& camera, bool fov_changed)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    const bool zeroGlWorld =
        firedodoIsNativeD3D12ZeroGlModeActive() && !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot;
    const bool is_self_bridge = firedodoIsSelfOrSelfAttachmentDrawable(bridge);
    LLVOAvatar* resolvedBridgeAv = nullptr;
    if (!is_self_bridge && zeroGlWorld)
    {
        LLDrawable* rootD = bridge->mDrawable;
        LLViewerObject* vobj = (rootD && !rootD->isDead()) ? rootD->getVObj() : bridge->getVObj();
        resolvedBridgeAv = firedodoResolveAttachmentOwningAvatar(vobj);
        if (resolvedBridgeAv)
        {
            if (firedodoIsSettledD3D12SuppressedAvatar(resolvedBridgeAv) ||
                firedodoIsDistantCloudGatedThisFrame(resolvedBridgeAv))
            {
                return;
            }
        }
    }
    LLSpatialGroup* sg = bridge->getSpatialGroup();
    if (zeroGlWorld)
    {
        const U32 bridgeHash = static_cast<U32>(reinterpret_cast<std::uintptr_t>(bridge) >> 6u);
        const U32 curFrame = LLDrawable::getCurrentFrame();
        if (is_self_bridge)
        {
            if (fov_changed ||
                (sg && sg->hasState(static_cast<U32>(LLSpatialGroup::ALPHA_DIRTY) | static_cast<U32>(LLSpatialGroup::OBJECT_DIRTY))) ||
                ((curFrame + bridgeHash) & 3u) == 0u)
            {
                bridge->updateDistance(camera, false);
            }
            return;
        }
        if (!sg)
        {
            return;
        }
        if (fov_changed)
        {
            bridge->updateDistance(camera, false);
            return;
        }
        const bool dirtyState =
            sg->hasState(static_cast<U32>(LLSpatialGroup::ALPHA_DIRTY) | static_cast<U32>(LLSpatialGroup::OBJECT_DIRTY));
        if (dirtyState)
        {
            // Near bridges update immediately; mid/far dirty bridges stagger over 4 frames.
            if (sg->mDistance <= 12.0f || ((curFrame + bridgeHash) & 3u) == 0u)
            {
                bridge->updateDistance(camera, false);
            }
            return;
        }
        const F32 slopRatio = sg->getSpatialPartition() ? sg->getSpatialPartition()->mSlopRatio : 0.0f;
        const bool slopMoved = (slopRatio > 0.0f) &&
            (fabsf((sg->mDistance - sg->mLastUpdateDistance) / llmax(sg->mLastUpdateDistance, sg->mRadius)) >= slopRatio);
        if (slopMoved || sg->needsUpdate())
        {
            LLDrawable* bridgeRootD = bridge->mDrawable;
            LLVOAvatar* bridgeAv = resolvedBridgeAv;
            const bool suppressedOrImpostorBridge =
                (bridgeAv != nullptr)
                    ? bridgeAv->isImpostor()
                    : firedodoIsSuppressedImpostorBridgeGroup(sg);
            const bool distantOrSuppressedBridge =
                suppressedOrImpostorBridge || (sg->mDistance > 24.0f);
            const bool bridgeVisible = (bridgeRootD != nullptr) && bridgeRootD->isVisible();
            const bool skipSuppressedNonVisibleBridge =
                suppressedOrImpostorBridge && !bridgeVisible && (sg->mLastUpdateDistance > 0.0f);
            if (skipSuppressedNonVisibleBridge)
            {
                return;
            }
            if (distantOrSuppressedBridge)
            {
                // Distant (>24m) or suppressed/impostor bridges stagger over 16 frames to cut stateSort CPU churn.
                if (((curFrame + bridgeHash) & 15u) == 0u)
                {
                    bridge->updateDistance(camera, false);
                }
            }
            else if (slopMoved)
            {
                // Near bridges update immediately; mid moving bridges stagger over 4 frames to stop walk/camera-move FPS cliffs.
                if (sg->mDistance <= 12.0f || ((curFrame + bridgeHash) & 3u) == 0u)
                {
                    bridge->updateDistance(camera, false);
                }
            }
            else if (((curFrame + bridgeHash) & 15u) == 0u)
            {
                // Break the LLBridgePartition mLODPeriod=16 thundering herd across 16 frames instead of 1 giant 23ms spike.
                bridge->updateDistance(camera, false);
            }
        }
        return;
    }
    if (sg->changeLOD() || fov_changed || is_self_bridge)
    {
        bool force_update = is_self_bridge;
        bridge->updateDistance(camera, force_update);
    }
}

void LLPipeline::stateSort(LLDrawable* drawablep, LLCamera& camera)
{
    (void)stateSortLegacyDrawable(drawablep, camera);
}

bool LLPipeline::prepareDrawableForStateSort(LLDrawable* drawablep, LLCamera& camera, LLCullResult* bridgeResult)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    if (!drawablep
        || drawablep->isDead()
        || !hasRenderType(drawablep->getRenderType()))
    {
        return false;
    }

    // SL-11353
    // ignore our own geo when rendering spotlight shadowmaps...
    //
    if (RenderSpotLight && drawablep == RenderSpotLight)
    {
        return false;
    }

    if (LLSelectMgr::getInstance()->mHideSelectedObjects)
    {
//      if (drawablep->getVObj().notNull() &&
//          drawablep->getVObj()->isSelected())
// [RLVa:KB] - Checked: 2010-09-28 (RLVa-1.2.1f) | Modified: RLVa-1.2.1f
        const LLViewerObject* pObj = drawablep->getVObj();
        if ( (pObj) && (pObj->isSelected()) &&
             ( (!RlvActions::isRlvEnabled()) ||
               ( ((!pObj->isHUDAttachment()) || (!gRlvAttachmentLocks.isLockedAttachment(pObj->getRootEdit()))) &&
                 (RlvActions::canEdit(pObj)) ) ) )
// [/RVLa:KB]
        {
            return false;
        }
    }

    if (drawablep->isAvatar())
    { //don't draw avatars beyond render distance or if we don't have a spatial group.
        LLSpatialGroup* av_group = drawablep->getSpatialGroup();
        LLVOAvatar* avatarp = (LLVOAvatar*) drawablep->getVObj().get();
        if (!sImpostorRender)
        {
            if (av_group == NULL || avatarp == nullptr)
            {
                return false;
            }
            const F32 max_render_dist = firedodoIsNativeD3D12FullCutoverActive()
                ? (LLVOAvatar::sRenderDistance * 1.25f)
                : LLVOAvatar::sRenderDistance;
            if (av_group->mDistance > max_render_dist)
            {
                const F32 av_dist_sq = (avatarp->getRenderPosition() - camera.getOrigin()).lengthSquared();
                if (av_dist_sq > (max_render_dist * max_render_dist))
                {
                    return false;
                }
            }
        }

        if (!avatarp || !avatarp->isVisible())
        {
            return false;
        }
    }
    else if (drawablep->isState(LLDrawable::RIGGED) &&
             firedodoIsNativeD3D12ZeroGlModeActive() &&
             !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot)
    {
        LLViewerObject* vobj = drawablep->getVObj();
        if (vobj && vobj->isAttachment() && !vobj->isHUDAttachment())
        {
            LLVOAvatar* av = firedodoResolveAttachmentOwningAvatar(vobj);
            if (!av)
            {
                av = vobj->getAvatar();
            }
            if (firedodoIsSettledD3D12SuppressedAvatar(av) ||
                firedodoIsDistantCloudGatedThisFrame(av))
            {
                return false;
            }
        }
    }

    assertInitialized();

    if (hasRenderType(drawablep->mRenderType))
    {
        if (!drawablep->isState(LLDrawable::INVISIBLE|LLDrawable::FORCE_INVISIBLE))
        {
            if (bridgeResult)
            {
                static_cast<LLSpatialBridge*>(drawablep)->setVisible(camera, *bridgeResult);
            }
            else
            {
                drawablep->setVisible(camera, NULL, false);
            }
        }
    }

    if (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && !gCubeSnapshot)
    {
        //if (drawablep->isVisible()) isVisible() check here is redundant, if it wasn't visible, it wouldn't be here
        {
            if (!drawablep->isActive())
            {
                bool force_update = false;
                drawablep->updateDistance(camera, force_update);
            }
            else if (drawablep->isAvatar())
            {
                bool run_av_dist = true;
                if (firedodoIsNativeD3D12ZeroGlModeActive() && !sImpostorRender && !sRenderingHUDs)
                {
                    if (LLVOAvatar* avatarp = drawablep->getVObj() ? drawablep->getVObj()->asAvatar() : nullptr)
                    {
                        if (!avatarp->isSelf() && firedodoIsSettledD3D12SuppressedAvatar(avatarp))
                        {
                            run_av_dist = (((static_cast<U32>(LLFrameTimer::getFrameCount()) + static_cast<U32>(avatarp->getLocalID())) & 7u) == 0u);
                        }
                    }
                }
                if (run_av_dist)
                {
                    bool force_update = false;
                    drawablep->updateDistance(camera, force_update); // calls vobj->updateLOD() which calls LLVOAvatar::updateVisibility()
                }
            }
        }
    }

    return true;
}

bool LLPipeline::stateSortLegacyDrawable(LLDrawable* drawablep, LLCamera& camera)
{
    if (!prepareDrawableForStateSort(drawablep, camera))
    {
        return false;
    }

    if (!drawablep->getVOVolume() &&
        !(firedodoIsNativeD3D12ZeroGlModeActive() && !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot))
    {
        for (LLDrawable::face_list_t::iterator iter = drawablep->mFaces.begin();
                iter != drawablep->mFaces.end(); iter++)
        {
            LLFace* facep = *iter;

            if (facep->hasGeometry())
            {
                if (facep->getPool())
                {
                    facep->getPool()->enqueue(facep);
                }
                else
                {
                    break;
                }
            }
        }
    }

    mNumVisibleFaces += drawablep->getNumFaces();
    return true;
}


template<typename Visit>
void forAllDrawables(LLSpatialGroup* const* begin,
                     LLSpatialGroup* const* end,
                     const Visit& func)
{
    for (auto i = begin; i != end; ++i)
    {
        LLSpatialGroup* group = *i;
        if (group->isDead())
        {
            continue;
        }
        for (LLSpatialGroup::element_iter j = group->getDataBegin(); j != group->getDataEnd(); ++j)
        {
            if((*j)->hasDrawable())
            {
                func((LLDrawable*)(*j)->getDrawable());
            }
        }
    }
}

void LLPipeline::forAllVisibleDrawables(void (*func)(LLDrawable*))
{
    forAllDrawables(sCull->beginDrawableGroups(), sCull->endDrawableGroups(), func);
    forAllDrawables(sCull->beginVisibleGroups(), sCull->endVisibleGroups(), func);
}

bool firedodoVisitLocalProbeSeedDrawables(
    const FiredodoSelectedFinalWorldGroups& groups, void (*visit)(LLDrawable*), bool forceLegacy)
{
    if (groups.source != FiredodoFinalWorldGroupsSource::Explicit || forceLegacy)
    {
        gPipeline.forAllVisibleDrawables(visit);
        return false;
    }

    const auto visitGroupRange = [visit](std::span<LLSpatialGroup* const> range) {
        if (!range.empty())
        {
            forAllDrawables(range.data(), range.data() + range.size(), visit);
        }
    };
    visitGroupRange(groups.drawable);
    visitGroupRange(groups.visible);
    return true;
}

bool firedodoGetPipelineVisibleGroups(
    LLCullResult::sg_iterator& outVisBegin,
    LLCullResult::sg_iterator& outVisEnd,
    LLCullResult::sg_iterator& outDrawableBegin,
    LLCullResult::sg_iterator& outDrawableEnd) noexcept
{
    if (!sCull)
    {
        outVisBegin = nullptr;
        outVisEnd = nullptr;
        outDrawableBegin = nullptr;
        outDrawableEnd = nullptr;
        return false;
    }
    outVisBegin = sCull->beginVisibleGroups();
    outVisEnd = sCull->endVisibleGroups();
    outDrawableBegin = sCull->beginDrawableGroups();
    outDrawableEnd = sCull->endDrawableGroups();
    return true;
}

static bool firedodoCanUseCompletedCullGroups(bool snapshot) noexcept
{
#if LL_WINDOWS
    return firedodoIsNativeD3D12FullCutoverActive() && firedodoIsNativeD3D12ZeroGlModeActive() &&
        LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        gPipeline.mRT == &gPipeline.mMainRT && !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender &&
        !LLPipeline::sImpostorRender && !LLPipeline::sRenderingHUDs && gSnapshot == snapshot && !gCubeSnapshot &&
        !LLPipeline::CameraOffset &&
        firedodo_directional_shadow_capture::activeFrame == nullptr &&
        !gPipeline.mHeroProbeManager.isRenderingPlanarMirror();
#else
    (void)snapshot;
    return false;
#endif
}

bool firedodoCanUseFinalWorldGroups() noexcept
{
    return firedodoCanUseCompletedCullGroups(false);
}

bool firedodoCanUseSnapshotFinalGroups() noexcept
{
    return firedodoCanUseCompletedCullGroups(true);
}

FiredodoFinalWorldGroups firedodoMakeFinalWorldGroups(LLCullResult& result, U32 viewerFrame) noexcept
{
    return {viewerFrame, {result.beginVisibleGroups(), result.endVisibleGroups()},
        {result.beginDrawableGroups(), result.endDrawableGroups()}, &result};
}

FiredodoSelectedFinalWorldGroups firedodoSelectFinalWorldGroups(
    U32 viewerFrame, const FiredodoFinalWorldGroups* groups, bool forceLegacy) noexcept
{
    if (groups && groups->viewerFrame == viewerFrame && !forceLegacy)
    {
        return {groups->visible, groups->drawable, FiredodoFinalWorldGroupsSource::Explicit};
    }

    LLCullResult::sg_iterator visibleBegin{}, visibleEnd{}, drawableBegin{}, drawableEnd{};
    if (firedodoGetPipelineVisibleGroups(visibleBegin, visibleEnd, drawableBegin, drawableEnd))
    {
        return {{visibleBegin, visibleEnd}, {drawableBegin, drawableEnd}, FiredodoFinalWorldGroupsSource::Legacy};
    }
    return {};
}

U64 firedodoDigestFinalWorldGroups(const FiredodoSelectedFinalWorldGroups& groups) noexcept
{
    U64 digest = kWorldCullDigestOffset;
    appendWorldCullGroups(digest, 1u, groups.drawable.begin(), groups.drawable.end());
    appendWorldCullGroups(digest, 2u, groups.visible.begin(), groups.visible.end());
    return digest;
}

bool firedodoGetNativeWorldOpaqueInputs(
    U32 viewerFrame, LLCullResult::drawinfo_iterator& begin, LLCullResult::drawinfo_iterator& end) noexcept
{
    return sCull && sCull->getNativeWorldOpaqueInputs(viewerFrame, begin, end);
}

bool firedodoGetNativeWorldInvisibleInputs(
    U32 viewerFrame, LLCullResult::drawinfo_iterator& begin, LLCullResult::drawinfo_iterator& end) noexcept
{
    return sCull && sCull->getNativeWorldInvisibleInputs(viewerFrame, begin, end);
}

bool firedodoGetWorldOpaqueInputRoute(U32 viewerFrame, LLCullResult::WorldOpaqueInputRoute& route) noexcept
{
    return sCull && sCull->getWorldOpaqueInputRoute(viewerFrame, route);
}

const LLCullResult::WorldGlowInputs* firedodoGetNativeWorldGlowInputs(U32 viewerFrame) noexcept
{
    return sCull ? sCull->getNativeWorldGlowInputs(viewerFrame) : nullptr;
}

LLCullResult::WorldGlowInputRoute* firedodoGetWorldGlowInputProfile(U32 viewerFrame) noexcept
{
    return sCull ? sCull->getWorldGlowInputProfile(viewerFrame) : nullptr;
}

bool firedodoGetWorldGlowInputRoute(U32 viewerFrame, LLCullResult::WorldGlowInputRoute& route) noexcept
{
    return sCull && sCull->getWorldGlowInputRoute(viewerFrame, route);
}

//function for creating scripted beacons
void renderScriptedBeacons(LLDrawable* drawablep, std::vector<LLFace*>& highlightFaces)
{
    LLViewerObject *vobj = drawablep->getVObj();
    if (vobj
        && !vobj->isAvatar()
        && !vobj->getParent()
        && vobj->flagScripted())
    {
        if (gPipeline.sRenderBeacons)
        {
            gObjectList.addDebugBeacon(vobj->getPositionAgent(), "", LLColor4(1.f, 0.f, 0.f, 0.5f), LLColor4(1.f, 1.f, 1.f, 0.5f), LLPipeline::DebugBeaconLineWidth);
        }

        if (gPipeline.sRenderHighlight)
        {
            S32 face_id;
            S32 count = drawablep->getNumFaces();
            for (face_id = 0; face_id < count; face_id++)
            {
                LLFace * facep = drawablep->getFace(face_id);
                if (facep)
                {
                    highlightFaces.push_back(facep);
                }
            }
        }
    }
}

void renderScriptedTouchBeacons(LLDrawable *drawablep, std::vector<LLFace*>& highlightFaces)
{
    LLViewerObject *vobj = drawablep->getVObj();
    if (vobj && !vobj->isAvatar() && !vobj->getParent() && vobj->flagScripted() && vobj->flagHandleTouch())
    {
        if (gPipeline.sRenderBeacons)
        {
            gObjectList.addDebugBeacon(vobj->getPositionAgent(), "", LLColor4(1.f, 0.f, 0.f, 0.5f), LLColor4(1.f, 1.f, 1.f, 0.5f),
                                       LLPipeline::DebugBeaconLineWidth);
        }

        if (gPipeline.sRenderHighlight)
        {
            S32 face_id;
            S32 count = drawablep->getNumFaces();
            for (face_id = 0; face_id < count; face_id++)
            {
                LLFace *facep = drawablep->getFace(face_id);
                if (facep)
                {
                    highlightFaces.push_back(facep);
                }
            }
        }
    }
}

void renderPhysicalBeacons(LLDrawable *drawablep, std::vector<LLFace*>& highlightFaces)
{
    LLViewerObject *vobj = drawablep->getVObj();
    if (vobj &&
        !vobj->isAvatar()
        //&& !vobj->getParent()
        && vobj->flagUsePhysics())
    {
        if (gPipeline.sRenderBeacons)
        {
            gObjectList.addDebugBeacon(vobj->getPositionAgent(), "", LLColor4(0.f, 1.f, 0.f, 0.5f), LLColor4(1.f, 1.f, 1.f, 0.5f),
                                       LLPipeline::DebugBeaconLineWidth);
        }

        if (gPipeline.sRenderHighlight)
        {
            S32 face_id;
            S32 count = drawablep->getNumFaces();
            for (face_id = 0; face_id < count; face_id++)
            {
                LLFace *facep = drawablep->getFace(face_id);
                if (facep)
                {
                    highlightFaces.push_back(facep);
                }
            }
        }
    }
}

void renderMOAPBeacons(LLDrawable *drawablep, std::vector<LLFace*>& highlightFaces)
{
    LLViewerObject *vobj = drawablep->getVObj();

    if (!vobj || vobj->isAvatar())
        return;

    bool beacon  = false;
    U8   tecount = vobj->getNumTEs();
    for (int x = 0; x < tecount; x++)
    {
        if (vobj->getTEref(x).hasMedia())
        {
            beacon = true;
            break;
        }
    }
    if (beacon)
    {
        if (gPipeline.sRenderBeacons)
        {
            gObjectList.addDebugBeacon(vobj->getPositionAgent(), "", LLColor4(1.f, 1.f, 1.f, 0.5f), LLColor4(1.f, 1.f, 1.f, 0.5f),
                                       LLPipeline::DebugBeaconLineWidth);
        }

        if (gPipeline.sRenderHighlight)
        {
            S32 face_id;
            S32 count = drawablep->getNumFaces();
            for (face_id = 0; face_id < count; face_id++)
            {
                LLFace *facep = drawablep->getFace(face_id);
                if (facep)
                {
                    highlightFaces.push_back(facep);
                }
            }
        }
    }
}

void renderParticleBeacons(LLDrawable *drawablep, std::vector<LLFace*>& highlightFaces)
{
    // Look for attachments, objects, etc.
    LLViewerObject *vobj = drawablep->getVObj();
    if (vobj && vobj->isParticleSource())
    {
        if (gPipeline.sRenderBeacons)
        {
            LLColor4 light_blue(0.5f, 0.5f, 1.f, 0.5f);
            gObjectList.addDebugBeacon(vobj->getPositionAgent(), "", light_blue, LLColor4(1.f, 1.f, 1.f, 0.5f),
                                       LLPipeline::DebugBeaconLineWidth);
        }

        if (gPipeline.sRenderHighlight)
        {
            S32 face_id;
            S32 count = drawablep->getNumFaces();
            for (face_id = 0; face_id < count; face_id++)
            {
                LLFace *facep = drawablep->getFace(face_id);
                if (facep)
                {
                    highlightFaces.push_back(facep);
                }
            }
        }
    }
}

void renderSoundHighlights(LLDrawable *drawablep, std::vector<LLFace*>& highlightFaces)
{
    // Look for attachments, objects, etc.
    LLViewerObject *vobj = drawablep->getVObj();
    if (vobj && vobj->isAudioSource())
    {
        if (gPipeline.sRenderHighlight)
        {
            S32 face_id;
            S32 count = drawablep->getNumFaces();
            for (face_id = 0; face_id < count; face_id++)
            {
                LLFace *facep = drawablep->getFace(face_id);
                if (facep)
                {
                    highlightFaces.push_back(facep);
                }
            }
        }
    }
}

namespace
{
    template<typename Iterator>
    LLCullResult::WorldRedundantFlatMapRoute::AlphaGroups profileWorldAlphaGroups(
        U32 pass, Iterator begin, Iterator end)
    {
        LLCullResult::WorldRedundantFlatMapRoute::AlphaGroups evidence;
        evidence.orderedDigest = kWorldCullDigestOffset;
        evidence.groups = appendWorldCullGroups(evidence.orderedDigest, pass, begin, end);

        for (auto it = begin; it != end; ++it)
        {
            auto* group = *it;
            if (!group || group->isDead())
            {
                appendWorldCullDigestValue(evidence.orderedDigest, 0u);
                continue;
            }
            const auto draws = group->mDrawMap.find(pass);
            const std::size_t count = draws == group->mDrawMap.end() ? 0u : draws->second.size();
            evidence.draws += count;
            appendWorldCullDigestValue(evidence.orderedDigest, static_cast<U32>(count));
            if (draws == group->mDrawMap.end())
            {
                continue;
            }
            for (const auto& draw : draws->second)
            {
                appendWorldCullDigestValue(evidence.orderedDigest, draw.notNull());
                if (draw.notNull())
                {
                    appendWorldCullDigestValue(evidence.orderedDigest, draw->mStart);
                    appendWorldCullDigestValue(evidence.orderedDigest, draw->mEnd);
                    appendWorldCullDigestValue(evidence.orderedDigest, draw->mCount);
                    appendWorldCullDigestValue(evidence.orderedDigest, draw->mOffset);
                    appendWorldCullDigestValue(evidence.orderedDigest, draw->mAvatar.notNull() ? draw->mAvatar->getLocalID() : 0u);
                    for (U8 byte : draw->mMaterialID.mData)
                    {
                        appendWorldCullDigestValue(evidence.orderedDigest, byte);
                    }
                    const LLUUID& texture = draw->mTexture.notNull() ? draw->mTexture->getID() : LLUUID::null;
                    for (U8 byte : texture.mData)
                    {
                        appendWorldCullDigestValue(evidence.orderedDigest, byte);
                    }
                }
            }
        }
        return evidence;
    }
}

bool firedodoGetWorldAlphaInputRoute(U32 viewerFrame, LLCullResult::WorldAlphaInputRoute& route) noexcept
{
    return sCull && sCull->getWorldAlphaInputRoute(viewerFrame, route);
}

void firedodoRecordWorldAlphaInputConsumption(LLCullResult& result, U32 viewerFrame,
    LLCullResult::WorldAlphaGroups groups, std::size_t liveGroups, LLCullResult::WorldAlphaKind kind)
{
    if (result.isWorldAlphaInputProfiled(viewerFrame, kind))
    {
        const U32 pass = kind == LLCullResult::WorldAlphaKind::Rigged ? LLRenderPass::PASS_ALPHA_RIGGED :
            LLRenderPass::PASS_ALPHA;
        const auto evidence = profileWorldAlphaGroups(pass, groups.begin(), groups.end());
        result.recordWorldAlphaInputConsumption(viewerFrame, groups.size(), liveGroups, evidence.orderedDigest, kind);
    }
}

static U32 sIndicesDrawnCount = 0;

void LLPipeline::postSort(LLCamera &camera, FiredodoHudGltfInputs* hudGltfInputs)
{
    postSort(camera, hudGltfInputs, nullptr, nullptr);
}

void LLPipeline::postSort(LLCamera& camera, FiredodoHudGltfInputs* hudGltfInputs,
    LLCullResult* explicitResult, FiredodoPostSortCullResultProof* proof,
    FiredodoMorphFullbrightPreviewInputs* morphInputs, bool nativeSkyQueue)
{
    // The ordinary invocation keeps its output across geometry callbacks.
    // Compatibility callers still observe the active pointer at each access.
    LLCullResult* const& cullOutput = explicitResult ? explicitResult : sCull;
    if (proof)
    {
        proof->sample = {};
        proof->sample.viewerFrame = LLFrameTimer::getFrameCount();
        proof->sample.explicitSelections = explicitResult ? 1u : 0u;
        proof->sample.legacySelections = explicitResult ? 0u : 1u;
    }

    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    const ScopedFiredodoOwnerMemoPass ownerMemoScope;

    using PostSortClock = std::chrono::steady_clock;
    using PostSortMs = std::chrono::duration<F64, std::milli>;
    using WorldAlphaKind = LLCullResult::WorldAlphaKind;
    using WorldClassicInputKind = LLCullResult::WorldClassicInputKind;
    constexpr auto worldClassicPassCount = LLCullResult::WORLD_CLASSIC_INPUT_PASSES.size();
    std::array<bool, worldClassicPassCount> useNativeWorldClassicInputs{};
    static const bool profileStep2aInputs = [] {
        const char* value = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A_INPUTS");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const bool nativeCutover = firedodoIsNativeD3D12FullCutoverActive();
    const bool profileWorldInputs = profileStep2aInputs && nativeCutover &&
        !sShadowRender && !sReflectionRender && !sImpostorRender && !sRenderingHUDs &&
        !gSnapshot && !gCubeSnapshot && LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        firedodo_directional_shadow_capture::activeFrame == nullptr;
#if LL_WINDOWS
    static const bool testLegacyWorldOpaqueMap = profileStep2aInputs && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_OPAQUE_MAP");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const bool ordinaryNativeWorldOpaque = nativeCutover &&
        !sShadowRender && !sReflectionRender && !sImpostorRender && !sRenderingHUDs &&
        !gSnapshot && !gCubeSnapshot && LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        firedodo_directional_shadow_capture::activeFrame == nullptr &&
        mRT == &mMainRT && !mHeroProbeManager.isRenderingPlanarMirror() &&
        &camera == LLViewerCamera::getInstance() && firedodoIsNativeD3D12ZeroGlModeActive();
    const bool useNativeWorldOpaqueInputs = ordinaryNativeWorldOpaque && !testLegacyWorldOpaqueMap;
    struct ClassicInputProofSwitch
    {
        bool profile;
        bool forceLegacy;
    };
    static const auto classicInputProof = [] {
        const auto enabled = [](const char* key) {
            const char* value = std::getenv(key);
            return value && value[0] == '1' && value[1] == '\0';
        };
        const auto switches = [&](const char* profileKey, const char* legacyKey) {
            const bool profile = enabled(profileKey);
            return ClassicInputProofSwitch{profile, profile && enabled(legacyKey)};
        };
        std::array<ClassicInputProofSwitch, worldClassicPassCount> proof{};
        proof[static_cast<std::size_t>(WorldClassicInputKind::Simple)] = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_SIMPLE_INPUT", "FIREDODO_D3D12_TEST_LEGACY_WORLD_SIMPLE_INPUT");
        proof[static_cast<std::size_t>(WorldClassicInputKind::SimpleRigged)] = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_SIMPLE_RIGGED_INPUT", "FIREDODO_D3D12_TEST_LEGACY_WORLD_SIMPLE_RIGGED_INPUT");
        const auto fullbright = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_FULLBRIGHT_INPUTS", "FIREDODO_D3D12_TEST_LEGACY_WORLD_FULLBRIGHT_INPUTS");
        proof[static_cast<std::size_t>(WorldClassicInputKind::Fullbright)] = fullbright;
        proof[static_cast<std::size_t>(WorldClassicInputKind::FullbrightRigged)] = fullbright;
        const auto masks = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_CLASSIC_MASK_INPUTS", "FIREDODO_D3D12_TEST_LEGACY_WORLD_CLASSIC_MASK_INPUTS");
        proof[static_cast<std::size_t>(WorldClassicInputKind::AlphaMask)] = masks;
        proof[static_cast<std::size_t>(WorldClassicInputKind::AlphaMaskRigged)] = masks;
        proof[static_cast<std::size_t>(WorldClassicInputKind::FullbrightAlphaMask)] = masks;
        proof[static_cast<std::size_t>(WorldClassicInputKind::FullbrightAlphaMaskRigged)] = masks;
        const auto emboss = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_CLASSIC_EMBOSS_INPUTS", "FIREDODO_D3D12_TEST_LEGACY_WORLD_CLASSIC_EMBOSS_INPUTS");
        for (auto kind : {WorldClassicInputKind::Shiny, WorldClassicInputKind::ShinyRigged,
                          WorldClassicInputKind::FullbrightShiny, WorldClassicInputKind::FullbrightShinyRigged,
                          WorldClassicInputKind::Bump, WorldClassicInputKind::BumpRigged})
        {
            proof[static_cast<std::size_t>(kind)] = emboss;
        }
        const auto blinn = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_BLINN_MATERIAL_INPUTS", "FIREDODO_D3D12_TEST_LEGACY_WORLD_BLINN_MATERIAL_INPUTS");
        constexpr auto firstBlinn = static_cast<std::size_t>(WorldClassicInputKind::Material);
        constexpr auto lastBlinn = static_cast<std::size_t>(WorldClassicInputKind::NormspecEmissiveRigged);
        std::fill(proof.begin() + firstBlinn, proof.begin() + lastBlinn + 1, blinn);
        proof[static_cast<std::size_t>(WorldClassicInputKind::Grass)] = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_GRASS_INPUT", "FIREDODO_D3D12_TEST_LEGACY_WORLD_GRASS_INPUT");
        const auto hidden = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_HIDDEN_INPUTS", "FIREDODO_D3D12_TEST_LEGACY_WORLD_HIDDEN_INPUTS");
        for (auto kind : {WorldClassicInputKind::InvisibleRigged, WorldClassicInputKind::InvisibleShiny,
                          WorldClassicInputKind::InvisibleShinyRigged, WorldClassicInputKind::AlphaInvisible,
                          WorldClassicInputKind::AlphaInvisibleRigged})
        {
            proof[static_cast<std::size_t>(kind)] = hidden;
        }
        const auto gltf = switches(
            "FIREDODO_D3D12_PROFILE_WORLD_GLTF_INPUTS", "FIREDODO_D3D12_TEST_LEGACY_WORLD_GLTF_INPUTS");
        proof[static_cast<std::size_t>(WorldClassicInputKind::GltfMask)] = gltf;
        proof[static_cast<std::size_t>(WorldClassicInputKind::GltfOpaqueRigged)] = gltf;
        proof[static_cast<std::size_t>(WorldClassicInputKind::GltfMaskRigged)] = gltf;
        return proof;
    }();
    const U32 worldClassicFrame = LLFrameTimer::getFrameCount();
    if (ordinaryNativeWorldOpaque && !CameraOffset)
    {
        for (std::size_t i = 0; i < worldClassicPassCount; ++i)
        {
            const auto kind = static_cast<WorldClassicInputKind>(i);
            if (!cullOutput->isWorldClassicInputRequested(worldClassicFrame, kind)) continue;
            if (classicInputProof[i].profile) cullOutput->profileWorldClassicInput(worldClassicFrame, kind);
            const bool hiddenForHighlight = kind >= WorldClassicInputKind::InvisibleRigged &&
                kind <= WorldClassicInputKind::AlphaInvisibleRigged;
            useNativeWorldClassicInputs[i] = (!LLDrawPoolAlpha::sShowDebugAlpha || hiddenForHighlight) &&
                !classicInputProof[i].forceLegacy &&
                cullOutput->getRenderMapSize(LLCullResult::WORLD_CLASSIC_INPUT_PASSES[i]) == 0u;
        }
    }
    static const bool profileWorldInvisibleInput = [] {
        const char* value = std::getenv("FIREDODO_D3D12_PROFILE_WORLD_INVISIBLE_INPUT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyWorldInvisibleInput = profileWorldInvisibleInput && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_INVISIBLE_INPUT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyWorldInvisibleHighlight = profileWorldInvisibleInput && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_INVISIBLE_HIGHLIGHT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const bool useNativeWorldInvisibleInputs =
        ordinaryNativeWorldOpaque && !testLegacyWorldInvisibleInput &&
        !(testLegacyWorldInvisibleHighlight && LLDrawPoolAlpha::sShowDebugAlpha);
    const bool observeWorldInvisibleInput = ordinaryNativeWorldOpaque && profileWorldInvisibleInput;
    static const bool profileWorldGlowInput = [] {
        const char* value = std::getenv("FIREDODO_D3D12_PROFILE_WORLD_GLOW_INPUT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyWorldGlowInput = profileWorldGlowInput && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_GLOW_INPUT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const bool useNativeWorldGlowInputs = ordinaryNativeWorldOpaque && !testLegacyWorldGlowInput;
    const bool observeWorldGlowInput = profileWorldGlowInput && nativeCutover &&
        !sShadowRender && !sReflectionRender && !sImpostorRender && !sRenderingHUDs &&
        !gCubeSnapshot && LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        firedodo_directional_shadow_capture::activeFrame == nullptr &&
        &camera == LLViewerCamera::getInstance() && firedodoIsNativeD3D12ZeroGlModeActive();
    static const bool profileWorldAlphaInput = [] {
        const char* value = std::getenv("FIREDODO_D3D12_PROFILE_WORLD_ALPHA_INPUT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyWorldAlphaInput = profileWorldAlphaInput && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_ALPHA_INPUT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const U32 worldAlphaFrame = LLFrameTimer::getFrameCount();
    const bool requestedWorldAlphaInput = ordinaryNativeWorldOpaque && !CameraOffset &&
        cullOutput->isWorldAlphaInputRequested(worldAlphaFrame);
    const bool observeWorldAlphaInput = requestedWorldAlphaInput && profileWorldAlphaInput;
    const bool useNativeWorldAlphaGroups = requestedWorldAlphaInput && !testLegacyWorldAlphaInput &&
        !LLDrawPoolAlpha::sShowDebugAlpha && cullOutput->getAlphaGroupsSize() == 0u;
    static const bool profileWorldRiggedAlphaInput = [] {
        const char* value = std::getenv("FIREDODO_D3D12_PROFILE_WORLD_RIGGED_ALPHA_INPUT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool testLegacyWorldRiggedAlphaInput = profileWorldRiggedAlphaInput && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_RIGGED_ALPHA_INPUT");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const bool requestedWorldRiggedAlphaInput = ordinaryNativeWorldOpaque && !CameraOffset &&
        cullOutput->isWorldAlphaInputRequested(worldAlphaFrame, WorldAlphaKind::Rigged);
    const bool observeWorldRiggedAlphaInput = requestedWorldRiggedAlphaInput && profileWorldRiggedAlphaInput;
    const bool useNativeWorldRiggedAlphaGroups = requestedWorldRiggedAlphaInput && !testLegacyWorldRiggedAlphaInput &&
        cullOutput->getRiggedAlphaGroupsSize() == 0u;
    static const bool profileRedundantFlatMaps = [] {
        const char* value = std::getenv("FIREDODO_D3D12_PROFILE_WORLD_REDUNDANT_FLAT_MAPS");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool keepRedundantFlatMaps = profileRedundantFlatMaps && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_KEEP_WORLD_REDUNDANT_FLAT_MAPS");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const bool observeRedundantFlatMaps = ordinaryNativeWorldOpaque && profileRedundantFlatMaps;
    const bool retireRedundantFlatMaps = ordinaryNativeWorldOpaque && !keepRedundantFlatMaps;
#else
    constexpr bool ordinaryNativeWorldOpaque = false;
    constexpr bool useNativeWorldOpaqueInputs = false;
    constexpr U32 worldClassicFrame = 0u;
    constexpr bool useNativeWorldInvisibleInputs = false;
    constexpr bool observeWorldInvisibleInput = false;
    constexpr bool useNativeWorldGlowInputs = false;
    constexpr bool observeWorldGlowInput = false;
    constexpr U32 worldAlphaFrame = 0;
    constexpr bool observeWorldAlphaInput = false;
    constexpr bool useNativeWorldAlphaGroups = false;
    constexpr bool observeWorldRiggedAlphaInput = false;
    constexpr bool useNativeWorldRiggedAlphaGroups = false;
    constexpr bool observeRedundantFlatMaps = false;
    constexpr bool retireRedundantFlatMaps = false;
#endif
    static thread_local U64 lastProfiledFrame = std::numeric_limits<U64>::max();
    const U32 profileFrame = profileWorldInputs ? LLFrameTimer::getFrameCount() : 0u;
    const bool profileInputs = profileWorldInputs && profileFrame != lastProfiledFrame;
    const auto postSortBegin = profileInputs ? PostSortClock::now() : PostSortClock::time_point{};
    PostSortClock::duration visibleGroupPassDuration{};
    PostSortClock::duration renderMapBuildDuration{};
    U32 renderMapGroups = 0;
    struct AlphaPresenceProfile
    {
        U32 slotChecks = 0;
        U32 unriggedMapChecks = 0;
        U32 acceptedChecks = 0;
        U32 riggedMapChecks = 0;
        U32 verified = 0;
        U32 mismatches = 0;
        U32 absent = 0;
        U32 empty = 0;
        U32 classic = 0;
        U32 gltf = 0;
        U32 weighted = 0;
        U32 rebuilt = 0;
        U32 appended = 0;
        U32 appendedRigged = 0;
        PostSortClock::duration collection{};
    } alphaPresence;
#if LL_WINDOWS
    static const auto alphaPresenceControls = [] {
        const auto enabled = [](const char* name) {
            const char* value = std::getenv(name);
            return value && value[0] == '1' && value[1] == '\0';
        };
        const bool profile = enabled("FIREDODO_D3D12_PROFILE_POSTSORT_ALPHA_PRESENCE");
        return std::array{profile,
            profile && enabled("FIREDODO_D3D12_TEST_LEGACY_POSTSORT_ALPHA_PRESENCE"),
            profile && enabled("FIREDODO_D3D12_VERIFY_POSTSORT_ALPHA_PRESENCE")};
    }();
    const bool profileAlphaPresence = alphaPresenceControls[0] && ordinaryNativeWorldOpaque && !CameraOffset &&
        !LLDrawPoolAlpha::sShowDebugAlpha &&
        (useNativeWorldAlphaGroups || useNativeWorldRiggedAlphaGroups);
    const bool verifyAlphaPresence = profileAlphaPresence && alphaPresenceControls[2];
    const bool useUnriggedPresenceSlot = useNativeWorldAlphaGroups && !alphaPresenceControls[1];
    const bool useRiggedPresenceFlag = useNativeWorldRiggedAlphaGroups &&
        !LLDrawPoolAlpha::sShowDebugAlpha && !alphaPresenceControls[1];
#else
    constexpr bool profileAlphaPresence = false;
    constexpr bool verifyAlphaPresence = false;
    constexpr bool useUnriggedPresenceSlot = false;
    constexpr bool useRiggedPresenceFlag = false;
#endif


    LLCullResult& opaqueInputResult = *cullOutput;
    if (observeWorldInvisibleInput)
    {
        opaqueInputResult.profileWorldInvisibleInputRoute(LLFrameTimer::getFrameCount());
    }
    if (observeWorldGlowInput)
    {
        opaqueInputResult.profileWorldGlowInputRoute(LLFrameTimer::getFrameCount());
    }
    if (observeWorldAlphaInput)
    {
        opaqueInputResult.profileWorldAlphaInputRoute(worldAlphaFrame);
    }
    if (observeWorldRiggedAlphaInput)
    {
        opaqueInputResult.profileWorldAlphaInputRoute(worldAlphaFrame, WorldAlphaKind::Rigged);
    }
    const U32 indicesBeforePostSort = observeRedundantFlatMaps ? sIndicesDrawnCount : 0;

    if (observeRedundantFlatMaps)
    {
        opaqueInputResult.beginWorldRedundantFlatMapProfile(LLFrameTimer::getFrameCount(), retireRedundantFlatMaps);
    }

    if (profileInputs && ordinaryNativeWorldOpaque)
    {
        opaqueInputResult.profileWorldOpaqueInputRoute(profileFrame);
    }

    if (nativeCutover)
    {
        LLPipeline::sUseOcclusion = 0;
    }

    assertInitialized();
    sVolumeSAFrame = 0.f; //ZK LBG

    LL_PUSH_CALLSTACKS();

#if LL_WINDOWS
    const bool postPeriodicSample = ordinaryNativeWorldOpaque && sPeriodicStateSortSample.active;
#else
    constexpr bool postPeriodicSample = false;
#endif
    const auto postPeriodicNow = [postPeriodicSample]() noexcept {
        return postPeriodicSample ? PostSortClock::now() : PostSortClock::time_point{};
    };
    const auto psT0 = postPeriodicNow();
    auto psT1 = psT0;
    auto psT2 = psT0;

    if (!gCubeSnapshot)
    {
        if (firedodoIsNativeD3D12FullCutoverActive() &&
            !sShadowRender &&
            (firedodo_directional_shadow_capture::activeFrame == nullptr))
        {
            if (!sRenderingHUDs && sFiredodoLastUpdateGeomMeshNotifyFrame != gFrameCount)
            {
                sFiredodoLastUpdateGeomMeshNotifyFrame = gFrameCount;
                gMeshRepo.notifyLoadedMeshes();
            }
            if (!mBuildQ1.empty())
            {
                const auto* skyWithoutLegacyGeometry = firedodoSkyWithoutLegacyGeometry(camera, nativeSkyQueue, true);
                LLTimer post_sort_geom_timer;
                const bool budget_mbuildq1 =
                    !gSnapshot && !sRenderingHUDs && (firedodo_directional_shadow_capture::activeFrame == nullptr);
                const F32 kMaxPostSortGeomSec = budget_mbuildq1
                    ? llmin(0.0008f, getD3D12RemainingRebuildBudgetSec())
                    : 0.002f;
                bool did_rebuild_since_timer_check = false;
                U32 skipped_since_timer_check = 0u;
                auto process_postsort_drawable = [this, &camera, &cullOutput, proof, skyWithoutLegacyGeometry,
                    &did_rebuild_since_timer_check, &skipped_since_timer_check](
                    LLPointer<LLDrawable>& drawablep, bool urgent_only) -> bool
                {
                    if (!drawablep || drawablep->isDead() || !drawablep->isState(LLDrawable::IN_REBUILD_Q))
                    {
                        return true;
                    }
                    if (!drawablep->isState(LLDrawable::REBUILD_ALL | LLDrawable::REBUILD_RIGGED) && !drawablep->isUnload())
                    {
                        drawablep->clearState(LLDrawable::IN_REBUILD_Q);
                        return true;
                    }
                    // Native culling can omit this sky even when a rebuild arrives after the early queue.
                    if (drawablep.get() == skyWithoutLegacyGeometry && !drawablep->isUnload())
                    {
                        updateDrawableGeom(drawablep, skyWithoutLegacyGeometry, true);
                        drawablep->clearState(LLDrawable::IN_REBUILD_Q);
                        return true;
                    }
                    LLSpatialGroup* old_group = drawablep->getSpatialGroup();
                    const U32 dtype = drawablep->getRenderType();
                    const bool is_particle_drawable =
                        (dtype == LLPipeline::RENDER_TYPE_PARTICLES ||
                         dtype == LLPipeline::RENDER_TYPE_HUD_PARTICLES);
                    const bool is_hud_drawable =
                        (drawablep->getVObj() && drawablep->getVObj()->isHUDAttachment()) ||
                        (dtype == LLPipeline::RENDER_TYPE_HUD_PARTICLES) ||
                        (old_group && !old_group->isDead() && old_group->isHUDGroup());
                    if (sRenderingHUDs != is_hud_drawable)
                    {
                        ++skipped_since_timer_check;
                        return false;
                    }
                    const bool is_urgent_particle =
                        is_particle_drawable &&
                        (dtype == LLPipeline::RENDER_TYPE_HUD_PARTICLES ||
                         drawablep->isVisible() ||
                         !old_group ||
                         (!old_group->isDead() && (old_group->isVisible() || old_group->isRecentlyVisible())));
                    const bool is_self_urgent =
                        !is_hud_drawable && firedodoIsSelfOrSelfAttachmentDrawable(drawablep);
                    if (!sRenderingHUDs && !gHeadlessClient && !gSnapshot && !is_hud_drawable && !is_self_urgent)
                    {
                        const LLViewerObject* vobj = drawablep->getVObj();
                        if (vobj && vobj->isAttachment() && !vobj->isHUDAttachment())
                        {
                            const LLVOAvatar* av = firedodoResolveAttachmentOwningAvatar(vobj);
                            if (firedodoIsSettledD3D12SuppressedAvatar(av) ||
                                firedodoIsDistantCloudGatedThisFrame(av))
                            {
                                sDeferredSuppressedBuildQ1.push_back(std::move(drawablep));
                                return true;
                            }
                        }
                    }
                    if (urgent_only && !is_hud_drawable && !is_urgent_particle && !is_self_urgent)
                    {
                        ++skipped_since_timer_check;
                        return false;
                    }
                    const bool is_visible_or_active =
                        is_hud_drawable ||
                        is_urgent_particle ||
                        is_self_urgent ||
                        drawablep->isVisible() ||
                        (old_group && !old_group->isDead() && old_group->isVisible());
                    if (!is_visible_or_active)
                    {
                        ++skipped_since_timer_check;
                        return false;
                    }
                    if (drawablep->isUnload())
                    {
                        drawablep->unload();
                        drawablep->clearState(LLDrawable::FOR_UNLOAD);
                    }
                    const bool watched = !urgent_only && proof && drawablep.get() == proof->watchedDrawable;
                    if (watched)
                    {
                        ++proof->sample.watchedRebuilds;
                        proof->sample.watchedOldGroup = old_group;
                    }
                    did_rebuild_since_timer_check = true;
                    if (!updateDrawableGeom(drawablep, skyWithoutLegacyGeometry, true))
                    {
                        return false;
                    }
                    LLSpatialGroup* new_group = drawablep->getSpatialGroup();
                    if (new_group && !new_group->isDead())
                    {
                        if (!new_group->isVisible())
                        {
                            new_group->setVisible();
                            if (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && !gCubeSnapshot)
                            {
                                new_group->updateDistance(camera);
                            }
                            if (cullOutput && new_group->getSpatialPartition())
                            {
                                if (!new_group->getSpatialPartition()->mRenderByGroup)
                                {
                                    cullOutput->pushDrawableGroup(new_group);
                                    if (proof) ++proof->sample.lateDrawableGroups;
                                    if (watched)
                                    {
                                        ++proof->sample.watchedDrawableAppends;
                                        proof->sample.watchedLateGroup = new_group;
                                    }
                                }
                                else
                                {
                                    cullOutput->pushVisibleGroup(new_group);
                                    if (proof) ++proof->sample.lateVisibleGroups;
                                    if (watched)
                                    {
                                        ++proof->sample.watchedVisibleAppends;
                                        proof->sample.watchedLateGroup = new_group;
                                    }
                                }
                            }
                        }
                        if (new_group != old_group)
                        {
                            new_group->rebuildMesh();
                        }
                    }
                    drawablep->clearState(LLDrawable::IN_REBUILD_Q);
                    return true;
                };
                if (!sRenderingHUDs && !sUrgentSelfBuildQ.empty())
                {
                    std::vector<LLPointer<LLDrawable>> pendingSelfPost;
                    pendingSelfPost.swap(sUrgentSelfBuildQ);
                    for (LLPointer<LLDrawable>& urgentDrawablep : pendingSelfPost)
                    {
                        if (!process_postsort_drawable(urgentDrawablep, true))
                        {
                            if (urgentDrawablep && !urgentDrawablep->isDead() &&
                                urgentDrawablep->isState(LLDrawable::IN_REBUILD_Q))
                            {
                                firedodoQueueUrgentSelfBuildDrawable(urgentDrawablep);
                            }
                        }
                    }
                }
                const std::size_t initial_q_size = mBuildQ1.size();
                std::size_t visited_in_main_pass = 0u;
                firedodo_frame_work::processQueue(mBuildQ1,
                    [&process_postsort_drawable, &visited_in_main_pass](const LLPointer<LLDrawable>& queued)
                    {
                        ++visited_in_main_pass;
                        LLPointer<LLDrawable> drawablep = queued;
                        return process_postsort_drawable(drawablep, false);
                    },
                    [&] {
                        if (!budget_mbuildq1) return false;
                        if (!did_rebuild_since_timer_check && skipped_since_timer_check < 32u) return false;
                        did_rebuild_since_timer_check = false;
                        skipped_since_timer_check = 0u;
                        return post_sort_geom_timer.getElapsedTimeF32().value() >= kMaxPostSortGeomSec;
                    });
                if (budget_mbuildq1 && !mBuildQ1.empty() && visited_in_main_pass < initial_q_size)
                {
                    std::size_t remaining_unvisited = initial_q_size - visited_in_main_pass;
                    U32 urgent_scanned_since_check = 0u;
                    const F32 kMaxPostSortUrgentSec = kMaxPostSortGeomSec + 0.0015f;
                    LLDrawable::drawable_list_t retained_prefix;
                    LLDrawable::drawable_list_t discarded_prefix;
                    while (!mBuildQ1.empty() && remaining_unvisited > 0u)
                    {
                        --remaining_unvisited;
                        auto it = mBuildQ1.begin();
                        LLPointer<LLDrawable> drawablep = *it;
                        if (process_postsort_drawable(drawablep, true))
                        {
                            discarded_prefix.splice(discarded_prefix.end(), mBuildQ1, it);
                            if (post_sort_geom_timer.getElapsedTimeF32().value() >= kMaxPostSortUrgentSec)
                            {
                                break;
                            }
                            continue;
                        }
                        retained_prefix.splice(retained_prefix.end(), mBuildQ1, it);
                        if (++urgent_scanned_since_check >= 64u)
                        {
                            urgent_scanned_since_check = 0u;
                            if (post_sort_geom_timer.getElapsedTimeF32().value() >= kMaxPostSortUrgentSec)
                            {
                                break;
                            }
                        }
                    }
                    if (!retained_prefix.empty())
                    {
                        mBuildQ1.splice(mBuildQ1.begin(), retained_prefix);
                    }
                }
                if (budget_mbuildq1)
                {
                    addD3D12SpentRebuildTimeSec(post_sort_geom_timer.getElapsedTimeF32().value());
                }
            }
        }

        psT1 = postPeriodicNow();
        // rebuild drawable geometry
        if (firedodo_directional_shadow_capture::activeFrame == nullptr &&
            (!firedodoIsNativeD3D12FullCutoverActive() || !sShadowRender))
        {
            const bool track_drawable_groups_budget =
                firedodoIsNativeD3D12FullCutoverActive() && !gSnapshot && !sRenderingHUDs;
            const bool drawable_groups_budget_opt =
                track_drawable_groups_budget && firedodoStateSortBudgetOptEnabled();
            const LLSpatialGroup* drawable_groups_hover =
                drawable_groups_budget_opt ? firedodoGetCurrentHoverSpatialGroup() : nullptr;
            const U32 drawable_groups_frame = static_cast<U32>(LLFrameTimer::getFrameCount());
            size_t drawable_groups_rebuilt = 0;
            for (LLCullResult::sg_iterator i = cullOutput->beginDrawableGroups(); i != cullOutput->endDrawableGroups(); ++i)
            {
                LLSpatialGroup *group = *i;
                if (group->isDead())
                {
                    continue;
                }
                if (!sUseOcclusion || !group->isOcclusionState(LLSpatialGroup::OCCLUDED))
                {
                    if (track_drawable_groups_budget && !group->isHUDGroup())
                    {
                        if (group->hasState(LLSpatialGroup::GEOM_DIRTY))
                        {
                            if (firedodoIsSuppressedImpostorBridgeGroup(group))
                            {
                                markRebuild(group);
                                continue;
                            }
                            const F32 spentNow = getD3D12SpentRebuildTimeSec();
                            if (drawable_groups_budget_opt && spentNow >= 0.006f)
                            {
                                markRebuild(group);
                                continue;
                            }
                            if (getD3D12RemainingRebuildBudgetSec() <= 0.0f)
                            {
                                const size_t maxCap = (drawable_groups_budget_opt && spentNow >= 0.004f) ? 1u : 2u;
                                if (drawable_groups_rebuilt >= maxCap)
                                {
                                    markRebuild(group);
                                    continue;
                                }
                                size_t min_rebuilds = maxCap;
                                if (drawable_groups_budget_opt && drawable_groups_rebuilt >= 1u)
                                {
                                    const auto throttle_in = firedodoBuildStateSortGroupThrottleInput(
                                        group, drawable_groups_frame, drawable_groups_hover, 32.0f);
                                    if (!firedodo_step2a_cache::isPriorityRebuildGroupUrgent(throttle_in, 32.0f))
                                    {
                                        min_rebuilds = 1u;
                                    }
                                }
                                if (drawable_groups_rebuilt >= min_rebuilds)
                                {
                                    markRebuild(group);
                                    continue;
                                }
                            }
                            LLTimer drawable_group_timer;
                            group->rebuildGeom();
                            addD3D12SpentRebuildTimeSec(drawable_group_timer.getElapsedTimeF32().value());
                            ++drawable_groups_rebuilt;
                        }
                    }
                    else
                    {
                        group->rebuildGeom();
                    }
                }
            }
        }
        LL_PUSH_CALLSTACKS();
        // rebuild groups
        cullOutput->assertDrawMapsEmpty();

        psT2 = postPeriodicNow();
        if (!sShadowRender && (firedodo_directional_shadow_capture::activeFrame == nullptr))
        {
            rebuildPriorityGroups();
        }
    }
    const auto psT3 = postPeriodicNow();

    LL_PUSH_CALLSTACKS();

    // build render map
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("build render map");
        extern bool firedodoShouldCullDistantSubPixelDrawInfo(
            const LLDrawInfo* info, const F32 camOrigin[3], F32 pixelAngleSq) noexcept;
        const bool d3d12SubPixelDrawCull =
            !sShadowRender && !sReflectionRender && !sImpostorRender && !sRenderingHUDs &&
            !gSnapshot && !gCubeSnapshot &&
            (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD) &&
            firedodoIsNativeD3D12FullCutoverActive();
        const bool skipPostSortShadowRebuild =
            sShadowRender || (firedodo_directional_shadow_capture::activeFrame != nullptr);
        const bool useD3D12PostSortRebuildBudget =
            firedodoIsNativeD3D12FullCutoverActive() && !gCubeSnapshot && !gSnapshot && !sRenderingHUDs &&
            !skipPostSortShadowRebuild;
        const bool suppressD3D12Avatar3DDraws =
            firedodoIsNativeD3D12ZeroGlModeActive() && !sImpostorRender && !sRenderingHUDs && !gCubeSnapshot;
        const LLVector3 camOriginVec = camera.getOrigin();
        const F32 camOriginArr[3] = {camOriginVec.mV[0], camOriginVec.mV[1], camOriginVec.mV[2]};
        const F32 pixelAngleSq = LLDrawable::sCurPixelAngle * LLDrawable::sCurPixelAngle;
        size_t visible_postsort_groups_rebuilt = 0;
        F32 visible_postsort_particle_sec = 0.0f;
        const LLVOAvatar* lastCheckedDrawAv = nullptr;
        bool lastCheckedDrawAvSuppressed = false;
        const auto visibleGroupPassBegin = profileInputs ? PostSortClock::now() : PostSortClock::time_point{};
    for (LLCullResult::sg_iterator i = cullOutput->beginVisibleGroups(); i != cullOutput->endVisibleGroups(); ++i)
    {
        LLSpatialGroup *group = *i;

        if (group->isDead())
        {
            continue;
        }

        if ((sUseOcclusion && group->isOcclusionState(LLSpatialGroup::OCCLUDED)) ||
            (RenderAutoHideSurfaceAreaLimit > 0.f &&
             group->mSurfaceArea > RenderAutoHideSurfaceAreaLimit * llmax(group->mObjectBoxSize, 10.f)))
        {
            continue;
        }

        const LLSpatialPartition* groupPart = group->getSpatialPartition();
        const U32 groupPartType = groupPart ? groupPart->mPartitionType : LLViewerRegion::PARTITION_NONE;
        if (suppressD3D12Avatar3DDraws &&
            groupPartType == LLViewerRegion::PARTITION_BRIDGE &&
            firedodoIsSuppressedImpostorBridgeGroup(group))
        {
            continue;
        }
        const bool isParticleGroup =
            (groupPartType == LLViewerRegion::PARTITION_PARTICLE ||
             groupPartType == LLViewerRegion::PARTITION_HUD_PARTICLE);

        bool rebuiltInPostSort = false;
        if (isParticleGroup && group->hasState(LLSpatialGroup::GEOM_DIRTY) && !gCubeSnapshot)
        {
            const bool urgentParticle =
                (groupPartType == LLViewerRegion::PARTITION_HUD_PARTICLE) || group->mDrawMap.empty();
            if (!useD3D12PostSortRebuildBudget || urgentParticle || visible_postsort_particle_sec < 0.00035f)
            {
                LLTimer particle_rebuild_timer;
                group->rebuildGeom();
                rebuiltInPostSort = true;
                if (useD3D12PostSortRebuildBudget && !urgentParticle)
                {
                    visible_postsort_particle_sec += particle_rebuild_timer.getElapsedTimeF32().value();
                }
            }
            else
            {
                markRebuild(group);
            }
        }
        else if (!skipPostSortShadowRebuild &&
                 (group->hasState(LLSpatialGroup::NEW_DRAWINFO) || group->mDrawMap.empty()) &&
                 group->hasState(LLSpatialGroup::GEOM_DIRTY) && !gCubeSnapshot)
        {  // no way this group is going to be drawable without a rebuild
            const bool postSortBudgetTight =
                useD3D12PostSortRebuildBudget && firedodoStateSortBudgetOptEnabled() &&
                getD3D12RemainingRebuildBudgetSec() <= 0.0f;
            const bool isNearVisibleGroup =
                !std::isfinite(group->mDistance) || group->mDistance <= 32.0f;
            const size_t visPostCap = postSortBudgetTight
                ? ((group->mDrawMap.empty() ||
                    (isNearVisibleGroup && getD3D12SpentRebuildTimeSec() < 0.0020f))
                       ? 1u
                       : 0u)
                : ((useD3D12PostSortRebuildBudget && firedodoStateSortBudgetOptEnabled() &&
                    getD3D12SpentRebuildTimeSec() >= 0.0025f)
                       ? 1u
                       : 2u);
            if (useD3D12PostSortRebuildBudget && firedodoIsSuppressedImpostorBridgeGroup(group))
            {
                markRebuild(group);
            }
            else if (!useD3D12PostSortRebuildBudget ||
                group->isHUDGroup() ||
                visible_postsort_groups_rebuilt < visPostCap ||
                getD3D12RemainingRebuildBudgetSec() > 0.0f ||
                getD3D12SpentRebuildTimeSec() <= 0.0f)
            {
                LLTimer post_sort_group_timer;
                group->rebuildGeom();
                rebuiltInPostSort = true;
                if (useD3D12PostSortRebuildBudget && !group->isHUDGroup())
                {
                    addD3D12SpentRebuildTimeSec(post_sort_group_timer.getElapsedTimeF32().value());
                    ++visible_postsort_groups_rebuilt;
                }
            }
            else
            {
                markRebuild(group);
            }
        }

        const bool checkSubPixelDraws = d3d12SubPixelDrawCull &&
            (groupPartType == LLViewerRegion::PARTITION_VOLUME ||
             groupPartType == LLViewerRegion::PARTITION_BRIDGE ||
             groupPartType == LLViewerRegion::PARTITION_GRASS) &&
            (group->mDistance + group->mRadius > 32.0f);
        bool acceptedRiggedAlpha = false;

        // Rebuild and alpha-group collection are interleaved with map construction.
        // Time the nested map traversal once per group, outside the per-draw loop.
        const auto renderMapBuildBegin = profileInputs ? PostSortClock::now() : PostSortClock::time_point{};
        for (LLSpatialGroup::draw_map_t::iterator j = group->mDrawMap.begin(); j != group->mDrawMap.end(); ++j)
        {
            LLSpatialGroup::drawmap_elem_t &src_vec = j->second;
            if (!hasRenderType(j->first))
            {
                continue;
            }
            FiredodoHudGltfInputs::Draws* hudGltfPass = nullptr;
            if (hudGltfInputs)
            {
                if (j->first == LLRenderPass::PASS_GLTF_PBR)
                {
                    hudGltfPass = &hudGltfInputs->opaque;
                }
                else if (j->first == LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK)
                {
                    hudGltfPass = &hudGltfInputs->mask;
                }
            }
            const auto glowPassIndex = LLCullResult::worldGlowPassIndex(j->first);
            const bool isGlowPass = glowPassIndex < LLCullResult::WORLD_GLOW_PASSES.size();
            const bool nativeGlowPass = useNativeWorldGlowInputs && isGlowPass;
            const bool nativeOpaquePass = useNativeWorldOpaqueInputs && j->first == LLRenderPass::PASS_GLTF_PBR;
            const auto classicInputIndex = LLCullResult::worldClassicInputIndexForPass(j->first);
            const bool nativeClassicPass =
                classicInputIndex < worldClassicPassCount && useNativeWorldClassicInputs[classicInputIndex];
            const bool morphFullbrightPass = morphInputs && j->first == LLRenderPass::PASS_FULLBRIGHT;
            const bool morphFullbrightMaskPass = morphInputs && j->first == LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK;
            const bool morphFullbrightRiggedMaskPass =
                morphInputs && j->first == LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED;
            const bool ownMorphFullbright = morphFullbrightPass && morphInputs->owns;
            const bool ownMorphFullbrightMask = morphFullbrightMaskPass && morphInputs->ownsMask;
            const bool ownMorphFullbrightRiggedMask = morphFullbrightRiggedMaskPass && morphInputs->ownsRiggedMask;
            auto* riggedMorphProof = morphFullbrightRiggedMaskPass ? morphInputs->riggedMaskProof : nullptr;
            auto* morphProof = morphFullbrightPass ? morphInputs->proof :
                (morphFullbrightMaskPass ? morphInputs->maskProof : (riggedMorphProof ? &riggedMorphProof->route : nullptr));
            const bool nativeInvisiblePass = useNativeWorldInvisibleInputs && j->first == LLRenderPass::PASS_INVISIBLE;
            const bool omitHudGltfMap = hudGltfPass && hudGltfInputs->ownsGeometry;
            constexpr auto redundantPassCount = LLCullResult::WORLD_REDUNDANT_FLAT_PASSES.size();
            const auto redundantPassIndex = (retireRedundantFlatMaps || observeRedundantFlatMaps)
                ? LLCullResult::worldRedundantFlatPassIndex(j->first) : redundantPassCount;
            const bool omitFlatDrawInfo = retireRedundantFlatMaps && redundantPassIndex < redundantPassCount;
            const bool countEligibleFlatDraw = observeRedundantFlatMaps && redundantPassIndex < redundantPassCount;

            for (LLSpatialGroup::drawmap_elem_t::iterator k = src_vec.begin(); k != src_vec.end(); ++k)
            {
                LLDrawInfo *info = *k;
                if (suppressD3D12Avatar3DDraws && info)
                {
                    const LLVOAvatar* drawAv = info->mAvatar.get();
                    if (drawAv)
                    {
                        if (drawAv != lastCheckedDrawAv)
                        {
                            lastCheckedDrawAv = drawAv;
                            lastCheckedDrawAvSuppressed =
                                firedodoIsSettledD3D12SuppressedAvatar(drawAv) ||
                                firedodoIsDistantCloudGatedThisFrame(drawAv);
                        }
                        if (lastCheckedDrawAvSuppressed)
                        {
                            continue;
                        }
                    }
                }
                if (checkSubPixelDraws && !isGlowPass)
                {
                    const bool exemptAdditiveOrEmissive =
                        info &&
                        (info->mFullbright ||
                         info->mHasGlow ||
                         info->mDiffuseAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE ||
                         info->mBlendFuncDst == LLRender::BF_ONE ||
                         info->mBlendFuncSrc == LLRender::BF_ONE ||
                         info->mBlendFuncSrc == LLRender::BF_DEST_COLOR ||
                         info->mBlendFuncDst == LLRender::BF_SOURCE_COLOR ||
                         (info->mGLTFMaterial.notNull() &&
                          (info->mGLTFMaterial->mEmissiveColor.mV[0] > 0.01f ||
                           info->mGLTFMaterial->mEmissiveColor.mV[1] > 0.01f ||
                           info->mGLTFMaterial->mEmissiveColor.mV[2] > 0.01f ||
                           info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull())));
                    if (!exemptAdditiveOrEmissive &&
                        firedodoShouldCullDistantSubPixelDrawInfo(info, camOriginArr, pixelAngleSq))
                    {
                        continue;
                    }
                }

                if (countEligibleFlatDraw)
                {
                    opaqueInputResult.recordEligibleWorldRedundantFlatDraw(redundantPassIndex, info);
                }
                if (ownMorphFullbright)
                {
                    morphInputs->fullbright.emplace_back(info);
                }
                else if (ownMorphFullbrightMask)
                {
                    morphInputs->fullbrightMask.emplace_back(info);
                }
                else if (ownMorphFullbrightRiggedMask)
                {
                    morphInputs->fullbrightRiggedMask.emplace_back(info);
                }
                else if (nativeOpaquePass)
                {
                    opaqueInputResult.pushNativeWorldOpaqueInput(info);
                }
                else if (nativeInvisiblePass)
                {
                    opaqueInputResult.pushNativeWorldInvisibleInput(info);
                }
                else if (nativeGlowPass)
                {
                    opaqueInputResult.pushNativeWorldGlowInput(glowPassIndex, info);
                }
                else if (nativeClassicPass)
                {
                    opaqueInputResult.pushNativeWorldClassicInput(info, static_cast<WorldClassicInputKind>(classicInputIndex));
                }
                else if (!omitFlatDrawInfo && !omitHudGltfMap)
                {
                    cullOutput->pushDrawInfo(j->first, info);
                }
                if (morphProof)
                {
                    const bool owned = ownMorphFullbright || ownMorphFullbrightMask || ownMorphFullbrightRiggedMask;
                    ++(owned ? morphProof->ownedWrites : morphProof->legacyWrites);
                    appendWorldCullDigestValue(morphProof->orderedDigest, 1u);
                    appendWorldCullDigestValue(morphProof->orderedDigest, info->mStart);
                    appendWorldCullDigestValue(morphProof->orderedDigest, info->mEnd);
                    appendWorldCullDigestValue(morphProof->orderedDigest, info->mOffset);
                    appendWorldCullDigestValue(morphProof->orderedDigest, info->mCount);
                    if (morphFullbrightMaskPass || morphFullbrightRiggedMaskPass)
                    {
                        appendWorldCullDigestValue(morphProof->orderedDigest, std::bit_cast<U32>(info->mAlphaMaskCutoff));
                    }
                    if (riggedMorphProof)
                    {
                        if (riggedMorphProof->watches(*info)) ++riggedMorphProof->watchedEntries;
                        const U64 skinHash = info->mSkinInfo ? info->mSkinInfo->mHash : 0u;
                        appendWorldCullDigestValue(morphProof->orderedDigest, static_cast<U32>(skinHash));
                        appendWorldCullDigestValue(morphProof->orderedDigest, static_cast<U32>(skinHash >> 32u));
                    }
                    const auto appendTexture = [&](const LLViewerTexture* texture) {
                        appendWorldCullDigestValue(morphProof->orderedDigest, texture ? 1u : 0u);
                        if (texture)
                        {
                            for (const auto byte : texture->getID().mData)
                            {
                                appendWorldCullDigestValue(morphProof->orderedDigest, byte);
                            }
                        }
                    };
                    appendTexture(info->mTexture.get());
                    appendWorldCullDigestValue(morphProof->orderedDigest, static_cast<U32>(info->mTextureList.size()));
                    for (const auto& texture : info->mTextureList)
                    {
                        appendTexture(texture.get());
                    }
                }
                if (j->first == LLRenderPass::PASS_ALPHA_RIGGED)
                {
                    acceptedRiggedAlpha = true;
                }
                if (!sShadowRender && !sReflectionRender && !gCubeSnapshot)
                {
                    addTrianglesDrawn(info->mCount);
                }
                if (hudGltfPass)
                {
                    hudGltfPass->emplace_back(info);
                }
            }
        }
        if (profileInputs)
        {
            renderMapBuildDuration += PostSortClock::now() - renderMapBuildBegin;
            ++renderMapGroups;
        }

        if (hasRenderType(LLPipeline::RENDER_TYPE_PASS_ALPHA))
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("Collect Alpha groups");
            const auto alphaStart = profileAlphaPresence && !verifyAlphaPresence ? PostSortClock::now() : PostSortClock::time_point{};
            const bool hasAlpha = useUnriggedPresenceSlot
                ? group->getNativeGroupPassDraws(LLSpatialGroup::NativeGroupPass::Alpha) != nullptr
                : group->mDrawMap.find(LLRenderPass::PASS_ALPHA) != group->mDrawMap.end();
            if (profileAlphaPresence)
            {
                ++(useUnriggedPresenceSlot ? alphaPresence.slotChecks : alphaPresence.unriggedMapChecks);
            }
            if (verifyAlphaPresence)
            {
                const auto* slot = group->getNativeGroupPassDraws(LLSpatialGroup::NativeGroupPass::Alpha);
                const auto reference = group->mDrawMap.find(LLRenderPass::PASS_ALPHA);
                const auto* old = reference == group->mDrawMap.end() ? nullptr : &reference->second;
                ++alphaPresence.verified;
                if (slot != old || hasAlpha != (old != nullptr))
                {
                    ++alphaPresence.mismatches;
                }
                if (!old) ++alphaPresence.absent;
                else if (old->empty()) ++alphaPresence.empty;
                else
                {
                    for (const auto& draw : *old)
                    {
                        if (!draw || !draw->mCount || !draw->mVertexBuffer) continue;
                        ++(draw->mGLTFMaterial.notNull() ? alphaPresence.gltf : alphaPresence.classic);
                    }
                }
            }

            if (hasAlpha)
            {  // store alpha groups for sorting
                if (rebuiltInPostSort && LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && !gCubeSnapshot)
                {
                    LLSpatialBridge *bridge = group->getSpatialPartition()->asBridge();
                    if (bridge)
                    {
                        LLCamera trans_camera = bridge->transformCamera(camera);
                        group->updateDistance(trans_camera);
                    }
                    else
                    {
                        group->updateDistance(camera);
                    }
                }

                if (hasRenderType(LLDrawPool::POOL_ALPHA))
                {
                    if (profileAlphaPresence) ++alphaPresence.appended;
                    if (useNativeWorldAlphaGroups)
                    {
                        opaqueInputResult.pushNativeWorldAlphaGroup(group);
                    }
                    else
                    {
                        opaqueInputResult.pushAlphaGroup(group);
                    }
                }
            }

            const bool useAcceptedRigged = useRiggedPresenceFlag && suppressD3D12Avatar3DDraws;
            const bool hasRiggedAlpha = useAcceptedRigged
                ? acceptedRiggedAlpha
                : group->mDrawMap.find(LLRenderPass::PASS_ALPHA_RIGGED) != group->mDrawMap.end() &&
                    (!suppressD3D12Avatar3DDraws || acceptedRiggedAlpha);
            if (profileAlphaPresence)
            {
                ++(useAcceptedRigged ? alphaPresence.acceptedChecks : alphaPresence.riggedMapChecks);
            }
            if (verifyAlphaPresence)
            {
                const auto weighted = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_RIGGED);
                const bool referenceRigged = weighted != group->mDrawMap.end() &&
                    (!suppressD3D12Avatar3DDraws || acceptedRiggedAlpha);
                if (hasRiggedAlpha != referenceRigged) ++alphaPresence.mismatches;
                if (referenceRigged)
                {
                    for (const auto& draw : weighted->second)
                    {
                        if (draw && draw->mAvatar.notNull() && draw->mSkinInfo.notNull() &&
                            draw->mVertexBuffer && draw->mCount)
                        {
                            ++alphaPresence.weighted;
                        }
                    }
                }
                if (rebuiltInPostSort && (hasAlpha || hasRiggedAlpha)) ++alphaPresence.rebuilt;
            }

            if (hasRiggedAlpha)
            {  // store rigged alpha groups for LLDrawPoolAlpha prepass (skip distance update, rigged attachments use depth buffer)
                if (hasRenderType(LLDrawPool::POOL_ALPHA))
                {
                    if (profileAlphaPresence) ++alphaPresence.appendedRigged;
                    if (useNativeWorldRiggedAlphaGroups)
                    {
                        opaqueInputResult.pushNativeWorldAlphaGroup(group, WorldAlphaKind::Rigged);
                    }
                    else
                    {
                        opaqueInputResult.pushRiggedAlphaGroup(group);
                    }
                }
            }
            if (profileAlphaPresence && !verifyAlphaPresence)
            {
                alphaPresence.collection += PostSortClock::now() - alphaStart;
            }
        }
    }
        if (profileAlphaPresence)
        {
            LL_INFOS("Firedodo") << "D3D12PostSortAlphaPresence v=1 fields=viewerFrame,verify,slotChecks,unriggedMapChecks,"
                "acceptedChecks,riggedMapChecks,verified,mismatches,absent,empty,classic,gltf,weighted,rebuilt,appended,"
                "appendedRigged,collectionMs rows=" << worldAlphaFrame << ',' << static_cast<U32>(verifyAlphaPresence) << ','
                << alphaPresence.slotChecks << ',' << alphaPresence.unriggedMapChecks << ','
                << alphaPresence.acceptedChecks << ',' << alphaPresence.riggedMapChecks << ','
                << alphaPresence.verified << ',' << alphaPresence.mismatches << ','
                << alphaPresence.absent << ',' << alphaPresence.empty << ',' << alphaPresence.classic << ','
                << alphaPresence.gltf << ',' << alphaPresence.weighted << ',' << alphaPresence.rebuilt << ','
                << alphaPresence.appended << ',' << alphaPresence.appendedRigged << ','
                << PostSortMs(alphaPresence.collection).count() << LL_ENDL;
        }

        if (profileInputs)
        {
            visibleGroupPassDuration = PostSortClock::now() - visibleGroupPassBegin;
        }
    }
    const auto psT4 = postPeriodicNow();

    /*bool use_transform_feedback = gTransformPositionProgram.mProgramObject && !mMeshDirtyGroup.empty();

    if (use_transform_feedback)
    { //place a query around potential transform feedback code for synchronization
        mTransformFeedbackPrimitives = 0;

        if (!mMeshDirtyQueryObject)
        {
            glGenQueries(1, &mMeshDirtyQueryObject);
        }

        glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, mMeshDirtyQueryObject);
    }*/

    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("rebuild delayed upd groups");
    // pack vertex buffers for groups that chose to delay their updates
    if (sRenderingHUDs)
    {
        bool anyHudOrDeadMeshGroup = false;
        for (const auto& gPtr : mMeshDirtyGroup)
        {
            LLSpatialGroup* g = gPtr.get();
            if (!g || g->isDead() || g->isHUDGroup())
            {
                anyHudOrDeadMeshGroup = true;
                break;
            }
        }
        if (anyHudOrDeadMeshGroup)
        {
            LL_PROFILE_GPU_ZONE("rebuildMesh");
            LLSpatialGroup::sg_vector_t deferred_mesh_groups;
            for (LLSpatialGroup::sg_vector_t::iterator iter = mMeshDirtyGroup.begin(); iter != mMeshDirtyGroup.end(); ++iter)
            {
                LLSpatialGroup* group = *iter;
                if (!group || group->isDead())
                {
                    continue;
                }
                if (group->isHUDGroup())
                {
                    group->rebuildMesh();
                }
                else
                {
                    deferred_mesh_groups.push_back(group);
                }
            }
            mMeshDirtyGroup.swap(deferred_mesh_groups);
        }
    }
    else if (firedodoIsNativeD3D12FullCutoverActive() &&
             (sShadowRender || (firedodo_directional_shadow_capture::activeFrame != nullptr)))
    {
        // Defer delayed mesh group rebuilds out of directional/local shadow passes.
    }
    else if (firedodoIsNativeD3D12FullCutoverActive() && !gCubeSnapshot && !gSnapshot)
    {
        LL_PROFILE_GPU_ZONE("rebuildMesh");
        LLSpatialGroup::sg_vector_t deferred_mesh_groups;
        std::unordered_set<LLSpatialGroup*> seen_deferred;
        const bool mesh_budget_opt = firedodoStateSortBudgetOptEnabled();
        const LLSpatialGroup* mesh_hover_group =
            mesh_budget_opt ? firedodoGetCurrentHoverSpatialGroup() : nullptr;
        const U32 mesh_frame_num = static_cast<U32>(LLFrameTimer::getFrameCount());
        size_t mesh_groups_rebuilt = 0;
        size_t visible_mesh_groups_rebuilt = 0;
        for (LLSpatialGroup::sg_vector_t::iterator iter = mMeshDirtyGroup.begin(); iter != mMeshDirtyGroup.end(); ++iter)
        {
            LLSpatialGroup* group = *iter;
            if (!group || group->isDead())
            {
                continue;
            }
            if (!group->hasState(LLSpatialGroup::MESH_DIRTY))
            {
                continue;
            }
            if (group->hasState(LLSpatialGroup::GEOM_DIRTY))
            {
                if (seen_deferred.insert(group).second)
                {
                    deferred_mesh_groups.push_back(group);
                }
                continue;
            }
            const bool is_frustum_visible_mesh_group =
                group->isVisible() || group->isRecentlyVisible();
            if (!group->isHUDGroup() && getD3D12RemainingRebuildBudgetSec() <= 0.0f)
            {
                const F32 spentMeshNow = getD3D12SpentRebuildTimeSec();
                if (mesh_budget_opt && spentMeshNow >= 0.006f)
                {
                    if (seen_deferred.insert(group).second)
                    {
                        deferred_mesh_groups.push_back(group);
                    }
                    continue;
                }
                const bool defer_even_if_urgent =
                    (!is_frustum_visible_mesh_group || visible_mesh_groups_rebuilt >= 2u) &&
                    (mesh_groups_rebuilt >= 2u || (mesh_groups_rebuilt > 0u && spentMeshNow > 0.0f));
                if (defer_even_if_urgent)
                {
                    if (seen_deferred.insert(group).second)
                    {
                        deferred_mesh_groups.push_back(group);
                    }
                    continue;
                }
                bool mesh_group_urgent = true;
                if (mesh_budget_opt &&
                    ((!is_frustum_visible_mesh_group || visible_mesh_groups_rebuilt >= 1u) && mesh_groups_rebuilt >= 1u))
                {
                    const auto throttle_in =
                        firedodoBuildStateSortGroupThrottleInput(group, mesh_frame_num, mesh_hover_group, 32.0f);
                    mesh_group_urgent = firedodo_step2a_cache::isPriorityRebuildGroupUrgent(throttle_in, 32.0f);
                }
                const size_t min_vis_mesh = mesh_group_urgent ? 2u : 1u;
                const size_t min_tot_mesh = mesh_group_urgent ? 2u : 1u;
                if ((!is_frustum_visible_mesh_group || visible_mesh_groups_rebuilt >= min_vis_mesh) &&
                    (mesh_groups_rebuilt >= min_tot_mesh || (mesh_groups_rebuilt > 0u && getD3D12SpentRebuildTimeSec() > 0.0f)))
                {
                    if (seen_deferred.insert(group).second)
                    {
                        deferred_mesh_groups.push_back(group);
                    }
                    continue;
                }
            }
            LLTimer rebuild_mesh_timer;
            group->rebuildMesh();
            if (!group->isHUDGroup())
            {
                addD3D12SpentRebuildTimeSec(rebuild_mesh_timer.getElapsedTimeF32().value());
                ++mesh_groups_rebuilt;
                if (is_frustum_visible_mesh_group)
                {
                    ++visible_mesh_groups_rebuilt;
                }
            }
        }
        mMeshDirtyGroup.swap(deferred_mesh_groups);
    }
    else
    {
        LL_PROFILE_GPU_ZONE("rebuildMesh");
        for (LLSpatialGroup::sg_vector_t::iterator iter = mMeshDirtyGroup.begin(); iter != mMeshDirtyGroup.end(); ++iter)
        {
            (*iter)->rebuildMesh();
        }
        mMeshDirtyGroup.clear();
    }
    }
#if LL_WINDOWS
    if (postPeriodicSample)
    {
        const auto psT5 = postPeriodicNow();
        sPeriodicStateSortSample.pQ = PostSortMs(psT1 - psT0).count();
        sPeriodicStateSortSample.pDG = PostSortMs(psT2 - psT1).count();
        sPeriodicStateSortSample.pPrio = PostSortMs(psT3 - psT2).count();
        sPeriodicStateSortSample.pMap = PostSortMs(psT4 - psT3).count();
        sPeriodicStateSortSample.pMsh = PostSortMs(psT5 - psT4).count();
    }
#endif

    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("sort alpha groups");
    if (!sShadowRender && !(firedodoIsNativeD3D12ZeroGlModeActive() && !sRenderingHUDs && !gCubeSnapshot))
    {
        static bool sHasLastAlphaSortCamOrigin = false;
        static LLVector3 sLastAlphaSortCamOrigin;
        const LLVector3 curCamOrigin = camera.getOrigin();
        const bool isWorldMainPass =
            (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD) &&
            !sReflectionRender && !gCubeSnapshot;
        const bool camStationary =
            isWorldMainPass &&
            sHasLastAlphaSortCamOrigin &&
            ((curCamOrigin - sLastAlphaSortCamOrigin).lengthSquared() < (0.05f * 0.05f));
        if (!camStationary ||
            !std::is_sorted(cullOutput->beginAlphaGroups(), cullOutput->endAlphaGroups(), LLSpatialGroup::CompareDepthGreater()))
        {
            // order alpha groups by distance
            std::sort(cullOutput->beginAlphaGroups(), cullOutput->endAlphaGroups(), LLSpatialGroup::CompareDepthGreater());
            if (isWorldMainPass)
            {
                sLastAlphaSortCamOrigin = curCamOrigin;
                sHasLastAlphaSortCamOrigin = true;
            }
        }

        // order rigged alpha groups by avatar attachment order
        if (!std::is_sorted(cullOutput->beginRiggedAlphaGroups(), cullOutput->endRiggedAlphaGroups(), LLSpatialGroup::CompareRenderOrder()))
        {
            std::sort(cullOutput->beginRiggedAlphaGroups(), cullOutput->endRiggedAlphaGroups(), LLSpatialGroup::CompareRenderOrder());
        }
    }
    }

    LL_PUSH_CALLSTACKS();
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("beacon rendering flags");
    auto* const beaconInput = explicitResult ? explicitResult->getWorldBeaconFaces(LLFrameTimer::getFrameCount()) : nullptr;
    static const bool forceLegacyBeaconFaces = [] {
        const char* profile = std::getenv("FIREDODO_D3D12_PROFILE_WORLD_BEACON_FACES");
        const char* old = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_BEACON_FACES");
        return profile && std::strcmp(profile, "1") == 0 && old && std::strcmp(old, "1") == 0;
    }();
    if (beaconInput)
    {
        if (beaconInput->ready && !mHighlightFaces.empty())
        {
            explicitResult->restoreUnconsumedWorldBeaconFaces(beaconInput->viewerFrame, mHighlightFaces);
        }
        beaconInput->inheritedLegacyFaces = mHighlightFaces.size();
    }
    const bool ownBeaconFaces = beaconInput && !forceLegacyBeaconFaces && mHighlightFaces.empty();
    auto& highlightFaces = ownBeaconFaces ? beaconInput->faces : mHighlightFaces;
    const auto beforeBeaconFaces = highlightFaces.size();
    const auto visitBeaconDrawables = [&](auto render) {
        const auto visit = [&](LLDrawable* drawable) { render(drawable, highlightFaces); };
        if (ownBeaconFaces)
        {
            forAllDrawables(explicitResult->beginDrawableGroups(), explicitResult->endDrawableGroups(), visit);
            forAllDrawables(explicitResult->beginVisibleGroups(), explicitResult->endVisibleGroups(), visit);
        }
        else
        {
            forAllDrawables(sCull->beginDrawableGroups(), sCull->endDrawableGroups(), visit);
            forAllDrawables(sCull->beginVisibleGroups(), sCull->endVisibleGroups(), visit);
        }
    };
    // only render if the flag is set. The flag is only set if we are in edit mode or the toggle is set in the menus
    // <FS:Ansariel> Make beacons also show when beacons floater is closed.
    if (/*LLFloaterReg::instanceVisible("beacons") &&*/ !sShadowRender && !gCubeSnapshot)
    {
        if (sRenderScriptedTouchBeacons)
        {
            // Only show the beacon on the root object.
            visitBeaconDrawables(renderScriptedTouchBeacons);
        }
        else if (sRenderScriptedBeacons)
        {
            // Only show the beacon on the root object.
            visitBeaconDrawables(renderScriptedBeacons);
        }

        if (sRenderPhysicalBeacons)
        {
            // Only show the beacon on the root object.
            visitBeaconDrawables(renderPhysicalBeacons);
        }

        if (sRenderMOAPBeacons)
        {
            visitBeaconDrawables(renderMOAPBeacons);
        }

        if (sRenderParticleBeacons)
        {
            visitBeaconDrawables(renderParticleBeacons);
        }

        // If god mode, also show audio cues
        if (sRenderSoundBeacons && gAudiop)
        {
            // Walk all sound sources and render out beacons for them. Note, this isn't done in the ForAllVisibleDrawables function, because
            // some are not visible.
            LLAudioEngine::source_map::iterator iter;
            for (iter = gAudiop->mAllSources.begin(); iter != gAudiop->mAllSources.end(); ++iter)
            {
                LLAudioSource *sourcep = iter->second;

                LLVector3d pos_global = sourcep->getPositionGlobal();
                LLVector3  pos        = gAgent.getPosAgentFromGlobal(pos_global);
                if (gPipeline.sRenderBeacons)
                {
                    // pos += LLVector3(0.f, 0.f, 0.2f);
                    gObjectList.addDebugBeacon(pos, "", LLColor4(1.f, 1.f, 0.f, 0.5f), LLColor4(1.f, 1.f, 1.f, 0.5f), DebugBeaconLineWidth);
                }
            }
            // now deal with highlights for all those seeable sound sources
            visitBeaconDrawables(renderSoundHighlights);
        }

        // <FS:PP> FIRE-33085 Region corner markers
        if (sRenderRegionCornerBeacons)
        {
            LLViewerRegion* region = gAgent.getRegion();
            if (region)
            {
                LLVector3 origin = region->getOriginAgent();
                F32 width = region->getWidth();

                LLVector3 corner1 = origin; // Southwest
                LLVector3 corner2 = origin + LLVector3(width, 0, 0); // Southeast
                LLVector3 corner3 = origin + LLVector3(0, width, 0); // Northwest
                LLVector3 corner4 = origin + LLVector3(width, width, 0); // Northeast

                corner1.mV[VZ] = region->getLandHeightRegion(LLVector3(0, 0, 0));
                corner2.mV[VZ] = region->getLandHeightRegion(LLVector3(width, 0, 0));
                corner3.mV[VZ] = region->getLandHeightRegion(LLVector3(0, width, 0));
                corner4.mV[VZ] = region->getLandHeightRegion(LLVector3(width, width, 0));

                LLColor4 corner_color(1.0f, 1.0f, 0.0f, 0.8f);
                LLColor4 text_color(1.0f, 1.0f, 1.0f, 1.0f);

                gObjectList.addDebugBeacon(corner1, "SW", corner_color, text_color, DebugBeaconLineWidth);
                gObjectList.addDebugBeacon(corner2, "SE", corner_color, text_color, DebugBeaconLineWidth);
                gObjectList.addDebugBeacon(corner3, "NW", corner_color, text_color, DebugBeaconLineWidth);
                gObjectList.addDebugBeacon(corner4, "NE", corner_color, text_color, DebugBeaconLineWidth);
            }
        }
        // </FS:PP>

    }
    if (beaconInput)
    {
        const auto writes = highlightFaces.size() - beforeBeaconFaces;
        beaconInput->ready = ownBeaconFaces;
        (ownBeaconFaces ? beaconInput->explicitWrites : beaconInput->legacyWrites) += writes;
    }
    }
    LL_PUSH_CALLSTACKS();
    // If managing your telehub, draw beacons at telehub and currently selected spawnpoint.
    if (LLFloaterTelehub::renderBeacons() && !sShadowRender && !gCubeSnapshot)
    {
        LLFloaterTelehub::addBeacons();
    }

    if (!sShadowRender && !gCubeSnapshot)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("Render face highlights");
        mSelectedFaces.clear();

        bool tex_index_changed = false;
        if (!gNonInteractive && gFloaterTools)
        {
            LLRender::eTexIndex tex_index = sRenderHighlightTextureChannel;
            // <FS:Zi> switchable edit texture/materials panel
            //setRenderHighlightTextureChannel(gFloaterTools->getPanelFace()->getTextureChannelToEdit());
            setRenderHighlightTextureChannel(gFloaterTools->getTextureChannelToEdit());
            // </FS:Zi>
            tex_index_changed = sRenderHighlightTextureChannel != tex_index;
        }

        // Draw face highlights for selected faces.
        if (LLSelectMgr::getInstance()->getTEMode())
        {
            struct f : public LLSelectedTEFunctor
            {
                virtual bool apply(LLViewerObject *object, S32 te)
                {
                    if (object->mDrawable)
                    {
                        LLFace *facep = object->mDrawable->getFace(te);
                        if (facep)
                        {
                            gPipeline.mSelectedFaces.push_back(facep);
                        }
                    }
                    return true;
                }
            } func;
            LLSelectMgr::getInstance()->getSelection()->applyToTEs(&func);

            if (tex_index_changed)
            {
                // Rebuild geometry for all selected faces with PBR textures
                for (const LLFace* face : gPipeline.mSelectedFaces)
                {
                    if (const LLViewerObject* vobj = face->getViewerObject())
                    {
                        if (const LLTextureEntry* tep = vobj->getTE(face->getTEOffset()))
                        {
                            if (tep->getGLTFRenderMaterial())
                            {
                                gPipeline.markRebuild(face->getDrawable(), LLDrawable::REBUILD_VOLUME);
                            }
                        }
                    }
                }
            }
        }
    }

    LLVertexBuffer::flushBuffers();
    if (morphInputs)
    {
        morphInputs->ready = morphInputs->owns;
        morphInputs->maskReady = morphInputs->ownsMask;
        morphInputs->riggedMaskReady = morphInputs->ownsRiggedMask;
        if (auto* proof = morphInputs->riggedMaskProof)
        {
            proof->route.legacyFlatEntries = cullOutput->getRenderMapSize(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED);
        }
        if (morphInputs->maskProof)
        {
            morphInputs->maskProof->legacyFlatEntries = cullOutput->getRenderMapSize(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK);
        }
        if (morphInputs->proof)
        {
            morphInputs->proof->legacyFlatEntries = cullOutput->getRenderMapSize(LLRenderPass::PASS_FULLBRIGHT);
        }
    }
    // LLSpatialGroup::sNoDelete = false;
    LL_PUSH_CALLSTACKS();

    if (useNativeWorldOpaqueInputs)
    {
        // A prepared empty pass must still take the native reader for this result.
        opaqueInputResult.publishNativeWorldOpaqueInputs(LLFrameTimer::getFrameCount());
    }
    for (std::size_t i = 0; i < worldClassicPassCount; ++i)
    {
        if (useNativeWorldClassicInputs[i])
        {
            opaqueInputResult.publishNativeWorldClassicInput(worldClassicFrame, static_cast<WorldClassicInputKind>(i));
        }
    }
    if (useNativeWorldInvisibleInputs)
    {
        opaqueInputResult.publishNativeWorldInvisibleInputs(LLFrameTimer::getFrameCount());
    }
    if (useNativeWorldGlowInputs)
    {
        opaqueInputResult.publishNativeWorldGlowInputs(LLFrameTimer::getFrameCount());
    }
    if (useNativeWorldAlphaGroups)
    {
        // Ordinary Zero-GL preserves the admitted visible-group order for this handoff.
        // The legacy depth-sort is only used by other render scopes.
        opaqueInputResult.publishNativeWorldAlphaGroups(worldAlphaFrame);
    }
    if (useNativeWorldRiggedAlphaGroups)
    {
        opaqueInputResult.publishNativeWorldAlphaGroups(worldAlphaFrame, WorldAlphaKind::Rigged);
    }

    if (profileInputs)
    {
        const F64 postSortMs = PostSortMs(PostSortClock::now() - postSortBegin).count();
        lastProfiledFrame = profileFrame;
        // Count entries still published to the legacy render map after filtering.
        size_t renderMapEntries = 0;
        for (U32 pass = 0; pass < LLRenderPass::NUM_RENDER_TYPES; ++pass)
        {
            if (useNativeWorldOpaqueInputs && pass == LLRenderPass::PASS_GLTF_PBR)
            {
                continue;
            }
            renderMapEntries += cullOutput->getRenderMapSize(pass);
        }
        struct PostSortInputSample
        {
            U32 viewerFrame;
            F64 postSortMs;
            F64 visibleGroupPassMs;
            F64 renderMapBuildMs;
            U32 renderMapGroups;
            size_t renderMapEntries;
        };
        static thread_local std::array<PostSortInputSample, 16> samples{};
        static thread_local size_t sampleCount = 0;
        samples[sampleCount++] = {profileFrame, postSortMs, PostSortMs(visibleGroupPassDuration).count(),
            PostSortMs(renderMapBuildDuration).count(), renderMapGroups, renderMapEntries};
        if (sampleCount == samples.size())
        {
            std::ostringstream rows;
            rows.imbue(std::locale::classic());
            rows << std::fixed << std::setprecision(6);
            for (const auto& sample : samples)
            {
                rows << ' ' << sample.viewerFrame << ',' << sample.postSortMs << ',' << sample.visibleGroupPassMs
                     << ',' << sample.renderMapBuildMs << ',' << sample.renderMapGroups << ',' << sample.renderMapEntries;
            }
            LL_INFOS("Firedodo") << "D3D12PostSortInputs v=1 fields=viewerFrame,postSortMs,visibleGroupPassMs,"
                "renderMapBuildMs,renderMapGroups,renderMapEntries rows=" << rows.str() << LL_ENDL;
            sampleCount = 0;
        }
    }

    if (observeRedundantFlatMaps)
    {
        // Keep the sorted group witness outside the postSort timing intervals.
        const auto groups = opaqueInputResult.peekWorldAlphaGroups(LLFrameTimer::getFrameCount());
        const auto alpha = profileWorldAlphaGroups(LLRenderPass::PASS_ALPHA, groups.begin(), groups.end());
        const auto riggedGroups = opaqueInputResult.peekWorldAlphaGroups(worldAlphaFrame, WorldAlphaKind::Rigged);
        const auto riggedAlpha = profileWorldAlphaGroups(LLRenderPass::PASS_ALPHA_RIGGED, riggedGroups.begin(), riggedGroups.end());
        opaqueInputResult.finishWorldRedundantFlatMapProfile(sIndicesDrawnCount - indicesBeforePostSort, alpha, riggedAlpha);
    }

    if (proof)
    {
        auto& sample = proof->sample;
        sample.orderedGroupDigest = kWorldCullDigestOffset;
        sample.drawableGroups = appendWorldCullGroups(sample.orderedGroupDigest, 1u,
            cullOutput->beginDrawableGroups(), cullOutput->endDrawableGroups());
        sample.visibleGroups = appendWorldCullGroups(sample.orderedGroupDigest, 2u,
            cullOutput->beginVisibleGroups(), cullOutput->endVisibleGroups());
    }

}


void render_hud_elements()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI; //LL_RECORD_BLOCK_TIME(FTM_RENDER_UI);
    gPipeline.disableLights();

    LLGLSUIDefault gls_ui;

    //LLGLEnable stencil(GL_STENCIL_TEST);
    //glStencilFunc(GL_ALWAYS, 255, 0xFFFFFFFF);
    //glStencilMask(0xFFFFFFFF);
    //glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

    gUIProgram.bind();
    gGL.color4f(1, 1, 1, 1);
    LLGLDepthTest depth(GL_TRUE, GL_FALSE);

    if (!LLPipeline::sReflectionRender && gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
    {
        gViewerWindow->renderSelections(false, false, false); // For HUD version in render_ui_3d()

        // Draw the tracking overlays
        LLTracker::render3D();

        if (LLWorld::instanceExists())
        {
            // Show the property lines
            LLWorld::getInstance()->renderPropertyLines();
        }
        LLViewerParcelMgr::getInstance()->render();
        LLViewerParcelMgr::getInstance()->renderParcelCollision();
    }
    else if (gForceRenderLandFence)
    {
        // This is only set when not rendering the UI, for parcel snapshots
        LLViewerParcelMgr::getInstance()->render();
    }
    else if (gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_HUD))
    {
        LLHUDText::renderAllHUD();
    }

    gUIProgram.unbind();
}

static inline void bindHighlightProgram(LLGLSLShader& program)
{
    if ((LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_INTERFACE) > 0))
    {
        program.bind();
        gGL.diffuseColor4f(1, 1, 1, 0.5f);
    }
}

static inline void unbindHighlightProgram(LLGLSLShader& program)
{
    if (LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_INTERFACE) > 0)
    {
        program.unbind();
    }
}

void LLPipeline::renderSelectedFaces(const LLColor4& color)
{
    if (!mFaceSelectImagep)
    {
        mFaceSelectImagep = LLViewerTextureManager::getFetchedTexture(IMG_FACE_SELECT);
    }

    if (mFaceSelectImagep)
    {
        // Make sure the selection image gets downloaded and decoded
        mFaceSelectImagep->addTextureStats((F32)MAX_IMAGE_AREA);

        for (auto facep : mSelectedFaces)
        {
            if (!facep || !facep->getViewerObject())
            {
                LLSelectMgr::getInstance()->clearSelections();
                return;
            }
            if (!facep->getDrawable() || facep->getDrawable()->isDead())
            {
                LL_ERRS() << "Bad face on selection" << LL_ENDL;
                return;
            }

            facep->renderSelected(mFaceSelectImagep, color);
        }
    }
}

void LLPipeline::renderHighlights()
{
    if (mSelectedFaces.empty() && mHighlightFaces.empty())
    {
        return;
    }
#if !LL_WINDOWS
    if(firedodoActiveImpostorViewerCapture && hasRenderDebugFeatureMask(RENDER_DEBUG_FEATURE_SELECTED) &&
        (!mSelectedFaces.empty() || !mHighlightFaces.empty()))
        firedodoImpostorViewerUnsupported(1,"unrepresented-global-highlight-route");
#endif
    assertInitialized();

    // Draw 3D UI elements here (before we clear the Z buffer in POOL_HUD)
    // Render highlighted faces.
    LLGLSPipelineAlpha gls_pipeline_alpha;
    disableLights();

    if (hasRenderDebugFeatureMask(RENDER_DEBUG_FEATURE_SELECTED))
    {
        bindHighlightProgram(gHighlightProgram);

        if (sRenderHighlightTextureChannel == LLRender::DIFFUSE_MAP ||
            sRenderHighlightTextureChannel == LLRender::BASECOLOR_MAP ||
            sRenderHighlightTextureChannel == LLRender::METALLIC_ROUGHNESS_MAP ||
            sRenderHighlightTextureChannel == LLRender::GLTF_NORMAL_MAP ||
            sRenderHighlightTextureChannel == LLRender::EMISSIVE_MAP ||
            sRenderHighlightTextureChannel == LLRender::NUM_TEXTURE_CHANNELS)
        {
            static const LLColor4 highlight_selected_color(1.f, 1.f, 1.f, 0.5f);
            renderSelectedFaces(highlight_selected_color);
        }

        // Paint 'em red!
        static const LLColor4 highlight_face_color(1.f, 0.f, 0.f, 0.5f);
        for (auto facep : mHighlightFaces)
        {
            facep->renderSelected(LLViewerTexture::sNullImagep, highlight_face_color);
        }

        unbindHighlightProgram(gHighlightProgram);
    }

    // Contains a list of the faces of objects that are physical or
    // have touch-handlers.
    mHighlightFaces.clear();

    if (hasRenderDebugFeatureMask(RENDER_DEBUG_FEATURE_SELECTED))
    {
        if (sRenderHighlightTextureChannel == LLRender::NORMAL_MAP)
        {
            static const LLColor4 highlight_normal_color(1.0f, 0.5f, 0.5f, 0.5f);
            bindHighlightProgram(gHighlightNormalProgram);
            renderSelectedFaces(highlight_normal_color);
            unbindHighlightProgram(gHighlightNormalProgram);
        }
        else if (sRenderHighlightTextureChannel == LLRender::SPECULAR_MAP)
        {
            static const LLColor4 highlight_specular_color(0.0f, 0.3f, 1.0f, 0.8f);
            bindHighlightProgram(gHighlightSpecularProgram);
            renderSelectedFaces(highlight_specular_color);
            unbindHighlightProgram(gHighlightSpecularProgram);
        }
    }
}

//debug use
U32 LLPipeline::sCurRenderPoolType = 0 ;

bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
bool firedodoRecordNativeD3D12ShadowPass(const float* sunDir3f, const float* cameraOrigin3f, float nearClip, float farClip) noexcept;
bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height) noexcept;
bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height,
                                        const FiredodoCameraLateralProjection* camera_projection) noexcept;
void firedodoNoteRenderGeomPreHarvestMs(double ms) noexcept;
bool firedodoRecordNativeD3D12DeferredLightingAndPostPass(U32 width, U32 height) noexcept;

namespace
{
template <typename RTPack>
void resolveZeroGlSafeMainViewportExtent(const RTPack* rt, bool useDeferredScreen, U32& outW, U32& outH) noexcept
{
    U32 w = rt ? (rt->width > 0 ? rt->width : (useDeferredScreen ? rt->deferredScreen.getWidth() : rt->screen.getWidth())) : 0u;
    U32 h = rt ? (rt->height > 0 ? rt->height : (useDeferredScreen ? rt->deferredScreen.getHeight() : rt->screen.getHeight())) : 0u;
    if (gViewerWindow)
    {
        const S32 winW = gViewerWindow->getWindowWidthRaw();
        const S32 winH = gViewerWindow->getWindowHeightRaw();
        if (w > 0u && winW > 0)
        {
            w = std::min(w, static_cast<U32>(winW));
        }
        if (h > 0u && winH > 0)
        {
            h = std::min(h, static_cast<U32>(winH));
        }
    }
    if ((w == 0u || h == 0u) && gViewerWindow)
    {
        // In native D3D12 Zero-GL cutover, mWorldViewRectRaw may inset top/bottom UI bars
        // whereas the D3D12 world target/swapchain spans the full client window.
        if (firedodoIsNativeD3D12FullCutoverActive())
        {
            const S32 winW = gViewerWindow->getWindowWidthRaw();
            const S32 winH = gViewerWindow->getWindowHeightRaw();
            w = (winW > 0) ? static_cast<U32>(winW) : 0u;
            h = (winH > 0) ? static_cast<U32>(winH) : 0u;
        }
        if (w == 0u || h == 0u)
        {
            const S32 wvW = gViewerWindow->getWorldViewWidthRaw();
            const S32 wvH = gViewerWindow->getWorldViewHeightRaw();
            w = (wvW > 0) ? static_cast<U32>(wvW) : 0u;
            h = (wvH > 0) ? static_cast<U32>(wvH) : 0u;
        }
        if (w == 0u || h == 0u)
        {
            const S32 winW = gViewerWindow->getWindowWidthRaw();
            const S32 winH = gViewerWindow->getWindowHeightRaw();
            w = (winW > 0) ? static_cast<U32>(winW) : 0u;
            h = (winH > 0) ? static_cast<U32>(winH) : 0u;
        }
    }
    outW = (w > 0u) ? w : 1920u;
    outH = (h > 0u) ? h : 1080u;
}
} // namespace

#if LL_WINDOWS
namespace
{
thread_local FiredodoDeferredLightSetupProof* sDeferredLightSetupProof = nullptr;
}

U32 FiredodoDeferredLightSetupProof::nearbyLightCount(const LLPipeline& pipeline) noexcept
{
    return static_cast<U32>(pipeline.mNearbyLights.size());
}

bool FiredodoDeferredLightSetupProof::nearbyLightFade(
    const LLPipeline& pipeline, const LLDrawable* drawable, F32& fade) noexcept
{
    const auto light = std::find_if(pipeline.mNearbyLights.begin(), pipeline.mNearbyLights.end(),
        [drawable](const auto& row) { return row.drawable.get() == drawable; });
    if (light == pipeline.mNearbyLights.end())
    {
        return false;
    }
    fade = light->fade;
    return true;
}

FiredodoDeferredLightSetupProof* firedodoExchangeDeferredLightSetupProofForTest(
    FiredodoDeferredLightSetupProof* proof) noexcept
{
    auto* previous = sDeferredLightSetupProof;
    sDeferredLightSetupProof = proof;
    return previous;
}
#endif

void LLPipeline::renderGeomDeferred(LLCamera& camera, bool do_occlusion,
                                   const FiredodoCameraLateralProjection* camera_projection)
{
    renderGeomDeferred(camera, do_occlusion, camera_projection, nullptr);
}

void LLPipeline::renderGeomDeferred(LLCamera& camera, bool do_occlusion,
                                   const FiredodoCameraLateralProjection* camera_projection,
                                   const FiredodoFinalWorldGroups* final_world_groups)
{
    renderGeomDeferred(camera, do_occlusion, camera_projection, final_world_groups, nullptr);
}

void LLPipeline::renderGeomDeferred(LLCamera& camera, bool do_occlusion,
                                   const FiredodoCameraLateralProjection* camera_projection,
                                   [[maybe_unused]] const FiredodoFinalWorldGroups* final_world_groups,
                                   [[maybe_unused]] const FiredodoWorldEepLighting* eep_lighting)
{
    // Observe Once intent even when the Grass pool is absent or skipped.
    LLDrawPoolGrass::pollOnceDiagnostics();
    // Advisory only: enabled pools over-approximate visible draws and cannot
    // certify complete scene/material/UI coverage. No presentation decision.
    const bool collect_native_pools = &camera == LLViewerCamera::getInstance()
        && !sReflectionRender && !sShadowRender && !sRenderingHUDs && !gCubeSnapshot
        && FiredodoRenderBridge::getInstance().isD3D12NativePoolCollectionNeeded();
    firedodo_native::PoolInventory native_pools;
    if (collect_native_pools)
    {
        native_pools.frame = LLFrameTimer::getFrameCount();
        // No viewer-owned native session yet: epoch stays zero, never eligible.
    }
    LLAppViewer::instance()->pingMainloopTimeout("Pipeline:RenderGeomDeferred");
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_GEOMETRY);
    LL_PROFILE_GPU_ZONE("renderGeomDeferred");

    llassert(!sRenderingHUDs);

    struct ScopedDeferredWireframe
    {
        bool active = false;
        explicit ScopedDeferredWireframe(bool enable) noexcept : active(enable)
        {
            if (active)
            {
                firedodoPipelineSetPolygonWireframe(true);
            }
        }
        ~ScopedDeferredWireframe() noexcept
        {
            if (active)
            {
                firedodoPipelineSetPolygonWireframe(false);
            }
        }
    } scoped_deferred_wireframe(gUseWireframe);

    const bool nativeCutover = firedodoIsNativeD3D12FullCutoverActive();
    if (nativeCutover)
    {
        LLPipeline::sUseOcclusion = 0;
    }
    bool occlude = LLPipeline::sUseOcclusion > 1 && do_occlusion && !LLGLSLShader::sProfileEnabled;

#if LL_WINDOWS
    const auto tGeomPreStart = std::chrono::steady_clock::now();
    using LightSetupClock = std::chrono::steady_clock;
    auto* const lightProof = sDeferredLightSetupProof;
    const auto firstStart = lightProof ? LightSetupClock::now() : LightSetupClock::time_point{};
#endif
    setupHWLights();
#if LL_WINDOWS
    if (lightProof)
    {
        ++lightProof->firstCalls;
        lightProof->firstMs += std::chrono::duration<double, std::milli>(
            LightSetupClock::now() - firstStart).count();
    }
#endif

    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("deferred pools");

        LLGLEnable cull(GL_CULL_FACE);

#if LL_WINDOWS
        auto* const poolProof = lightProof && lightProof->profilePoolPrerender ? lightProof : nullptr;
        const bool retireUnusedPrerender = !collect_native_pools && &camera == LLViewerCamera::getInstance() &&
            firedodoCanUseFinalWorldGroups() && (!camera_projection || camera_projection->mainWorld) &&
            !(poolProof && poolProof->forceLegacyPoolPrerender);
#endif

        for (pool_set_t::iterator iter = mPools.begin(); iter != mPools.end(); ++iter)
        {
            LLDrawPool *poolp = *iter;
            const U32 poolType = poolp->getType();
            if (hasRenderType(poolType))
            {
                if (collect_native_pools)
                {
                    firedodo_native::observePool<LLDrawPool>(native_pools, poolType);
                }
#if LL_WINDOWS
                // These overrides only cache an unused per-pool GL shader level.
                const bool skip = retireUnusedPrerender && (poolType == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                    poolType == LLDrawPool::POOL_ALPHA_POST_WATER || poolType == LLDrawPool::POOL_MATERIALS);
                if (!skip) poolp->prerender();
                if (poolProof)
                {
                    using Lane = FiredodoDeferredLightSetupProof::PoolLane;
                    Lane lane = Lane::Count;
                    switch (poolType)
                    {
                    case LLDrawPool::POOL_ALPHA_PRE_WATER: lane = Lane::AlphaPre; break;
                    case LLDrawPool::POOL_ALPHA_POST_WATER: lane = Lane::AlphaPost; break;
                    case LLDrawPool::POOL_MATERIALS: lane = Lane::Materials; break;
                    case LLDrawPool::POOL_TERRAIN: lane = Lane::Terrain; break;
                    case LLDrawPool::POOL_WATER: lane = Lane::Water; break;
                    case LLDrawPool::POOL_AVATAR: lane = Lane::Avatar; break;
                    }
                    if (lane != Lane::Count)
                    {
                        auto& counts = skip ? poolProof->poolPrerenderSkipped : poolProof->poolPrerenderCalls;
                        ++counts[static_cast<std::size_t>(lane)];
                    }
                }
#else
                poolp->prerender();
#endif
            }
        }

        if (&camera == LLViewerCamera::getInstance()
            && !sReflectionRender && !sShadowRender && !sRenderingHUDs && !gCubeSnapshot)
        {
            LLPipeline::sUseOcclusion = 0;
            U32 gbufW = 1920u;
            U32 gbufH = 1080u;
            resolveZeroGlSafeMainViewportExtent(mRT, true, gbufW, gbufH);
#if LL_WINDOWS
            const bool ordinaryWorld = nativeCutover && (!camera_projection || camera_projection->mainWorld) &&
                !gSnapshot && !sImpostorRender && !CameraOffset &&
                LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD && mRT == &mMainRT &&
                !mHeroProbeManager.isRenderingPlanarMirror() &&
                firedodo_directional_shadow_capture::activeFrame == nullptr &&
                firedodoIsNativeD3D12ZeroGlModeActive();
            if (lightProof)
            {
                lightProof->ordinaryWorld = ordinaryWorld;
                lightProof->currentMainWorldProjection = camera_projection && camera_projection->mainWorld &&
                    camera_projection->publishRevision != 0u &&
                    camera_projection->publishRevision == get_current_projection_revision();
                lightProof->viewerFrame = LLFrameTimer::getFrameCount();
                lightProof->nearbyLights = static_cast<U32>(mNearbyLights.size());
            }
            // The first preparation already supplies sky and legacy render state. Keep both fade
            // updates whenever the old nearby-light list is populated, including in the native world.
            if (!ordinaryWorld || !mNearbyLights.empty() || (lightProof && lightProof->forceLegacy))
            {
                const auto secondStart = lightProof ? LightSetupClock::now() : LightSetupClock::time_point{};
                setupHWLights();
                if (lightProof)
                {
                    ++lightProof->secondCalls;
                    lightProof->secondMs += std::chrono::duration<double, std::milli>(
                        LightSetupClock::now() - secondStart).count();
                }
            }
#else
            setupHWLights();
#endif
#if LL_WINDOWS
            const auto* projection = camera_projection && mRT == &mMainRT &&
                LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
                (!camera_projection->mainWorld || (!gSnapshot && !sImpostorRender && !CameraOffset))
                ? camera_projection : nullptr;
            const auto* completedGroups =
                projection || !camera_projection || camera_projection->mainWorld ? final_world_groups : nullptr;
            const auto* eep = ordinaryWorld ? eep_lighting : nullptr;
            auto* const handoffProof = firedodoWorldLightHandoffProofForTest();
            if (handoffProof && handoffProof->forceLegacy)
            {
                std::vector<LLDrawable*> legacyLights;
                legacyLights.reserve(mLights.size());
                for (LLDrawable* light : mLights)
                {
                    if (light && !light->isDead())
                    {
                        legacyLights.push_back(light);
                        handoffProof->publishedDigest = firedodoHashWorldLightDrawable(handoffProof->publishedDigest, light);
                    }
                }
                ++handoffProof->legacyPublications;
                sLegacyWorldLightDrawablesForTest.swap(legacyLights);
                const FiredodoWorldLightInput input{{}, true};
                firedodoNoteRenderGeomPreHarvestMs(std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tGeomPreStart).count());
                (void)firedodoRecordNativeD3D12GBufferPass(gbufW, gbufH, projection, completedGroups, &input, eep);
                sLegacyWorldLightDrawablesForTest.swap(legacyLights);
                return;
            }

            // Keep the snapshot local across the synchronous harvest. Inline
            // storage avoids a per-frame allocation for the usual registry size.
            boost::container::small_vector<LLPointer<LLDrawable>, 128> registeredLights;
            registeredLights.reserve(mLights.size());
            for (const auto& light : mLights)
            {
                if (light && !light->isDead())
                {
                    registeredLights.push_back(light);
                }
            }
            if (handoffProof)
            {
                ++handoffProof->registeredPublications;
                for (const auto& light : registeredLights)
                {
                    handoffProof->publishedDigest = firedodoHashWorldLightDrawable(handoffProof->publishedDigest, light.get());
                }
            }
            const FiredodoWorldLightInput input{{registeredLights.data(), registeredLights.size()}};
            firedodoNoteRenderGeomPreHarvestMs(std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - tGeomPreStart).count());
            (void)firedodoRecordNativeD3D12GBufferPass(gbufW, gbufH, projection, completedGroups, &input, eep);
#else
            sFiredodoActiveLightDrawables.clear();
            sFiredodoActiveLightDrawables.reserve(mLights.size());
            for (LLDrawable* lightDrawable : mLights)
            {
                if (lightDrawable && !lightDrawable->isDead())
                {
                    sFiredodoActiveLightDrawables.push_back(lightDrawable);
                }
            }
            if (camera_projection && mRT == &mMainRT &&
                LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
                (!camera_projection->mainWorld || (!gSnapshot && !sImpostorRender && !CameraOffset)))
            {
                (void)firedodoRecordNativeD3D12GBufferPass(gbufW, gbufH, camera_projection);
            }
            else
            {
                (void)firedodoRecordNativeD3D12GBufferPass(gbufW, gbufH);
            }
            sFiredodoActiveLightDrawables.clear();
#endif
            return;
        }

        // Empty source families need actual enabled pool/map evidence. This
        // local actor never activates the default-only source queue.
        auto& environmentSource=firedodo_native::localProbeEnvironmentCapture();
        if(gCubeSnapshot && !sReflectionRender && !sShadowRender && !sRenderingHUDs && !sImpostorRender &&
            environmentSource.localMode && environmentSource.active())
        {
            bool terrain=false,trees=false,sky=false;
            for(auto* pool:mPools)
            {
                if(!hasRenderType(pool->getType()))continue;
                if(pool->getType()==LLDrawPool::POOL_WL_SKY)sky=true;
                if(!pool->isFacePool())continue;
                const auto& faces=static_cast<const LLFacePool*>(pool)->mDrawFace;
                if(pool->getType()==LLDrawPool::POOL_TERRAIN && !faces.empty())terrain=true;
                if(pool->getType()==LLDrawPool::POOL_TREE)
                    for(const auto* face:faces)if(face && face->getVertexBuffer()){trees=true;break;}
            }
            using namespace firedodo_native;
            if(!terrain)environmentSource.complete(ReflectionProbeSourcePass::Terrain);
            if(!trees)
            {auto& pass=environmentSource.localEnvironment.pass(ProbeEnvironmentFamily::Tree);pass.observed=pass.complete=true;}
            if(!hasRenderType(LLDrawPool::POOL_GRASS) ||
                beginRenderMap(LLRenderPass::PASS_GRASS)==endRenderMap(LLRenderPass::PASS_GRASS))
            {auto& pass=environmentSource.localEnvironment.pass(ProbeEnvironmentFamily::Grass);pass.observed=pass.complete=true;}
            if(!sky || !hasRenderType(RENDER_TYPE_SKY))
            {
                for(const auto family:{ReflectionProbeSourcePass::SkyDome,ReflectionProbeSourcePass::Sun,ReflectionProbeSourcePass::Moon})
                    environmentSource.complete(family);
                environmentSource.complete(ReflectionProbeSourcePass::Clouds,
                    environmentSource.scene()->observation.phase==ReflectionProbeSourcePhase::Direct);
            }
        }

        if (collect_native_pools)
        {
            // Face metadata after prerender; special pools may render other geometry.
            // Do not retain pointers or mistake mDrawFace for executed draw coverage.
            for (LLDrawPool* pool : mPools)
            {
                if (!hasRenderType(pool->getType())) continue;
                const bool face_pool = pool->isFacePool();
                firedodo_native::observeSpecialPool<LLDrawPool>(native_pools, pool->getType(), face_pool,
                    face_pool ? static_cast<LLFacePool*>(pool)->mDrawFace.size() : 0);
                if (!face_pool) continue;
                const auto& faces = static_cast<LLFacePool*>(pool)->mDrawFace;
                auto& output = native_pools.faces;
                ++output.pools;
                output.emptyPools += faces.empty();
                output.listed += faces.size();
                if (output.truncated) continue;
                for (const LLFace* face : faces)
                {
                    if (!output.observe(face != nullptr, face ? face->getIndicesCount() : 0,
                        face ? face->getGeomCount() : 0, face && face->getVertexBuffer())) break;
                }
            }
            // Candidate occurrences, not executed/unique draws. No map mutation.
            const auto observe_draw = [](firedodo_native::DrawInventory& output, const LLDrawInfo* info) {
                if (!info) return output.observe(nullptr);
                firedodo_native::DrawFacts facts;
                facts.indices = info->mCount;
                facts.textureSlots = static_cast<unsigned>(info->mTextureList.size());
                facts.shaderMask = info->mShaderMask;
                facts.alphaMode = info->mDiffuseAlphaMode;
                facts.vertexBuffer = info->mVertexBuffer.notNull();
                facts.pbr = info->mGLTFMaterial.notNull();
                facts.legacyMaterial = info->mMaterial.notNull();
                facts.normal = info->mNormalMap.notNull();
                facts.specular = info->mSpecularMap.notNull();
                facts.rigged = info->mAvatar.notNull() || info->mSkinInfo.notNull();
                facts.textureTransform = info->mTextureMatrix != nullptr;
                facts.normalTransform = info->mNormalMapMatrix != nullptr;
                facts.specularTransform = info->mSpecularMapMatrix != nullptr;
                return output.observe(&facts);
            };
            native_pools.draws.mapAvailable = sCull != nullptr;
            native_pools.alpha.available = sCull != nullptr;
            native_pools.alpha.enabled = hasRenderType(LLDrawPool::POOL_ALPHA);
            native_pools.alpha.draws.mapAvailable = sCull != nullptr;
            if (sCull)
            {
                for (U32 type = LLRenderPass::PASS_SIMPLE;
                     type < LLRenderPass::NUM_RENDER_TYPES && !native_pools.draws.truncated; ++type)
                {
                    if (!hasRenderType(type)) continue;
                    for (auto it = sCull->beginRenderMap(type); it != sCull->endRenderMap(type); ++it)
                    {
                        if (!observe_draw(native_pools.draws, *it)) break;
                    }
                }
                if (native_pools.alpha.enabled)
                {
                    for (unsigned rigged = 0; rigged < 2; ++rigged)
                    {
                        auto begin = rigged ? sCull->beginRiggedAlphaGroups() : sCull->beginAlphaGroups();
                        auto end = rigged ? sCull->endRiggedAlphaGroups() : sCull->endAlphaGroups();
                        for (auto it = begin; it != end; ++it)
                        {
                            auto& alpha = native_pools.alpha;
                            if (alpha.draws.truncated || alpha.groupsTruncated) break;
                            auto* group = *it;
                            auto* partition = group && !group->isDead() ? group->getSpatialPartition() : nullptr;
                            const bool particle = partition &&
                                (partition->mPartitionType == LLViewerRegion::PARTITION_PARTICLE ||
                                 partition->mPartitionType == LLViewerRegion::PARTITION_HUD_PARTICLE);
                            if (!alpha.observeGroup(partition != nullptr,
                                    partition && partition->mRenderByGroup, particle, rigged != 0)) continue;
                            // Deliberately no above/below-water or avatar filtering:
                            // these are candidates before the renderer's later tests.
                            const auto found = group->mDrawMap.find(rigged ?
                                LLRenderPass::PASS_ALPHA_RIGGED : LLRenderPass::PASS_ALPHA);
                            if (found == group->mDrawMap.end()) continue;
                            for (const auto& info : found->second)
                            {
                                if (!observe_draw(alpha.draws, info.get())) break;
                            }
                        }
                    }
                    if (native_pools.alpha.draws.candidates) native_pools.required |= firedodo_native::Alpha;
                    if (native_pools.alpha.particleGroups) native_pools.required |= firedodo_native::Particles;
                }
            }
            firedodo_native::mainViewPoolInventory() = native_pools;
            FiredodoRenderBridge::getInstance().pollNativeCloudDiagnostic();
            static LLCachedControl<bool> native_ngx_session_once(gSavedSettings,
                "RenderExperimentalD3D12NativeNGXSessionOnce", false);
            static LLCachedControl<bool> native_dlss_once(gSavedSettings,
                "RenderExperimentalD3D12NativeDLSSOnce", false);
            static LLCachedControl<bool> native_dlss_burst_once(gSavedSettings,
                "RenderExperimentalD3D12NativeDLSSBurstOnce", false);
            static LLCachedControl<bool> native_inventory_once(gSavedSettings,
                "RenderExperimentalD3D12NativeInventoryOnce", false);
            static LLCachedControl<bool> native_cloud_once(gSavedSettings,
                "RenderExperimentalD3D12NativeCloudOnce", false);
            static LLCachedControl<bool> native_cloud_burst_once(gSavedSettings,
                "RenderExperimentalD3D12NativeCloudBurstOnce", false);
            static LLCachedControl<bool> native_cloud_deferred_once(gSavedSettings,
                "RenderExperimentalD3D12NativeCloudDeferredOnce", false);
            static LLCachedControl<bool> native_cloud_scene_burst_once(gSavedSettings,
                "RenderExperimentalD3D12NativeCloudSceneBurstOnce", false);
            static LLCachedControl<bool> native_sky_haze_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyHazeOnce", false);
            static LLCachedControl<bool> native_sky_star_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyStarOnce", false);
            static LLCachedControl<bool> native_sky_star_deferred_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyStarDeferredOnce", false);
            static LLCachedControl<bool> native_sky_full_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyFullOnce", false);
            static LLCachedControl<bool> native_sky_dlss_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyDLSSOnce", false);
            static LLCachedControl<bool> native_sky_dlss_burst_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyDLSSBurstOnce", false);
            static LLCachedControl<bool> native_sky_dlss_present_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyDLSSPresentOnce", false);
            static LLCachedControl<bool> native_sky_reference_present_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyReferencePresentOnce", false);
            static LLCachedControl<bool> sky_gl_oracle_capture_once(gSavedSettings,
                "RenderExperimentalD3D12SkyGLOracleCaptureOnce", false);
            static LLCachedControl<bool> native_sky_dlss_present_burst_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyDLSSPresentBurstOnce", false);
            static LLCachedControl<bool> native_sky_dlss_present_sequence_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyDLSSPresentSequenceOnce", false);
            static LLCachedControl<bool> native_sky_terrain_dlss_present_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyTerrainDLSSPresentOnce", false);
            static LLCachedControl<bool> native_sky_terrain_tree_dlss_present_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyTerrainTreeDLSSPresentOnce", false);
            static LLCachedControl<bool> native_sky_terrain_tree_grass_dlss_present_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyTerrainTreeGrassDLSSPresentOnce", false);
            static LLCachedControl<bool> native_sky_terrain_tree_grass_water_dlss_present_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce", false);
            static LLCachedControl<bool> native_sky_terrain_vegetation_water_dlss_present_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyTerrainVegetationWaterDLSSPresentOnce", false);
            static LLCachedControl<bool> native_terrain_tree_scene_once(gSavedSettings,
                "RenderExperimentalD3D12NativeTerrainTreeSceneOnce", false);
            static LLCachedControl<bool> native_sky_body_capture_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyBodyCaptureOnce", false);
            static LLCachedControl<bool> native_sky_body_deferred_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyBodyDeferredOnce", false);
            static LLCachedControl<bool> native_sky_cloud_pair_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyCloudPairOnce", false);
            static LLCachedControl<bool> native_sky_cloud_pair_burst_once(gSavedSettings,
                "RenderExperimentalD3D12NativeSkyCloudPairBurstOnce", false);
            static U32 native_cloud_burst_remaining=0;
            static U32 native_cloud_scene_burst_remaining=0;
            static U32 native_sky_cloud_pair_burst_remaining=0;
            static U32 native_sky_dlss_burst_remaining=0;
            static U32 native_sky_dlss_present_burst_remaining=0;
            static U32 native_sky_dlss_present_sequence_remaining=0;
            // The oracle is one coordinated same-frame capture. Arm the
            // native 1:1 reference before sky recording; renderFinalize later
            // consumes the still-set oracle flag and captures the GL stages.
            const bool coordinated_sky_oracle=sky_gl_oracle_capture_once;
            bool coordinated_sky_terrain=false;
            if(native_sky_terrain_dlss_present_once ||
               native_sky_terrain_tree_dlss_present_once ||
               native_sky_terrain_tree_grass_dlss_present_once ||
               native_sky_terrain_tree_grass_water_dlss_present_once ||
               native_sky_terrain_vegetation_water_dlss_present_once)
            {
                const bool include_water=native_sky_terrain_tree_grass_water_dlss_present_once ||
                    native_sky_terrain_vegetation_water_dlss_present_once;
                const bool include_grass=native_sky_terrain_tree_grass_dlss_present_once || include_water;
                const bool include_tree=native_sky_terrain_tree_dlss_present_once || include_grass;
                gSavedSettings.setBOOL(
                    "RenderExperimentalD3D12NativeSkyTerrainDLSSPresentOnce",false);
                gSavedSettings.setBOOL(
                    "RenderExperimentalD3D12NativeSkyTerrainTreeDLSSPresentOnce",false);
                gSavedSettings.setBOOL(
                    "RenderExperimentalD3D12NativeSkyTerrainTreeGrassDLSSPresentOnce",false);
                gSavedSettings.setBOOL(
                    "RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce",false);
                gSavedSettings.setBOOL(
                    "RenderExperimentalD3D12NativeSkyTerrainVegetationWaterDLSSPresentOnce",false);
                coordinated_sky_terrain=FiredodoRenderBridge::getInstance().
                    armNativeTerrainSkyPresentation(include_tree,include_grass,include_water);
                if(!coordinated_sky_terrain) {
                    FiredodoRenderBridge::getInstance().cancelNativeImpostorSelfSceneRequest("self-scene-coordinated-arm-failed");
                    FiredodoRenderBridge::getInstance().cancelNativeImpostorWorldPreparation("world-warm-coordinated-arm-failed",true);
                }
                // The coordinated bridge request itself remains visible to
                // every eligible main-view tree pool in this frame. Do not
                // reuse the single-pool lighting one-shot here: independently
                // textured Linden trees must become separate ordered layers.
            }
            if(native_terrain_tree_scene_once)
            {
                gSavedSettings.setBOOL(
                    "RenderExperimentalD3D12NativeTerrainTreeSceneOnce",false);
                const U64 frame=LLFrameTimer::getFrameCount();
                if(FiredodoRenderBridge::getInstance().
                    armNativeTerrainTreeSceneDiagnostic(frame))
                {
                    // LLCachedControl observes these writes immediately. Both
                    // pool diagnostics therefore capture this same main-view
                    // frame before the combined owner runs in deferred lighting.
                    gSavedSettings.setBOOL(
                        "RenderExperimentalD3D12NativeTerrainLightingOnce",true);
                    gSavedSettings.setBOOL(
                        "RenderExperimentalD3D12NativeTreeLightingOnce",true);
                }
            }
            if(coordinated_sky_oracle && !native_sky_reference_present_once)
                gSavedSettings.setBOOL(
                    "RenderExperimentalD3D12NativeSkyReferencePresentOnce",true);
            if (native_ngx_session_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeNGXSessionOnce", false);
                FiredodoRenderBridge::getInstance().runNativeNGXSessionDiagnostic();
            }
            if (native_dlss_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeDLSSOnce", false);
                FiredodoRenderBridge::getInstance().runNativeNGXEvaluationDiagnostic();
            }
            if (native_dlss_burst_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeDLSSBurstOnce", false);
                FiredodoRenderBridge::getInstance().runNativeNGXBurstDiagnostic();
            }
            if (native_cloud_burst_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeCloudBurstOnce", false);
                native_cloud_burst_remaining=6;
                LL_INFOS("Firedodo") << "NativeCloudBurst armed frames=6 slots=3 path=ordered-submit,no-present" << LL_ENDL;
            }
            if (native_cloud_scene_burst_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeCloudSceneBurstOnce", false);
                native_cloud_scene_burst_remaining=6;
                LL_INFOS("Firedodo") << "NativeCloudSceneBurst armed frames=6 slots=3 "
                    "path=deferred-snapshot,scene-resolve-compose,ordered-submit,no-present" << LL_ENDL;
            }
            if (native_sky_cloud_pair_burst_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyCloudPairBurstOnce", false);
                native_sky_cloud_pair_burst_remaining=6;
                LL_INFOS("Firedodo") << "NativeSkyCloudPairBurst armed frames=6 slots=3 "
                    "path=same-frame-haze-cloud,scene-resolve-compose,ordered-submit,no-present" << LL_ENDL;
            }
            if (native_sky_dlss_burst_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyDLSSBurstOnce", false);
                native_sky_dlss_burst_remaining=3;
                LL_INFOS("Firedodo") << "NativeSkyDLSSBurst armed frames=3 slots=3 "
                    "path=successive-captured-full-sky,one-public-d3d12-dlss-history,no-present"
                    << LL_ENDL;
            }
            if (native_sky_dlss_present_burst_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyDLSSPresentBurstOnce", false);
                native_sky_dlss_present_burst_remaining=3;
                LL_INFOS("Firedodo") << "NativeSkyDLSSPresentBurst armed frames=3 slots=3 "
                    "path=successive-captured-full-sky,one-public-d3d12-dlss-history,"
                    "one-isolated-dxgi-swapchain,three-presents" << LL_ENDL;
            }
            if (native_sky_dlss_present_sequence_once)
            {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyDLSSPresentSequenceOnce", false);
                native_sky_dlss_present_sequence_remaining=60;
                LL_INFOS("Firedodo") << "NativeSkyDLSSPresentSequence armed frames=60 slots=3 "
                    "path=successive-captured-full-sky,one-public-d3d12-dlss-history,"
                    "one-isolated-dxgi-swapchain,retired-pipeline-rebind,"
                    "first-final-cpu-validation" << LL_ENDL;
            }
            const bool pair_burst_requested=native_sky_cloud_pair_burst_remaining!=0;
            const bool native_sky_dlss_present_burst_requested=
                native_sky_dlss_present_burst_remaining!=0;
            const bool native_sky_dlss_present_sequence_requested=
                native_sky_dlss_present_sequence_remaining!=0;
            const bool native_sky_dlss_burst_requested=
                native_sky_dlss_burst_remaining!=0 || native_sky_dlss_present_burst_requested ||
                native_sky_dlss_present_sequence_requested;
            const bool native_sky_dlss_present_requested=native_sky_dlss_present_once ||
                native_sky_reference_present_once || coordinated_sky_oracle ||
                native_sky_dlss_present_burst_requested || native_sky_dlss_present_sequence_requested;
            const bool native_sky_dlss_requested=native_sky_dlss_once ||
                native_sky_dlss_burst_requested || native_sky_dlss_present_requested;
            const bool full_sky_requested=native_sky_full_once || native_sky_dlss_requested ||
                coordinated_sky_terrain;
            const bool pair_requested=native_sky_cloud_pair_once || pair_burst_requested || full_sky_requested;
            const bool scene_burst_requested=native_cloud_scene_burst_remaining!=0 && !pair_requested;
            const bool cloud_burst_requested=native_cloud_burst_remaining!=0 &&
                !scene_burst_requested && !pair_requested;
            const bool haze_requested=native_sky_haze_once || pair_requested;
            const bool star_deferred_requested=native_sky_star_deferred_once || full_sky_requested;
            const bool star_requested=native_sky_star_once || star_deferred_requested;
            const bool body_deferred_requested=native_sky_body_deferred_once || full_sky_requested;
            const bool body_capture_requested=native_sky_body_capture_once || body_deferred_requested;
            if (native_inventory_once || native_cloud_once || native_cloud_deferred_once || haze_requested || star_requested ||
                body_capture_requested ||
                cloud_burst_requested || scene_burst_requested)
            {
                const bool inventory_requested=native_inventory_once;
                const bool cloud_requested=native_cloud_once;
                const bool deferred_once_requested=native_cloud_deferred_once;
                const bool deferred_requested=deferred_once_requested || scene_burst_requested || pair_requested;
                if (inventory_requested)
                {
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeInventoryOnce", false);
                    firedodo_dlss::historyProbe().arm(LLFrameTimer::getFrameCount());
                    LL_INFOS("Firedodo") << firedodo_native::inventoryReport(native_pools) << LL_ENDL;
                }
                if (cloud_requested) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeCloudOnce", false);
                if (deferred_once_requested)
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeCloudDeferredOnce", false);
                if (haze_requested)
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyHazeOnce", false);
                if (star_requested)
                {
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyStarOnce", false);
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyStarDeferredOnce", false);
                }
                if (pair_requested)
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyCloudPairOnce", false);
                if (full_sky_requested)
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyFullOnce", false);
                if (native_sky_dlss_requested)
                {
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyDLSSOnce", false);
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyDLSSPresentOnce", false);
                }
                if (body_capture_requested)
                {
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyBodyCaptureOnce", false);
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyBodyDeferredOnce", false);
                }
                if (gSky.mVOWLSkyp) gSky.mVOWLSkyp->reportNativeSkyGeometry();
                firedodo_native::skyDomeCapture().arm(native_pools.frame,
                    cloud_requested || deferred_requested || cloud_burst_requested,
                    scene_burst_requested || (!cloud_requested && !deferred_requested && cloud_burst_requested),
                    deferred_requested,haze_requested,pair_requested,star_requested,
                    star_deferred_requested,full_sky_requested,body_capture_requested,
                    body_deferred_requested,native_sky_dlss_requested,native_sky_dlss_burst_requested,
                    native_sky_dlss_present_requested,native_sky_dlss_present_sequence_requested);
                if (cloud_burst_requested) --native_cloud_burst_remaining;
                if (scene_burst_requested) --native_cloud_scene_burst_remaining;
                if (pair_burst_requested) --native_sky_cloud_pair_burst_remaining;
                if (native_sky_dlss_burst_remaining) --native_sky_dlss_burst_remaining;
                if (native_sky_dlss_present_burst_requested)
                    --native_sky_dlss_present_burst_remaining;
                if (native_sky_dlss_present_sequence_requested)
                    --native_sky_dlss_present_sequence_remaining;
            }
        }

        LLVertexBuffer::unbind();

        LLGLState::checkStates();

        if (LLViewerShaderMgr::instance()->mShaderLevel[LLViewerShaderMgr::SHADER_DEFERRED] > 1)
        {
            //update reflection probe uniform
            mReflectionMapManager.updateUniforms();
            mHeroProbeManager.updateUniforms();
        }

        U32 cur_type = 0;

        gGL.setColorMask(true, true);

        pool_set_t::iterator iter1 = mPools.begin();

        while ( iter1 != mPools.end() )
        {
            LLDrawPool *poolp = *iter1;

            cur_type = poolp->getType();

            if (occlude && cur_type >= LLDrawPool::POOL_GRASS)
            {
                llassert(!gCubeSnapshot); // never do occlusion culling on cube snapshots
                occlude = false;
                gGLLastMatrix = NULL;
                gGL.loadMatrix(gGLModelView);
                doOcclusion(camera);
            }

            pool_set_t::iterator iter2 = iter1;
            if (hasRenderType(poolp->getType()) && poolp->getNumDeferredPasses() > 0)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("deferred pool render");

                gGLLastMatrix = NULL;
                gGL.loadMatrix(gGLModelView);

                for( S32 i = 0; i < poolp->getNumDeferredPasses(); i++ )
                {
                    LLVertexBuffer::unbind();
                    // The approved static attachment executes before avatar
                    // rigid/body passes, on the same stock source D24 target.
#if !LL_WINDOWS
                    const bool nativeSimplePrefix=
                        (cur_type==LLDrawPool::POOL_MATERIALS && firedodoImpostorViewerLegacyPhaseBegin(static_cast<unsigned>(i))) ||
                        (i==0 && ((cur_type==LLDrawPool::POOL_SIMPLE && firedodoImpostorViewerSimplePhaseBegin(false)) ||
                         (cur_type==LLDrawPool::POOL_ALPHA_MASK && firedodoImpostorViewerSimplePhaseBegin(true)) ||
                         (cur_type==LLDrawPool::POOL_GLTF_PBR && firedodoImpostorViewerPbrPhaseBegin(false)) ||
                         (cur_type==LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK && firedodoImpostorViewerPbrPhaseBegin(true))));
#endif
                    poolp->beginDeferredPass(i);
                    for (iter2 = iter1; iter2 != mPools.end(); iter2++)
                    {
                        LLDrawPool *p = *iter2;
                        if (p->getType() != cur_type)
                        {
                            break;
                        }

                        if ( !p->getSkipRenderFlag() ) { p->renderDeferred(i); }
                    }
                    poolp->endDeferredPass(i);
#if !LL_WINDOWS
                    if(nativeSimplePrefix) firedodoImpostorViewerPhaseEnd();
#endif
                    LLVertexBuffer::unbind();

                    LLGLState::checkStates();
                }
            }
            else
            {
                // Skip all pools of this type
                for (iter2 = iter1; iter2 != mPools.end(); iter2++)
                {
                    LLDrawPool *p = *iter2;
                    if (p->getType() != cur_type)
                    {
                        break;
                    }
                }
            }
            iter1 = iter2;
            stop_glerror();
        }

        gGLLastMatrix = NULL;
        gGL.matrixMode(LLRender::MM_MODELVIEW);
        gGL.loadMatrix(gGLModelView);

        gGL.setColorMask(true, false);

    } // Tracy ZoneScoped

    if (gUseWireframe)
    {
        firedodoPipelineSetPolygonWireframe(false);
        scoped_deferred_wireframe.active = false;
    }
}

// Render all of our geometry that's required after our deferred pass.
// This is gonna be stuff like alpha, water, etc.
void LLPipeline::renderGeomPostDeferred(LLCamera& camera, const FiredodoHudGltfInputs* hudGltfGeometry,
                                        FiredodoHudGltfGeometryProof* hudGltfGeometryProof,
                                        const FiredodoHudAlphaInput* hudAlpha)
{
    renderGeomPostDeferred(camera, hudGltfGeometry, hudGltfGeometryProof, hudAlpha, nullptr);
}

void LLPipeline::renderGeomPostDeferred(LLCamera& camera, const FiredodoHudGltfInputs* hudGltfGeometry,
                                        FiredodoHudGltfGeometryProof* hudGltfGeometryProof,
                                        const FiredodoHudAlphaInput* hudAlpha,
                                        const FiredodoMorphFullbrightPreviewInputs* morphInputs)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LL_PROFILE_GPU_ZONE("renderGeomPostDeferred");

    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
    extern void firedodoSetNativeUiTrackedPolygonWireframe(bool wireframe) noexcept;
    if (gUseWireframe)
    {
        if (firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive())
        {
            firedodoSetNativeUiTrackedPolygonWireframe(true);
        }
#if !LL_WINDOWS
        else
        {
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        }
#endif
    }

    U32 cur_type = 0;

    LLGLEnable cull(GL_CULL_FACE);

    bool done_atmospherics = LLPipeline::sRenderingHUDs; //skip atmospherics on huds
    bool done_water_haze = done_atmospherics;
    bool done_water_exclusion = done_atmospherics;

    // do water exclusion just before water pass.
    U32 water_exclusion_pass = LLDrawPool::POOL_WATEREXCLUSION;

    // do atmospheric haze just before post water alpha
    U32 atmospherics_pass = LLDrawPool::POOL_ALPHA_POST_WATER;

    if (LLPipeline::sUnderWaterRender)
    { // if under water, do atmospherics just before the water pass
        atmospherics_pass = LLDrawPool::POOL_WATER;
    }

    // do water haze just before pre water alpha
    U32 water_haze_pass = LLDrawPool::POOL_ALPHA_PRE_WATER;

    calcNearbyLights(camera);
    setupHWLights();

    gGL.setSceneBlendType(LLRender::BT_ALPHA);
    gGL.setColorMask(true, false);

    pool_set_t::iterator iter1 = mPools.begin();

    if (gDebugGL || gDebugPipeline)
    {
        LLGLState::checkStates(GL_FALSE);
    }

    // turn off atmospherics and water haze for low detail reflection probe
    static LLCachedControl<S32> probe_level(gSavedSettings, "RenderReflectionProbeLevel", 0);
    bool low_detail_probe = probe_level == 0 && gCubeSnapshot && !mHeroProbeManager.isRenderingPlanarMirror();
    done_atmospherics = done_atmospherics || low_detail_probe;
    done_water_haze   = done_water_haze || low_detail_probe;
    done_water_exclusion = done_water_exclusion || low_detail_probe;


    while ( iter1 != mPools.end() )
    {
        LLDrawPool *poolp = *iter1;

        cur_type = poolp->getType();

        if (cur_type >= water_exclusion_pass && !done_water_exclusion)
        { // do water exclusion against depth buffer before rendering alpha
            doWaterExclusionMask();
            done_water_exclusion = true;
        }

        if (cur_type >= atmospherics_pass && !done_atmospherics)
        { // do atmospherics against depth buffer before rendering alpha
            doAtmospherics();
            done_atmospherics = true;
        }

        if (cur_type >= water_haze_pass && !done_water_haze)
        { // do water haze against depth buffer before rendering alpha
            doWaterHaze();
            done_water_haze = true;
        }

        pool_set_t::iterator iter2 = iter1;
        if (hasRenderType(poolp->getType()) && poolp->getNumPostDeferredPasses() > 0)
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("deferred poolrender");

            gGLLastMatrix = NULL;
            gGL.loadMatrix(gGLModelView);

            const bool opaqueHudPool = sRenderingHUDs && cur_type == LLDrawPool::POOL_GLTF_PBR;
            const bool maskHudPool = sRenderingHUDs && cur_type == LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK;
            const bool hudAlphaPool = sRenderingHUDs && cur_type == LLDrawPool::POOL_ALPHA_PRE_WATER;
            const bool hudHighlightPool = hudAlphaPool && LLDrawPoolAlpha::sShowDebugAlpha &&
                (hudGltfGeometry || hudGltfGeometryProof);
            auto* hudProof = hudGltfGeometryProof && (opaqueHudPool || maskHudPool)
                ? (opaqueHudPool ? &hudGltfGeometryProof->opaque : &hudGltfGeometryProof->mask) : nullptr;

            for( S32 i = 0; i < poolp->getNumPostDeferredPasses(); i++ )
            {
                LLVertexBuffer::unbind();
                poolp->beginPostDeferredPass(i);
                for (iter2 = iter1; iter2 != mPools.end(); iter2++)
                {
                    LLDrawPool *p = *iter2;
                    if (p->getType() != cur_type)
                    {
                        break;
                    }

                    if (hudGltfGeometry && (opaqueHudPool || maskHudPool))
                    {
                        auto* pbr = static_cast<LLDrawPoolGLTFPBR*>(p);
                        const auto draws = pbr->renderOwnedHudGltfGeometry(*hudGltfGeometry);
                        if (hudProof)
                        {
                            ++hudProof->ownedPoolCalls;
                            hudProof->ownedDraws += draws;
                        }
                    }
                    else if (hudAlphaPool && (hudAlpha || hudHighlightPool))
                    {
                        auto* alpha = static_cast<LLDrawPoolAlpha*>(p);
                        alpha->renderPostDeferred(i, hudGltfGeometry,
                            hudGltfGeometryProof ? &hudGltfGeometryProof->highlight : nullptr, hudAlpha);
                    }
                    else if (morphInputs && cur_type == LLDrawPool::POOL_FULLBRIGHT)
                    {
                        static_cast<LLDrawPoolFullbright*>(p)->renderPostDeferred(i, morphInputs);
                    }
                    else if (morphInputs && cur_type == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK)
                    {
                        static_cast<LLDrawPoolFullbrightAlphaMask*>(p)->renderPostDeferred(i, morphInputs);
                    }
                    else
                    {
                        p->renderPostDeferred(i);
                        if (hudProof)
                        {
                            ++hudProof->legacyPoolCalls;
                        }
                    }
                }
                poolp->endPostDeferredPass(i);
                LLVertexBuffer::unbind();

                if (gDebugGL || gDebugPipeline)
                {
                    LLGLState::checkStates(GL_FALSE);
                }
            }
        }
        else
        {
            // Skip all pools of this type
            for (iter2 = iter1; iter2 != mPools.end(); iter2++)
            {
                LLDrawPool *p = *iter2;
                if (p->getType() != cur_type)
                {
                    break;
                }
            }
        }
        iter1 = iter2;
        stop_glerror();
    }

    gGLLastMatrix = NULL;
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.loadMatrix(gGLModelView);

    if (!gCubeSnapshot)
    {
        // debug displays
        renderHighlights();
        mHighlightFaces.clear();

        renderDebug();
    }

    if (gUseWireframe)
    {
        if (firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive())
        {
            firedodoSetNativeUiTrackedPolygonWireframe(false);
        }
#if !LL_WINDOWS
        else
        {
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        }
#endif
    }
}

void LLPipeline::renderGeomShadow(LLCamera& camera)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LL_PROFILE_GPU_ZONE("renderGeomShadow");
    U32 cur_type = 0;

    LLGLEnable cull(GL_CULL_FACE);

    LLVertexBuffer::unbind();

    pool_set_t::iterator iter1 = mPools.begin();

    while ( iter1 != mPools.end() )
    {
        LLDrawPool *poolp = *iter1;

        cur_type = poolp->getType();

        pool_set_t::iterator iter2 = iter1;
        if (hasRenderType(poolp->getType()) && poolp->getNumShadowPasses() > 0)
        {
            poolp->prerender() ;

            gGLLastMatrix = NULL;
            gGL.loadMatrix(gGLModelView);

            for( S32 i = 0; i < poolp->getNumShadowPasses(); i++ )
            {
                LLVertexBuffer::unbind();
                poolp->beginShadowPass(i);
                for (iter2 = iter1; iter2 != mPools.end(); iter2++)
                {
                    LLDrawPool *p = *iter2;
                    if (p->getType() != cur_type)
                    {
                        break;
                    }

                    if (auto* proof = firedodo_legacy_main_dispatch::active) ++proof->legacyShadowPoolDraws;
                    p->renderShadow(i);
                }
                poolp->endShadowPass(i);
                LLVertexBuffer::unbind();
            }
        }
        else
        {
            // Skip all pools of this type
            for (iter2 = iter1; iter2 != mPools.end(); iter2++)
            {
                LLDrawPool *p = *iter2;
                if (p->getType() != cur_type)
                {
                    break;
                }
            }
        }
        iter1 = iter2;
        stop_glerror();
    }

    gGLLastMatrix = NULL;
    gGL.loadMatrix(gGLModelView);
}


void LLPipeline::addTrianglesDrawn(S32 index_count)
{
    sIndicesDrawnCount += index_count;
}

void LLPipeline::recordTrianglesDrawn()
{
    assertInitialized();
    U32 count = sIndicesDrawnCount / 3;
    sIndicesDrawnCount = 0;
    add(LLStatViewer::TRIANGLES_DRAWN, LLUnits::Triangles::fromValue(count));
}

// <FS:Beq> Rework Snapshot Guide Rendering
void LLPipeline::renderSnapshotGuidesOverlay()
{
    if (!mSnapshotGuideState.active || !mSnapshotGuideState.show_guides)
    {
        mSnapshotGuideState.active = false;
        return;
    }

    if (!gViewerWindow || !gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
    {
        mSnapshotGuideState.active = false;
        return;
    }

    LLRect view_rect = gViewerWindow->getWorldViewRectRaw();
    const F32 width = (F32)view_rect.getWidth();
    const F32 height = (F32)view_rect.getHeight();
    if (width <= 0.f || height <= 0.f)
    {
        mSnapshotGuideState.active = false;
        return;
    }

    const F32 left_norm = llmin(mSnapshotGuideState.left, mSnapshotGuideState.right);
    const F32 right_norm = llmax(mSnapshotGuideState.left, mSnapshotGuideState.right);
    const F32 bottom_norm = llmin(mSnapshotGuideState.bottom, mSnapshotGuideState.top);
    const F32 top_norm = llmax(mSnapshotGuideState.bottom, mSnapshotGuideState.top);

    const F32 left_px = left_norm * width;
    const F32 right_px = right_norm * width;
    const F32 bottom_px = bottom_norm * height;
    const F32 top_px = top_norm * height;

    const F32 frame_width = right_px - left_px;
    const F32 frame_height = top_px - bottom_px;
    if (frame_width <= 0.f || frame_height <= 0.f)
    {
        mSnapshotGuideState.active = false;
        return;
    }

    const F32 alpha = llclamp(mSnapshotGuideState.visibility, 0.f, 1.f);
    if (alpha <= 0.f)
    {
        mSnapshotGuideState.active = false;
        return;
    }

    LLGLDisable depth(GL_DEPTH_TEST);
    LLGLDisable cull(GL_CULL_FACE);
    LLGLDisable stencil(GL_STENCIL_TEST);
    LLGLEnable blend(GL_BLEND);
    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    LLGLSLShader* ui_shader = &gUIProgram;
    ui_shader->bind();

    if (!LLViewerFetchedTexture::sWhiteImagep.isNull())
    {
        gGL.getTexUnit(0)->bind(LLViewerFetchedTexture::sWhiteImagep);
    }
    else
    {
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, LLTexUnit::sWhiteTexture);
    }

    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.pushMatrix();
    gGL.loadIdentity();
    gGL.ortho(0.f, width, 0.f, height, -1.f, 1.f);

    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.pushMatrix();
    gGL.loadIdentity();
    gGLLastMatrix = nullptr;

    const LLColor4 line_color(mSnapshotGuideState.color, alpha);
    gGL.color4fv(line_color.mV);

    const F32 thickness = llmax(mSnapshotGuideState.thickness, 0.f);
    const F32 half_thickness = thickness * 0.5f;
    auto draw_filled_rect = [&](F32 l, F32 b, F32 r, F32 t)
    {
        const S32 left_i = ll_round(l);
        const S32 right_i = ll_round(r);
        const S32 top_i = ll_round(t);
        const S32 bottom_i = ll_round(b);
        gl_rect_2d(left_i, top_i, right_i, bottom_i, line_color, true);
    };

    auto draw_vertical_norm = [&](F32 norm)
    {
        const F32 x = left_px + frame_width * norm;
        draw_filled_rect(x - half_thickness, bottom_px, x + half_thickness, top_px);
    };

    auto draw_horizontal_norm = [&](F32 norm)
    {
        const F32 y = bottom_px + frame_height * norm;
        draw_filled_rect(left_px, y - half_thickness, right_px, y + half_thickness);
    };

    switch (mSnapshotGuideState.style)
    {
        case SnapshotGuideState::Style::RuleOfThirds:
        {
            constexpr std::array<F32, 2> offsets = { 1.f / 3.f, 2.f / 3.f };
            for (F32 offset : offsets)
            {
                draw_vertical_norm(offset);
                draw_horizontal_norm(offset);
            }
            break;
        }
        case SnapshotGuideState::Style::GoldenRatio:
        {
            constexpr F32                               phi         = 1.61803398875f;
            const SnapshotGuideState::GoldenOrientation orientation = mSnapshotGuideState.golden_orientation;

            const F32 scale = llmin(frame_width / phi, frame_height);
            if (scale <= 0.f)
            {
                break;
            }

            const F32 golden_width  = phi * scale;
            const F32 golden_height = scale;
            const F32 pad_x         = frame_width - golden_width;
            const F32 pad_y         = frame_height - golden_height;

            F32 anchor_x = left_px;
            F32 anchor_y = bottom_px;
            switch (orientation)
            {
                case SnapshotGuideState::GoldenOrientation::TopLeft:
                    anchor_y += pad_y;
                    break;
                case SnapshotGuideState::GoldenOrientation::TopRight:
                    anchor_x += pad_x;
                    anchor_y += pad_y;
                    break;
                case SnapshotGuideState::GoldenOrientation::BottomRight:
                    anchor_x += pad_x;
                    break;
                case SnapshotGuideState::GoldenOrientation::BottomLeft:
                default:
                    break;
            }

            auto map_point = [&](F32 local_x, F32 local_y) -> LLVector2
            {
                F32 x = local_x;
                F32 y = local_y;

                if (orientation == SnapshotGuideState::GoldenOrientation::TopLeft ||
                    orientation == SnapshotGuideState::GoldenOrientation::BottomLeft)
                {
                    x = golden_width - local_x;
                }

                if (orientation == SnapshotGuideState::GoldenOrientation::BottomLeft ||
                    orientation == SnapshotGuideState::GoldenOrientation::BottomRight)
                {
                    y = golden_height - local_y;
                }

                return LLVector2(anchor_x + x, anchor_y + y);
            };

            std::vector<std::pair<LLVector2, LLVector2>> line_segments;
            line_segments.reserve(24);

            auto add_line = [&](F32 x0, F32 y0, F32 x1, F32 y1)
            {
                line_segments.emplace_back(map_point(x0, y0), map_point(x1, y1));
            };

            // Outline of the fitted golden rectangle.
            add_line(0.f, 0.f, golden_width, 0.f);
            add_line(0.f, golden_height, golden_width, golden_height);
            add_line(0.f, 0.f, 0.f, golden_height);
            add_line(golden_width, 0.f, golden_width, golden_height);

            // Generate subdivision lines while we walk the squares.
            F32 x0 = 0.f;
            F32 y0 = 0.f;
            F32 x1 = golden_width;
            F32 y1 = golden_height;

            for (U32 step = 0; step < 12; ++step)
            {
                const F32 width  = x1 - x0;
                const F32 height = y1 - y0;
                if (width <= 1.f || height <= 1.f)
                {
                    break;
                }

                switch (step % 4)
                {
                    case 0:
                        x0 += height;
                        add_line(x0, y0, x0, y1);
                        break;
                    case 1:
                        y0 += width;
                        add_line(x0, y0, x1, y0);
                        break;
                    case 2:
                        x1 -= height;
                        add_line(x1, y0, x1, y1);
                        break;
                    default:
                        y1 -= width;
                        add_line(x0, y1, x1, y1);
                        break;
                }
            }

            auto draw_golden_spiral = [&](U32 max_depth)
            {
                gGL.begin(LLRender::LINE_STRIP);

                F32 spiral_x0 = 0.f;
                F32 spiral_y0 = 0.f;
                F32 spiral_x1 = golden_width;
                F32 spiral_y1 = golden_height;

                for (U32 step = 0; step < max_depth; ++step)
                {
                    const F32 width  = spiral_x1 - spiral_x0;
                    const F32 height = spiral_y1 - spiral_y0;
                    if (width <= 1.f || height <= 1.f)
                    {
                        break;
                    }

                    F32 size        = 0.f;
                    F32 cx          = 0.f;
                    F32 cy          = 0.f;
                    F32 start_angle = 0.f;
                    F32 end_angle   = 0.f;

                    switch (step % 4)
                    {
                        case 0: // left square
                            size        = height;
                            cx          = spiral_x0 + size;
                            cy          = spiral_y0 + size;
                            start_angle = F_PI;
                            end_angle   = 1.5f * F_PI;
                            spiral_x0 += size;
                            break;
                        case 1: // bottom square
                            size        = width;
                            cx          = spiral_x0;
                            cy          = spiral_y0 + size;
                            start_angle = 1.5f * F_PI;
                            end_angle   = 2.f * F_PI;
                            spiral_y0 += size;
                            break;
                        case 2: // right square
                            size        = height;
                            cx          = spiral_x1 - size;
                            cy          = spiral_y0;
                            start_angle = 0.f;
                            end_angle   = F_PI_BY_TWO;
                            spiral_x1 -= size;
                            break;
                        case 3: // top square
                        default:
                            size        = width;
                            cx          = spiral_x0 + size;
                            cy          = spiral_y1 - size;
                            start_angle = F_PI_BY_TWO;
                            end_angle   = F_PI;
                            spiral_y1 -= size;
                            break;
                    }

                    if (size <= 0.f)
                    {
                        break;
                    }

                    const S32 segments = llclamp((S32)(size / 4.f), 12, 64);
                    for (S32 i = 0; i <= segments; ++i)
                    {
                        const F32 t       = start_angle + (end_angle - start_angle) * (F32)i / (F32)segments;
                        const F32 local_x = cx + cosf(t) * size;
                        const F32 local_y = cy + sinf(t) * size;
                        LLVector2 mapped  = map_point(local_x, local_y);
                        gGL.vertex2f(mapped.mV[0], mapped.mV[1]);
                    }
                }

                gGL.end();
            };

            gGL.flush();
            const F32 line_width = llmax(thickness, 1.f);
            gGL.setLineWidth(line_width);
            draw_golden_spiral(12);
            gGL.setLineWidth(1.f);

            if (!line_segments.empty())
            {
                gGL.flush();
                gGL.setLineWidth(line_width);
                gGL.begin(LLRender::LINES);
                for (const auto& segment : line_segments)
                {
                    gGL.vertex2f(segment.first.mV[VX], segment.first.mV[VY]);
                    gGL.vertex2f(segment.second.mV[VX], segment.second.mV[VY]);
                }
                gGL.end();
                gGL.setLineWidth(1.f);
            }
            break;
        }
        case SnapshotGuideState::Style::Diagonal:
        {
            const F32 line_width = llmax(thickness, 1.f);
            gGL.flush();
            gGL.setLineWidth(line_width);
            gGL.begin(LLRender::LINES);
            gGL.vertex2f(left_px, bottom_px);
            gGL.vertex2f(right_px, top_px);
            gGL.vertex2f(left_px, top_px);
            gGL.vertex2f(right_px, bottom_px);
            gGL.end();
            gGL.setLineWidth(1.f);
            break;
        }
    }

    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.popMatrix();
    gGLLastMatrix = nullptr;

    ui_shader->unbind();

    mSnapshotGuideState.active = false;
}
// </FS:Beq>

// <FS:Beq> FIRE-32023 Focus Point Rendering
void LLPipeline::renderFocusPoint()
{
    static LLCachedControl<bool> render_focus_point_crosshair(gSavedSettings, "FSFocusPointRender", false);
    if (sDoFEnabled && render_focus_point_crosshair && gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
    {
        gDebugProgram.bind();
        LLVector3 focus_point = sLastFocusPoint;
        F32 size = 0.02f;
        LLGLDepthTest gls_depth(GL_FALSE);
        gGL.pushMatrix();
        gGL.translatef(focus_point.mV[VX], focus_point.mV[VY], focus_point.mV[VZ]);

        gGL.begin(LLRender::LINES);
        if (LLPipeline::FSFocusPointLocked)
        {
            gGL.color4f(1.0f, 0.0f, 0.0f, 0.5f);
        }
        else
        {
            gGL.color4f(1.0f, 1.0f, 0.0f, 0.5f);
        }
        gGL.vertex3f(-size, 0.0f, 0.0f);
        gGL.vertex3f(size, 0.0f, 0.0f);

        // Y-axis (Green)
        gGL.vertex3f(0.0f, -size, 0.0f);
        gGL.vertex3f(0.0f, size, 0.0f);

        // Z-axis (Blue)
        gGL.vertex3f(0.0f, 0.0f, -size);
        gGL.vertex3f(0.0f, 0.0f, size);

        gGL.end();

        gGL.popMatrix();
        gGL.flush();
        gDebugProgram.unbind();
    }
}
// </FS:Beq>

void LLPipeline::renderPhysicsDisplay()
{
    if (!hasRenderDebugMask(LLPipeline::RENDER_DEBUG_PHYSICS_SHAPES))
    {
        return;
    }

    gGL.flush();
    gDebugProgram.bind();

    LLGLEnable polygon_offset_line(GL_POLYGON_OFFSET_LINE);
    firedodoPipelineSetPolygonOffset(3.f, 3.f);
    gGL.setLineWidth(3.f);
    LLGLEnable blend(GL_BLEND);
    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    for (int pass = 0; pass < 3; ++pass)
    {
        // pass 0 - depth write enabled, color write disabled, fill
        // pass 1 - depth write disabled, color write enabled, fill
        // pass 2 - depth write disabled, color write enabled, wireframe
        gGL.setColorMask(pass >= 1, false);
        LLGLDepthTest depth(GL_TRUE, pass == 0);

        bool wireframe = (pass == 2);

        if (wireframe)
        {
            firedodoPipelineSetPolygonWireframe(true);
        }

        for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
        {
            LLViewerRegion* region = *iter;
            for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
            {
                LLSpatialPartition* part = region->getSpatialPartition(i);
                if (part)
                {
                    if (hasRenderType(part->mDrawableType))
                    {
                        part->renderPhysicsShapes(wireframe);
                    }
                }
            }
        }
        gGL.flush();

        if (wireframe)
        {
            firedodoPipelineSetPolygonWireframe(false);
        }
    }
    gGL.setLineWidth(1.f);
    gDebugProgram.unbind();

}

extern std::set<LLSpatialGroup*> visible_selected_groups;

void LLPipeline::renderDebug()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
#if !LL_WINDOWS
    if(firedodoActiveImpostorViewerCapture)
    {
        if(mRenderDebugMask || !mDebugBlips.empty() || gSavedSettings.getBOOL("RenderReflectionProbeVolumes"))
            firedodoImpostorViewerUnsupported(1,"unrepresented-global-debug-route");
        if(LLPathingLib::getInstance())
        {
            const auto character=LLFloaterPathfindingCharacters::getInstanceHandle();
            const auto console=LLFloaterPathfindingConsole::getInstanceHandle();
            if((!character.isDead() && (character.get()->getVisible() || gAgentCamera.cameraMouselook())) ||
               (!console.isDead() && (console.get()->getVisible() || gAgentCamera.cameraMouselook())))
                firedodoImpostorViewerUnsupported(1,"unrepresented-pathfinding-render-or-clear-route");
        }
    }
#endif
    assertInitialized();

    bool hud_only = hasRenderType(LLPipeline::RENDER_TYPE_HUD);

    if (!hud_only )
    {
        //Render any navmesh geometry
        LLPathingLib *llPathingLibInstance = LLPathingLib::getInstance();
        if ( llPathingLibInstance != NULL )
        {
            //character floater renderables

            LLHandle<LLFloaterPathfindingCharacters> pathfindingCharacterHandle = LLFloaterPathfindingCharacters::getInstanceHandle();
            if ( !pathfindingCharacterHandle.isDead() )
            {
                LLFloaterPathfindingCharacters *pathfindingCharacter = pathfindingCharacterHandle.get();

                if ( pathfindingCharacter->getVisible() || gAgentCamera.cameraMouselook() )
                {
                    gPathfindingProgram.bind();
                    gPathfindingProgram.uniform1f(sTint, 1.f);
                    gPathfindingProgram.uniform1f(sAmbiance, 1.f);
                    gPathfindingProgram.uniform1f(sAlphaScale, 1.f);

                    //Requried character physics capsule render parameters
                    LLUUID id;
                    LLVector3 pos;
                    LLQuaternion rot;

                    if ( pathfindingCharacter->isPhysicsCapsuleEnabled( id, pos, rot ) )
                    {
                        //remove blending artifacts
                        gGL.setColorMask(false, false);
                        llPathingLibInstance->renderSimpleShapeCapsuleID( gGL, id, pos, rot );
                        gGL.setColorMask(true, false);
                        LLGLEnable blend(GL_BLEND);
                        gPathfindingProgram.uniform1f(sAlphaScale, 0.90f);
                        llPathingLibInstance->renderSimpleShapeCapsuleID( gGL, id, pos, rot );
                        gPathfindingProgram.bind();
                    }
                }
            }


            //pathing console renderables
            LLHandle<LLFloaterPathfindingConsole> pathfindingConsoleHandle = LLFloaterPathfindingConsole::getInstanceHandle();
            if (!pathfindingConsoleHandle.isDead())
            {
                LLFloaterPathfindingConsole *pathfindingConsole = pathfindingConsoleHandle.get();

                if ( pathfindingConsole->getVisible() || gAgentCamera.cameraMouselook() )
                {
                    F32 ambiance = gSavedSettings.getF32("PathfindingAmbiance");

                    gPathfindingProgram.bind();

                    gPathfindingProgram.uniform1f(sTint, 1.f);
                    gPathfindingProgram.uniform1f(sAmbiance, ambiance);
                    gPathfindingProgram.uniform1f(sAlphaScale, 1.f);

                    if ( !pathfindingConsole->isRenderWorld() )
                    {
                        const LLColor4 clearColor = gSavedSettings.getColor4("PathfindingNavMeshClear");
                        extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
                        extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
                        extern void firedodoRecordNativeD3D12BoundTargetOrMainClear(
                            bool clearColor, const float (&rgba)[4], bool clearDepth, float depth) noexcept;
                        extern void firedodoSetNativeUiTrackedPolygonWireframe(bool wireframe) noexcept;
                        gGL.setColorMask(true, true);
                        if (firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive())
                        {
                            const float clearRgba[4] = {clearColor.mV[0], clearColor.mV[1], clearColor.mV[2], 0.0f};
                            firedodoRecordNativeD3D12BoundTargetOrMainClear(true, clearRgba, true, 1.0f);
                            gGL.setColorMask(true, false);
                            firedodoSetNativeUiTrackedPolygonWireframe(false);
                        }
#if !LL_WINDOWS
                        else
                        {
                            glClearColor(clearColor.mV[0],clearColor.mV[1],clearColor.mV[2],0);
                            glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT); // no stencil -- deprecated | GL_STENCIL_BUFFER_BIT);
                            gGL.setColorMask(true, false);
                            glPolygonMode( GL_FRONT_AND_BACK, GL_FILL );
                        }
#endif
                    }

                    //NavMesh
                    if ( pathfindingConsole->isRenderNavMesh() )
                    {
                        gGL.flush();
                        gGL.setLineWidth(2.0f); // <FS> Line width OGL core profile fix by Rye Mutt
                        LLGLEnable cull(GL_CULL_FACE);
                        LLGLDisable blend(GL_BLEND);

                        if ( pathfindingConsole->isRenderWorld() )
                        {
                            LLGLEnable blend(GL_BLEND);
                            gPathfindingProgram.uniform1f(sAlphaScale, 0.66f);
                            llPathingLibInstance->renderNavMesh();
                        }
                        else
                        {
                            llPathingLibInstance->renderNavMesh();
                        }

                        //render edges
                        gPathfindingNoNormalsProgram.bind();
                        gPathfindingNoNormalsProgram.uniform1f(sTint, 1.f);
                        gPathfindingNoNormalsProgram.uniform1f(sAlphaScale, 1.f);
                        llPathingLibInstance->renderNavMeshEdges();
                        gPathfindingProgram.bind();

                        gGL.flush();
                        firedodoPipelineSetPolygonWireframe(false);
                        gGL.setLineWidth(1.0f); // <FS> Line width OGL core profile fix by Rye Mutt
                        gGL.flush();
                    }
                    //User designated path
                    if ( LLPathfindingPathTool::getInstance()->isRenderPath() )
                    {
                        //The path
                        gUIProgram.bind();
                        gGL.getTexUnit(0)->bind(LLViewerFetchedTexture::sWhiteImagep);
                        llPathingLibInstance->renderPath();
                        gPathfindingProgram.bind();

                        //The bookends
                        //remove blending artifacts
                        gGL.setColorMask(false, false);
                        llPathingLibInstance->renderPathBookend( gGL, LLPathingLib::LLPL_START );
                        llPathingLibInstance->renderPathBookend( gGL, LLPathingLib::LLPL_END );

                        gGL.setColorMask(true, false);
                        //render the bookends
                        LLGLEnable blend(GL_BLEND);
                        gPathfindingProgram.uniform1f(sAlphaScale, 0.90f);
                        llPathingLibInstance->renderPathBookend( gGL, LLPathingLib::LLPL_START );
                        llPathingLibInstance->renderPathBookend( gGL, LLPathingLib::LLPL_END );
                        gPathfindingProgram.bind();
                    }

                    if ( pathfindingConsole->isRenderWaterPlane() )
                    {
                        LLGLEnable blend(GL_BLEND);
                        gPathfindingProgram.uniform1f(sAlphaScale, 0.90f);
                        llPathingLibInstance->renderSimpleShapes( gGL, gAgent.getRegion()->getWaterHeight() );
                    }
                //physics/exclusion shapes
                if ( pathfindingConsole->isRenderAnyShapes() )
                {
                        U32 render_order[] = {
                            1 << LLPathingLib::LLST_ObstacleObjects,
                            1 << LLPathingLib::LLST_WalkableObjects,
                            1 << LLPathingLib::LLST_ExclusionPhantoms,
                            1 << LLPathingLib::LLST_MaterialPhantoms,
                        };

                        U32 flags = pathfindingConsole->getRenderShapeFlags();

                        for (U32 i = 0; i < 4; i++)
                        {
                            if (!(flags & render_order[i]))
                            {
                                continue;
                            }

                            //turn off backface culling for volumes so they are visible when camera is inside volume
                            LLGLDisable cull(i >= 2 ? GL_CULL_FACE : 0);

                            gGL.flush();
                            firedodoPipelineSetPolygonWireframe(false);

                            //get rid of some z-fighting
                            LLGLEnable polyOffset(GL_POLYGON_OFFSET_FILL);
                            firedodoPipelineSetPolygonOffset(1.0f, 1.0f);

                            //render to depth first to avoid blending artifacts
                            gGL.setColorMask(false, false);
                            llPathingLibInstance->renderNavMeshShapesVBO( render_order[i] );
                            gGL.setColorMask(true, false);

                            //get rid of some z-fighting
                            firedodoPipelineSetPolygonOffset(0.f, 0.f);

                            LLGLEnable blend(GL_BLEND);

                            {
                                gPathfindingProgram.uniform1f(sAmbiance, ambiance);

                                { //draw solid overlay
                                     LLGLDepthTest depth(GL_TRUE, GL_FALSE, GL_LEQUAL);
                                     llPathingLibInstance->renderNavMeshShapesVBO( render_order[i] );
                                     gGL.flush();
                                }

                                LLGLEnable lineOffset(GL_POLYGON_OFFSET_LINE);
                                firedodoPipelineSetPolygonWireframe(true);

                                F32 offset = gSavedSettings.getF32("PathfindingLineOffset");

                                if (pathfindingConsole->isRenderXRay())
                                {
                                    gPathfindingProgram.uniform1f(sTint, gSavedSettings.getF32("PathfindingXRayTint"));
                                    gPathfindingProgram.uniform1f(sAlphaScale, gSavedSettings.getF32("PathfindingXRayOpacity"));
                                    LLGLEnable blend(GL_BLEND);
                                    LLGLDepthTest depth(GL_TRUE, GL_FALSE, GL_GREATER);

                                    firedodoPipelineSetPolygonOffset(offset, -offset);

                                    if (gSavedSettings.getBOOL("PathfindingXRayWireframe"))
                                    { //draw hidden wireframe as darker and less opaque
                                        gPathfindingProgram.uniform1f(sAmbiance, 1.f);
                                        llPathingLibInstance->renderNavMeshShapesVBO( render_order[i] );
                                    }
                                    else
                                    {
                                        firedodoPipelineSetPolygonWireframe(false);
                                        gPathfindingProgram.uniform1f(sAmbiance, ambiance);
                                        llPathingLibInstance->renderNavMeshShapesVBO( render_order[i] );
                                        firedodoPipelineSetPolygonWireframe(true);
                                    }
                                }

                                { //draw visible wireframe as brighter, thicker and more opaque
                                    firedodoPipelineSetPolygonOffset(offset, offset);
                                    gPathfindingProgram.uniform1f(sAmbiance, 1.f);
                                    gPathfindingProgram.uniform1f(sTint, 1.f);
                                    gPathfindingProgram.uniform1f(sAlphaScale, 1.f);

                                    gGL.setLineWidth(gSavedSettings.getF32("PathfindingLineWidth")); // <FS> Line width OGL core profile fix by Rye Mutt
                                    LLGLDisable blendOut(GL_BLEND);
                                    llPathingLibInstance->renderNavMeshShapesVBO( render_order[i] );
                                    gGL.flush();
                                    gGL.setLineWidth(1.f); // <FS> Line width OGL core profile fix by Rye Mutt
                                }

                                firedodoPipelineSetPolygonWireframe(false);
                            }
                        }
                    }

                    firedodoPipelineSetPolygonOffset(0.f, 0.f);

                    if ( pathfindingConsole->isRenderNavMesh() && pathfindingConsole->isRenderXRay() )
                    {   //render navmesh xray
                        F32 ambiance = gSavedSettings.getF32("PathfindingAmbiance");

                        LLGLEnable lineOffset(GL_POLYGON_OFFSET_LINE);
                        LLGLEnable polyOffset(GL_POLYGON_OFFSET_FILL);

                        F32 offset = gSavedSettings.getF32("PathfindingLineOffset");
                        firedodoPipelineSetPolygonOffset(offset, -offset);

                        LLGLEnable blend(GL_BLEND);
                        LLGLDepthTest depth(GL_TRUE, GL_FALSE, GL_GREATER);
                        gGL.flush();
                        gGL.setLineWidth(2.0f); // <FS> Line width OGL core profile fix by Rye Mutt
                        LLGLEnable cull(GL_CULL_FACE);

                        gPathfindingProgram.uniform1f(sTint, gSavedSettings.getF32("PathfindingXRayTint"));
                        gPathfindingProgram.uniform1f(sAlphaScale, gSavedSettings.getF32("PathfindingXRayOpacity"));

                        if (gSavedSettings.getBOOL("PathfindingXRayWireframe"))
                        { //draw hidden wireframe as darker and less opaque
                            firedodoPipelineSetPolygonWireframe(true);
                            gPathfindingProgram.uniform1f(sAmbiance, 1.f);
                            llPathingLibInstance->renderNavMesh();
                            firedodoPipelineSetPolygonWireframe(false);
                        }
                        else
                        {
                            gPathfindingProgram.uniform1f(sAmbiance, ambiance);
                            llPathingLibInstance->renderNavMesh();
                        }

                        //render edges
                        gPathfindingNoNormalsProgram.bind();
                        gPathfindingNoNormalsProgram.uniform1f(sTint, gSavedSettings.getF32("PathfindingXRayTint"));
                        gPathfindingNoNormalsProgram.uniform1f(sAlphaScale, gSavedSettings.getF32("PathfindingXRayOpacity"));
                        llPathingLibInstance->renderNavMeshEdges();
                        gPathfindingProgram.bind();

                        gGL.flush();
                        gGL.setLineWidth(1.0f); // <FS> Line width OGL core profile fix by Rye Mutt
                    }

                    firedodoPipelineSetPolygonOffset(0.f, 0.f);

                    gGL.flush();
                    gPathfindingProgram.unbind();
                }
            }
        }
    }

    gGLLastMatrix = NULL;
    gGL.loadMatrix(gGLModelView);
    gGL.setColorMask(true, false);


    if (!hud_only && !mDebugBlips.empty())
    { //render debug blips
        gUIProgram.bind();
        gGL.color4f(1, 1, 1, 1);

        gGL.getTexUnit(0)->bind(LLViewerFetchedTexture::sWhiteImagep, true);

        firedodoPipelineSetPointSize(8.f);
        LLGLDepthTest depth(GL_TRUE, GL_TRUE, GL_ALWAYS);

        gGL.begin(LLRender::POINTS);
        for (std::list<DebugBlip>::iterator iter = mDebugBlips.begin(); iter != mDebugBlips.end(); )
        {
            DebugBlip& blip = *iter;

            blip.mAge += gFrameIntervalSeconds.value();
            if (blip.mAge > 2.f)
            {
                mDebugBlips.erase(iter++);
            }
            else
            {
                iter++;
            }

            blip.mPosition.mV[2] += gFrameIntervalSeconds.value()*2.f;

            gGL.color4fv(blip.mColor.mV);
            gGL.vertex3fv(blip.mPosition.mV);
        }
        gGL.end();
        gGL.flush();
        firedodoPipelineSetPointSize(1.f);
    }

    // Debug stuff.
    if (gPipeline.hasRenderDebugMask(LLPipeline::RENDER_DEBUG_OCTREE |
        LLPipeline::RENDER_DEBUG_OCCLUSION |
        LLPipeline::RENDER_DEBUG_LIGHTS |
        LLPipeline::RENDER_DEBUG_BATCH_SIZE |
        LLPipeline::RENDER_DEBUG_UPDATE_TYPE |
        LLPipeline::RENDER_DEBUG_BBOXES |
        LLPipeline::RENDER_DEBUG_NORMALS |
        LLPipeline::RENDER_DEBUG_POINTS |
        LLPipeline::RENDER_DEBUG_TEXTURE_AREA |
        LLPipeline::RENDER_DEBUG_TEXTURE_ANIM |
        LLPipeline::RENDER_DEBUG_RAYCAST |
        LLPipeline::RENDER_DEBUG_AVATAR_VOLUME |
        LLPipeline::RENDER_DEBUG_AVATAR_JOINTS |
        LLPipeline::RENDER_DEBUG_AGENT_TARGET |
        LLPipeline::RENDER_DEBUG_SHADOW_FRUSTA |
        LLPipeline::RENDER_DEBUG_TEXEL_DENSITY))
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("render debug bridges");

        for (LLViewerRegion* region : LLWorld::getInstance()->getRegionList())
        {
            for (U32 i = 0; i < LLViewerRegion::NUM_PARTITIONS; i++)
            {
                LLSpatialPartition* part = region->getSpatialPartition(i);
                if (part)
                {
                    if ((hud_only && (part->mDrawableType == RENDER_TYPE_HUD || part->mDrawableType == RENDER_TYPE_HUD_PARTICLES)) ||
                        (!hud_only && hasRenderType(part->mDrawableType)))
                    {
                        part->renderDebug();
                    }
                }
            }
        }

        for (LLCullResult::bridge_iterator i = sCull->beginVisibleBridge(); i != sCull->endVisibleBridge(); ++i)
        {
            LLSpatialBridge* bridge = *i;
            if (!bridge->isDead() && hasRenderType(bridge->mDrawableType))
            {
                gGL.pushMatrix();
                gGL.multMatrix((F32*)bridge->mDrawable->getRenderMatrix().mMatrix);
                bridge->renderDebug();
                gGL.popMatrix();
            }
        }
    }

    LL::GLTFSceneManager::instance().renderDebug();

    if (gPipeline.hasRenderDebugMask(LLPipeline::RENDER_DEBUG_OCCLUSION))
    { //render visible selected group occlusion geometry
        gDebugProgram.bind();
        LLGLDepthTest depth(GL_TRUE, GL_FALSE);
        gGL.diffuseColor3f(1,0,1);
        for (std::set<LLSpatialGroup*>::iterator iter = visible_selected_groups.begin(); iter != visible_selected_groups.end(); ++iter)
        {
            LLSpatialGroup* group = *iter;

            LLVector4a fudge;
            fudge.splat(0.25f); //SG_OCCLUSION_FUDGE

            LLVector4a size;
            const LLVector4a* bounds = group->getBounds();
            size.setAdd(fudge, bounds[1]);

            drawBox(bounds[0], size);
        }
    }

    visible_selected_groups.clear();

    //draw reflection probes and links between them
    if (gPipeline.hasRenderDebugMask(LLPipeline::RENDER_DEBUG_REFLECTION_PROBES) && !hud_only)
    {
        mReflectionMapManager.renderDebug();
    }

    static LLCachedControl<bool> render_ref_probe_volumes(gSavedSettings, "RenderReflectionProbeVolumes");
    if (render_ref_probe_volumes && !hud_only)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("probe debug display");

        bindDeferredShader(gReflectionProbeDisplayProgram, NULL);
        mScreenTriangleVB->setBuffer();

        LLGLEnable blend(GL_BLEND);
        LLGLDepthTest depth(GL_FALSE);

        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

        unbindDeferredShader(gReflectionProbeDisplayProgram);
    }

    gUIProgram.bind();

    if (hasRenderDebugMask(LLPipeline::RENDER_DEBUG_RAYCAST) && !hud_only)
    { //draw crosshairs on particle intersection
        if (gDebugRaycastParticle)
        {
            gDebugProgram.bind();

            gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

            LLVector3 center(gDebugRaycastParticleIntersection.getF32ptr());
            LLVector3 size(0.1f, 0.1f, 0.1f);

            LLVector3 p[6];

            p[0] = center + size.scaledVec(LLVector3(1,0,0));
            p[1] = center + size.scaledVec(LLVector3(-1,0,0));
            p[2] = center + size.scaledVec(LLVector3(0,1,0));
            p[3] = center + size.scaledVec(LLVector3(0,-1,0));
            p[4] = center + size.scaledVec(LLVector3(0,0,1));
            p[5] = center + size.scaledVec(LLVector3(0,0,-1));

            gGL.begin(LLRender::LINES);
            gGL.diffuseColor3f(1.f, 1.f, 0.f);
            for (U32 i = 0; i < 6; i++)
            {
                gGL.vertex3fv(p[i].mV);
            }
            gGL.end();
            gGL.flush();

            gDebugProgram.unbind();
        }
    }

    if (hasRenderDebugMask(LLPipeline::RENDER_DEBUG_SHADOW_FRUSTA) && !hud_only)
    {
        LLVertexBuffer::unbind();

        LLGLEnable blend(GL_BLEND);
        LLGLDepthTest depth(true, false);
        LLGLDisable cull(GL_CULL_FACE);

        gGL.color4f(1,1,1,1);
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

        F32 a = 0.1f;

        F32 col[] =
        {
            1,0,0,a,
            0,1,0,a,
            0,0,1,a,
            1,0,1,a,

            1,1,0,a,
            0,1,1,a,
            1,1,1,a,
            1,0,1,a,
        };

        for (U32 i = 0; i < 8; i++)
        {
            LLVector3* frust = mShadowCamera[i].mAgentFrustum;

            if (i > 3)
            { //render shadow frusta as volumes
                if (mShadowFrustPoints[i-4].empty())
                {
                    continue;
                }

                gGL.color4fv(col+(i-4)*4);

                gGL.begin(LLRender::TRIANGLE_STRIP);
                gGL.vertex3fv(frust[0].mV); gGL.vertex3fv(frust[4].mV);
                gGL.vertex3fv(frust[1].mV); gGL.vertex3fv(frust[5].mV);
                gGL.vertex3fv(frust[2].mV); gGL.vertex3fv(frust[6].mV);
                gGL.vertex3fv(frust[3].mV); gGL.vertex3fv(frust[7].mV);
                gGL.vertex3fv(frust[0].mV); gGL.vertex3fv(frust[4].mV);
                gGL.end();


                gGL.begin(LLRender::TRIANGLE_STRIP);
                gGL.vertex3fv(frust[0].mV);
                gGL.vertex3fv(frust[1].mV);
                gGL.vertex3fv(frust[3].mV);
                gGL.vertex3fv(frust[2].mV);
                gGL.end();

                gGL.begin(LLRender::TRIANGLE_STRIP);
                gGL.vertex3fv(frust[4].mV);
                gGL.vertex3fv(frust[5].mV);
                gGL.vertex3fv(frust[7].mV);
                gGL.vertex3fv(frust[6].mV);
                gGL.end();
            }


            if (i < 4)
            {

                //if (i == 0 || !mShadowFrustPoints[i].empty())
                {
                    //render visible point cloud
                    gGL.flush();
                    firedodoPipelineSetPointSize(8.f);
                    gGL.begin(LLRender::POINTS);

                    F32* c = col+i*4;
                    gGL.color3fv(c);

                    for (U32 j = 0; j < mShadowFrustPoints[i].size(); ++j)
                        {
                            gGL.vertex3fv(mShadowFrustPoints[i][j].mV);

                        }
                    gGL.end();

                    gGL.flush();
                    firedodoPipelineSetPointSize(1.f);

                    LLVector3* ext = mShadowExtents[i];
                    LLVector3 pos = (ext[0]+ext[1])*0.5f;
                    LLVector3 size = (ext[1]-ext[0])*0.5f;
                    drawBoxOutline(pos, size);

                    //render camera frustum splits as outlines
                    gGL.begin(LLRender::LINES);
                    gGL.vertex3fv(frust[0].mV); gGL.vertex3fv(frust[1].mV);
                    gGL.vertex3fv(frust[1].mV); gGL.vertex3fv(frust[2].mV);
                    gGL.vertex3fv(frust[2].mV); gGL.vertex3fv(frust[3].mV);
                    gGL.vertex3fv(frust[3].mV); gGL.vertex3fv(frust[0].mV);
                    gGL.vertex3fv(frust[4].mV); gGL.vertex3fv(frust[5].mV);
                    gGL.vertex3fv(frust[5].mV); gGL.vertex3fv(frust[6].mV);
                    gGL.vertex3fv(frust[6].mV); gGL.vertex3fv(frust[7].mV);
                    gGL.vertex3fv(frust[7].mV); gGL.vertex3fv(frust[4].mV);
                    gGL.vertex3fv(frust[0].mV); gGL.vertex3fv(frust[4].mV);
                    gGL.vertex3fv(frust[1].mV); gGL.vertex3fv(frust[5].mV);
                    gGL.vertex3fv(frust[2].mV); gGL.vertex3fv(frust[6].mV);
                    gGL.vertex3fv(frust[3].mV); gGL.vertex3fv(frust[7].mV);
                    gGL.end();
                }
            }

            /*gGL.flush();
            gGL.setLineWidth(16-i*2); // <FS> Line width OGL core profile fix by Rye Mutt
            for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
                    iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
            {
                LLViewerRegion* region = *iter;
                for (U32 j = 0; j < LLViewerRegion::NUM_PARTITIONS; j++)
                {
                    LLSpatialPartition* part = region->getSpatialPartition(j);
                    if (part)
                    {
                        if (hasRenderType(part->mDrawableType))
                        {
                            part->renderIntersectingBBoxes(&mShadowCamera[i]);
                        }
                    }
                }
            }
            gGL.flush();
            gGL.setLineWidth(1.f);*/ // <FS> Line width OGL core profile fix by Rye Mutt
        }
    }

    if (mRenderDebugMask & RENDER_DEBUG_WIND_VECTORS)
    {
        gAgent.getRegion()->mWind.renderVectors();
    }

    if (mRenderDebugMask & RENDER_DEBUG_COMPOSITION)
    {
        // Debug composition layers
        F32 x, y;

        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

        if (gAgent.getRegion())
        {
            gGL.begin(LLRender::POINTS);
            // Draw the composition layer for the region that I'm in.
            for (x = 0; x <= 260; x++)
            {
                for (y = 0; y <= 260; y++)
                {
                    if ((x > 255) || (y > 255))
                    {
                        gGL.color4f(1.f, 0.f, 0.f, 1.f);
                    }
                    else
                    {
                        gGL.color4f(0.f, 0.f, 1.f, 1.f);
                    }
                    F32 z = gAgent.getRegion()->getCompositionXY((S32)x, (S32)y);
                    z *= 5.f;
                    z += 50.f;
                    gGL.vertex3f(x, y, z);
                }
            }
            gGL.end();
        }
    }

    gGL.flush();
    gUIProgram.unbind();
}

void LLPipeline::rebuildPools()
{
    rebuildPools(nullptr);
}

void LLPipeline::rebuildPools(firedodo_display_geometry::Sample* profile)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;

    assertInitialized();

    auto max_count = mPools.size();
    pool_set_t::iterator iter1 = mPools.upper_bound(mLastRebuildPool);
    while(max_count > 0 && mPools.size() > 0) // && num_rebuilds < MAX_REBUILDS)
    {
        if (iter1 == mPools.end())
        {
            iter1 = mPools.begin();
        }
        LLDrawPool* poolp = *iter1;
        if (profile) ++profile->poolVisits;

        if (poolp->isDead())
        {
            if (profile) ++profile->poolsRemoved;
            mPools.erase(iter1++);
            removeFromQuickLookup( poolp );
            if (poolp == mLastRebuildPool)
            {
                mLastRebuildPool = NULL;
            }
            delete poolp;
        }
        else
        {
            mLastRebuildPool = poolp;
            iter1++;
        }
        max_count--;
    }
}

void LLPipeline::addToQuickLookup( LLDrawPool* new_poolp )
{
    assertInitialized();

    switch( new_poolp->getType() )
    {
    case LLDrawPool::POOL_SIMPLE:
        if (mSimplePool)
        {
            llassert(0);
            LL_WARNS() << "Ignoring duplicate simple pool." << LL_ENDL;
        }
        else
        {
            mSimplePool = (LLRenderPass*) new_poolp;
        }
        break;

    case LLDrawPool::POOL_ALPHA_MASK:
        if (mAlphaMaskPool)
        {
            llassert(0);
            LL_WARNS() << "Ignoring duplicate alpha mask pool." << LL_ENDL;
            break;
        }
        else
        {
            mAlphaMaskPool = (LLRenderPass*) new_poolp;
        }
        break;

    case LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK:
        if (mFullbrightAlphaMaskPool)
        {
            llassert(0);
            LL_WARNS() << "Ignoring duplicate alpha mask pool." << LL_ENDL;
            break;
        }
        else
        {
            mFullbrightAlphaMaskPool = (LLRenderPass*) new_poolp;
        }
        break;

    case LLDrawPool::POOL_GRASS:
        if (mGrassPool)
        {
            llassert(0);
            LL_WARNS() << "Ignoring duplicate grass pool." << LL_ENDL;
        }
        else
        {
            mGrassPool = (LLRenderPass*) new_poolp;
        }
        break;

    case LLDrawPool::POOL_FULLBRIGHT:
        if (mFullbrightPool)
        {
            llassert(0);
            LL_WARNS() << "Ignoring duplicate simple pool." << LL_ENDL;
        }
        else
        {
            mFullbrightPool = (LLRenderPass*) new_poolp;
        }
        break;

    case LLDrawPool::POOL_GLOW:
        if (mGlowPool)
        {
            llassert(0);
            LL_WARNS() << "Ignoring duplicate glow pool." << LL_ENDL;
        }
        else
        {
            mGlowPool = (LLRenderPass*) new_poolp;
        }
        break;

    case LLDrawPool::POOL_TREE:
        mTreePools[ uintptr_t(new_poolp->getTexture()) ] = new_poolp ;
        break;

    case LLDrawPool::POOL_TERRAIN:
        mTerrainPools[ uintptr_t(new_poolp->getTexture()) ] = new_poolp ;
        break;

    case LLDrawPool::POOL_BUMP:
        if (mBumpPool)
        {
            llassert(0);
            LL_WARNS() << "Ignoring duplicate bump pool." << LL_ENDL;
        }
        else
        {
            mBumpPool = new_poolp;
        }
        break;
    case LLDrawPool::POOL_MATERIALS:
        if (mMaterialsPool)
        {
            llassert(0);
            LL_WARNS() << "Ignorning duplicate materials pool." << LL_ENDL;
        }
        else
        {
            mMaterialsPool = new_poolp;
        }
        break;
    case LLDrawPool::POOL_ALPHA_PRE_WATER:
        if( mAlphaPoolPreWater )
        {
            llassert(0);
            LL_WARNS() << "LLPipeline::addPool(): Ignoring duplicate Alpha pre-water pool" << LL_ENDL;
        }
        else
        {
            mAlphaPoolPreWater = (LLDrawPoolAlpha*) new_poolp;
        }
        break;
    case LLDrawPool::POOL_ALPHA_POST_WATER:
        if (mAlphaPoolPostWater)
        {
            llassert(0);
            LL_WARNS() << "LLPipeline::addPool(): Ignoring duplicate Alpha post-water pool" << LL_ENDL;
        }
        else
        {
            mAlphaPoolPostWater = (LLDrawPoolAlpha*)new_poolp;
        }
        break;

    case LLDrawPool::POOL_AVATAR:
    case LLDrawPool::POOL_CONTROL_AV:
        break; // Do nothing

    case LLDrawPool::POOL_SKY:
        if( mSkyPool )
        {
            llassert(0);
            LL_WARNS() << "LLPipeline::addPool(): Ignoring duplicate Sky pool" << LL_ENDL;
        }
        else
        {
            mSkyPool = new_poolp;
        }
        break;

    case LLDrawPool::POOL_WATER:
        if( mWaterPool )
        {
            llassert(0);
            LL_WARNS() << "LLPipeline::addPool(): Ignoring duplicate Water pool" << LL_ENDL;
        }
        else
        {
            mWaterPool = new_poolp;
        }
        break;

    case LLDrawPool::POOL_WL_SKY:
        if( mWLSkyPool )
        {
            llassert(0);
            LL_WARNS() << "LLPipeline::addPool(): Ignoring duplicate WLSky Pool" << LL_ENDL;
        }
        else
        {
            mWLSkyPool = new_poolp;
        }
        break;

    case LLDrawPool::POOL_GLTF_PBR:
        if( mPBROpaquePool )
        {
            llassert(0);
            LL_WARNS() << "LLPipeline::addPool(): Ignoring duplicate PBR Opaque Pool" << LL_ENDL;
        }
        else
        {
            mPBROpaquePool = new_poolp;
        }
        break;

    case LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK:
        if (mPBRAlphaMaskPool)
        {
            llassert(0);
            LL_WARNS() << "LLPipeline::addPool(): Ignoring duplicate PBR Alpha Mask Pool" << LL_ENDL;
        }
        else
        {
            mPBRAlphaMaskPool = new_poolp;
        }
        break;

    case LLDrawPool::POOL_WATEREXCLUSION:
        if (mWaterExclusionPool)
        {
            llassert(0);
            LL_WARNS() << "LLPipeline::addPool(): Ignoring duplicate Water Exclusion Pool" << LL_ENDL;
        }
        else
        {
            mWaterExclusionPool = new_poolp;
        }
        break;

    default:
        llassert(0);
        LL_WARNS() << "Invalid Pool Type in  LLPipeline::addPool()" << LL_ENDL;
        break;
    }
}

void LLPipeline::removePool( LLDrawPool* poolp )
{
    assertInitialized();
    removeFromQuickLookup(poolp);
    mPools.erase(poolp);
    delete poolp;
}

void LLPipeline::removeFromQuickLookup( LLDrawPool* poolp )
{
    assertInitialized();
    switch( poolp->getType() )
    {
    case LLDrawPool::POOL_SIMPLE:
        llassert(mSimplePool == poolp);
        mSimplePool = NULL;
        break;

    case LLDrawPool::POOL_ALPHA_MASK:
        llassert(mAlphaMaskPool == poolp);
        mAlphaMaskPool = NULL;
        break;

    case LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK:
        llassert(mFullbrightAlphaMaskPool == poolp);
        mFullbrightAlphaMaskPool = NULL;
        break;

    case LLDrawPool::POOL_GRASS:
        llassert(mGrassPool == poolp);
        mGrassPool = NULL;
        break;

    case LLDrawPool::POOL_FULLBRIGHT:
        llassert(mFullbrightPool == poolp);
        mFullbrightPool = NULL;
        break;

    case LLDrawPool::POOL_WL_SKY:
        llassert(mWLSkyPool == poolp);
        mWLSkyPool = NULL;
        break;

    case LLDrawPool::POOL_GLOW:
        llassert(mGlowPool == poolp);
        mGlowPool = NULL;
        break;

    case LLDrawPool::POOL_TREE:
        #ifdef _DEBUG
            {
                bool found = mTreePools.erase( (uintptr_t)poolp->getTexture() );
                llassert( found );
            }
        #else
            mTreePools.erase( (uintptr_t)poolp->getTexture() );
        #endif
        break;

    case LLDrawPool::POOL_TERRAIN:
        #ifdef _DEBUG
            {
                bool found = mTerrainPools.erase( (uintptr_t)poolp->getTexture() );
                llassert( found );
            }
        #else
            mTerrainPools.erase( (uintptr_t)poolp->getTexture() );
        #endif
        break;

    case LLDrawPool::POOL_BUMP:
        llassert( poolp == mBumpPool );
        mBumpPool = NULL;
        break;

    case LLDrawPool::POOL_MATERIALS:
        llassert(poolp == mMaterialsPool);
        mMaterialsPool = NULL;
        break;

    case LLDrawPool::POOL_ALPHA_PRE_WATER:
        llassert( poolp == mAlphaPoolPreWater );
        mAlphaPoolPreWater = nullptr;
        break;

    case LLDrawPool::POOL_ALPHA_POST_WATER:
        llassert(poolp == mAlphaPoolPostWater);
        mAlphaPoolPostWater = nullptr;
        break;

    case LLDrawPool::POOL_AVATAR:
    case LLDrawPool::POOL_CONTROL_AV:
        break; // Do nothing

    case LLDrawPool::POOL_SKY:
        llassert( poolp == mSkyPool );
        mSkyPool = NULL;
        break;

    case LLDrawPool::POOL_WATER:
        llassert( poolp == mWaterPool );
        mWaterPool = NULL;
        break;

    case LLDrawPool::POOL_GLTF_PBR:
        llassert( poolp == mPBROpaquePool );
        mPBROpaquePool = NULL;
        break;

    case LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK:
        llassert(poolp == mPBRAlphaMaskPool);
        mPBRAlphaMaskPool = NULL;
        break;

    case LLDrawPool::POOL_WATEREXCLUSION:
        llassert(poolp == mWaterExclusionPool);
        mWaterExclusionPool = nullptr;
        break;

    default:
        llassert(0);
        LL_WARNS() << "Invalid Pool Type in  LLPipeline::removeFromQuickLookup() type=" << poolp->getType() << LL_ENDL;
        break;
    }
}

void LLPipeline::resetDrawOrders()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    assertInitialized();
    // Iterate through all of the draw pools and rebuild them.
    for (pool_set_t::iterator iter = mPools.begin(); iter != mPools.end(); ++iter)
    {
        LLDrawPool *poolp = *iter;
        poolp->resetDrawOrders();
    }
}

//============================================================================
// Once-per-frame setup of hardware lights,
// including sun/moon, avatar backlight, and up to 6 local lights

void LLPipeline::setupAvatarLights(bool for_edit)
{
    assertInitialized();

    LLEnvironment& environment = LLEnvironment::instance();
    LLSettingsSky::ptr_t psky = environment.getCurrentSky();

    bool sun_up = environment.getIsSunUp();


    if (for_edit)
    {
        LLColor4 diffuse(1.f, 1.f, 1.f, 0.f);
        LLVector4 light_pos_cam(-8.f, 0.25f, 10.f, 0.f);  // w==0 => directional light
        LLMatrix4 camera_mat = LLViewerCamera::getInstance()->getModelview();
        LLMatrix4 camera_rot(camera_mat.getMat3());
        camera_rot.invert();
        LLVector4 light_pos = light_pos_cam * camera_rot;

        light_pos.normalize();

        LLLightState* light = gGL.getLight(1);

        mHWLightColors[1] = diffuse;

        light->setDiffuse(diffuse);
        light->setAmbient(LLColor4::black);
        light->setSpecular(LLColor4::black);
        light->setPosition(light_pos);
        light->setConstantAttenuation(1.f);
        light->setLinearAttenuation(0.f);
        light->setQuadraticAttenuation(0.f);
        light->setSpotExponent(0.f);
        light->setSpotCutoff(180.f);
    }
    else if (gAvatarBacklight)
    {
        LLVector3 light_dir = sun_up ? LLVector3(mSunDir) : LLVector3(mMoonDir);
        LLVector3 opposite_pos = -light_dir;
        LLVector3 orthog_light_pos = light_dir % LLVector3::z_axis;
        LLVector4 backlight_pos = LLVector4(lerp(opposite_pos, orthog_light_pos, 0.3f), 0.0f);
        backlight_pos.normalize();

        LLColor4 light_diffuse = sun_up ? mSunDiffuse : mMoonDiffuse;

        LLColor4 backlight_diffuse(1.f - light_diffuse.mV[VRED], 1.f - light_diffuse.mV[VGREEN], 1.f - light_diffuse.mV[VBLUE], 1.f);
        F32 max_component = 0.001f;
        for (S32 i = 0; i < 3; i++)
        {
            if (backlight_diffuse.mV[i] > max_component)
            {
                max_component = backlight_diffuse.mV[i];
            }
        }
        F32 backlight_mag;
        if (LLEnvironment::instance().getIsSunUp())
        {
            backlight_mag = BACKLIGHT_DAY_MAGNITUDE_OBJECT;
        }
        else
        {
            backlight_mag = BACKLIGHT_NIGHT_MAGNITUDE_OBJECT;
        }
        backlight_diffuse *= backlight_mag / max_component;

        mHWLightColors[1] = backlight_diffuse;

        LLLightState* light = gGL.getLight(1);

        light->setPosition(backlight_pos);
        light->setDiffuse(backlight_diffuse);
        light->setAmbient(LLColor4::black);
        light->setSpecular(LLColor4::black);
        light->setConstantAttenuation(1.f);
        light->setLinearAttenuation(0.f);
        light->setQuadraticAttenuation(0.f);
        light->setSpotExponent(0.f);
        light->setSpotCutoff(180.f);
    }
    else
    {
        LLLightState* light = gGL.getLight(1);

        mHWLightColors[1] = LLColor4::black;

        light->setDiffuse(LLColor4::black);
        light->setAmbient(LLColor4::black);
        light->setSpecular(LLColor4::black);
    }
}

static F32 calc_light_dist(LLVOVolume* light, const LLVector3& cam_pos, F32 max_dist)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    F32 inten = light->getLightIntensity();
    if (inten < .001f)
    {
        return max_dist;
    }
    bool selected = light->isSelected();
    if (selected)
    {
        return 0.f; // selected lights get highest priority
    }
    F32 radius = light->getLightRadius();
    F32 dist = dist_vec(light->getRenderPosition(), cam_pos);
    dist = llmax(dist - radius, 0.f);
    if (light->mDrawable.notNull() && light->mDrawable->isState(LLDrawable::ACTIVE))
    {
        // moving lights get a little higher priority (too much causes artifacts)
        dist = llmax(dist - radius * 0.25f, 0.f);
    }
    return dist;
}

void LLPipeline::calcNearbyLights(LLCamera& camera)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    assertInitialized();

    if (LLPipeline::sReflectionRender || gCubeSnapshot || LLPipeline::sRenderingHUDs || LLApp::isExiting())
    {
        return;
    }

    static LLCachedControl<S32> local_light_count(gSavedSettings, "RenderLocalLightCount", 256);

    if (local_light_count >= 1)
    {
        // mNearbyLight (and all light_set_t's) are sorted such that
        // begin() == the closest light and rbegin() == the farthest light
        const S32 MAX_LOCAL_LIGHTS = 6;
        LLVector3 cam_pos = camera.getOrigin();

        F32 max_dist;
        if (LLPipeline::sRenderDeferred)
        {
            max_dist = RenderFarClip;
        }
        else
        {
            max_dist = llmin(RenderFarClip, LIGHT_MAX_RADIUS * 4.f);
        }

        // UPDATE THE EXISTING NEARBY LIGHTS
        light_set_t cur_nearby_lights;
        for (light_set_t::iterator iter = mNearbyLights.begin();
            iter != mNearbyLights.end(); iter++)
        {
            const Light* light = &(*iter);
            LLDrawable* drawable = light->drawable;
            const LLViewerObject *vobj = light->drawable->getVObj();
            if(vobj && vobj->getAvatar()
               && (vobj->getAvatar()->isTooComplex() || vobj->getAvatar()->isInMuteList() || vobj->getAvatar()->isTooSlow())
               )
            {
                drawable->clearState(LLDrawable::NEARBY_LIGHT);
                continue;
            }

            LLVOVolume* volight = drawable->getVOVolume();
            if (!volight || !drawable->isState(LLDrawable::LIGHT))
            {
                drawable->clearState(LLDrawable::NEARBY_LIGHT);
                continue;
            }
            if (light->fade <= -LIGHT_FADE_TIME)
            {
                drawable->clearState(LLDrawable::NEARBY_LIGHT);
                continue;
            }
            if (!sRenderAttachedLights && volight && volight->isAttachment())
            {
                drawable->clearState(LLDrawable::NEARBY_LIGHT);
                continue;
            }

            F32 dist = calc_light_dist(volight, cam_pos, max_dist);
            F32 fade = light->fade;
            // actual fade gets decreased/increased by setupHWLights
            // light->fade value is 'time'.
            // >=0 and light will become visible as value increases
            // <0 and light will fade out
            if (dist < max_dist)
            {
                if (fade < 0)
                {
                    // mark light to fade in
                    // if fade was -LIGHT_FADE_TIME - it was fully invisible
                    // if fade -0 - it was fully visible
                    // visibility goes up from 0 to LIGHT_FADE_TIME.
                    fade += LIGHT_FADE_TIME;
                }
            }
            else
            {
                // mark light to fade out
                // visibility goes down from -0 to -LIGHT_FADE_TIME.
                if (fade >= LIGHT_FADE_TIME)
                {
                    fade = -0.0001f; // was fully visible
                }
                else if (fade >= 0)
                {
                    // 0.75 visible light should stay 0.75 visible, but should reverse direction
                    fade -= LIGHT_FADE_TIME;
                }
            }
            cur_nearby_lights.insert(Light(drawable, dist, fade));
        }
        mNearbyLights = cur_nearby_lights;

        // FIND NEW LIGHTS THAT ARE IN RANGE
        light_set_t new_nearby_lights;
        for (LLDrawable::ordered_drawable_set_t::iterator iter = mLights.begin();
             iter != mLights.end(); ++iter)
        {
            LLDrawable* drawable = *iter;
            LLVOVolume* light = drawable->getVOVolume();
            if (!light || drawable->isState(LLDrawable::NEARBY_LIGHT))
            {
                continue;
            }
            if (light->isHUDAttachment())
            {
                continue; // no lighting from HUD objects
            }
            if (!sRenderAttachedLights && light && light->isAttachment())
            {
                continue;
            }
            LLVOAvatar * av = light->getAvatar();
            if (av && (av->isTooComplex() || av->isInMuteList() || av->isTooSlow()))
            {
                // avatars that are already in the list will be removed by removeMutedAVsLights
                continue;
            }
            F32 dist = calc_light_dist(light, cam_pos, max_dist);
            if (dist >= max_dist)
            {
                continue;
            }
            new_nearby_lights.insert(Light(drawable, dist, 0.f));
            if (!LLPipeline::sRenderDeferred && new_nearby_lights.size() > (U32)MAX_LOCAL_LIGHTS)
            {
                new_nearby_lights.erase(--new_nearby_lights.end());
                const Light& last = *new_nearby_lights.rbegin();
                max_dist = last.dist;
            }
        }

        // INSERT ANY NEW LIGHTS
        for (light_set_t::iterator iter = new_nearby_lights.begin();
             iter != new_nearby_lights.end(); iter++)
        {
            const Light* light = &(*iter);
            if (LLPipeline::sRenderDeferred || mNearbyLights.size() < (U32)MAX_LOCAL_LIGHTS)
            {
                mNearbyLights.insert(*light);
                ((LLDrawable*) light->drawable)->setState(LLDrawable::NEARBY_LIGHT);
            }
            else
            {
                // crazy cast so that we can overwrite the fade value
                // even though gcc enforces sets as const
                // (fade value doesn't affect sort so this is safe)
                Light* farthest_light = (const_cast<Light*>(&(*(mNearbyLights.rbegin()))));
                if (light->dist < farthest_light->dist)
                {
                    // mark light to fade out
                    // visibility goes down from -0 to -LIGHT_FADE_TIME.
                    //
                    // This is a mess, but for now it needs to be in sync
                    // with fade code above. Ex: code above detects distance < max,
                    // sets fade time to positive, this code then detects closer
                    // lights and sets fade time negative, fully compensating
                    // for the code above
                    if (farthest_light->fade >= LIGHT_FADE_TIME)
                    {
                        farthest_light->fade = -0.0001f; // was fully visible
                    }
                    else if (farthest_light->fade >= 0)
                    {
                        farthest_light->fade -= LIGHT_FADE_TIME;
                    }
                }
                else
                {
                    break; // none of the other lights are closer
                }
            }
        }

        //mark nearby lights not-removable.
        for (light_set_t::iterator iter = mNearbyLights.begin();
             iter != mNearbyLights.end(); iter++)
        {
            const Light* light = &(*iter);
            ((LLViewerOctreeEntryData*) light->drawable)->setVisible();
        }
    }
}

void LLPipeline::setupHWLights()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    assertInitialized();

    if (LLPipeline::sRenderingHUDs)
    {
        return;
    }

    F32 light_scale = 1.f;

    if (gCubeSnapshot && !mHeroProbeManager.isRenderingPlanarMirror())
    { //darken local lights when probe ambiance is above 1
        light_scale = mReflectionMapManager.mLightScale;
    }


    LLEnvironment& environment = LLEnvironment::instance();
    LLSettingsSky::ptr_t psky = environment.getCurrentSky();

    // Ambient
    LLColor4 ambient = psky->getTotalAmbient();

    gGL.setAmbientLightColor(ambient);

    bool sun_up  = environment.getIsSunUp();
    bool moon_up = environment.getIsMoonUp();

    // Light 0 = Sun or Moon (All objects)
    {
        LLVector4 sun_dir(environment.getSunDirection(), 0.0f);
        LLVector4 moon_dir(environment.getMoonDirection(), 0.0f);

        mSunDir.setVec(sun_dir);
        mMoonDir.setVec(moon_dir);

        mSunDiffuse.setVec(psky->getSunlightColor());
        mMoonDiffuse.setVec(psky->getMoonlightColor());

        F32 max_color = llmax(mSunDiffuse.mV[0], mSunDiffuse.mV[1], mSunDiffuse.mV[2]);
        if (max_color > 1.f)
        {
            mSunDiffuse *= 1.f/max_color;
        }
        mSunDiffuse.clamp();

        max_color = llmax(mMoonDiffuse.mV[0], mMoonDiffuse.mV[1], mMoonDiffuse.mV[2]);
        if (max_color > 1.f)
        {
            mMoonDiffuse *= 1.f/max_color;
        }
        mMoonDiffuse.clamp();

        // prevent underlighting from having neither lightsource facing us
        if (!sun_up && !moon_up)
        {
            mSunDiffuse.setVec(LLColor4(0.0, 0.0, 0.0, 1.0));
            mMoonDiffuse.setVec(LLColor4(0.0, 0.0, 0.0, 1.0));
            mSunDir.setVec(LLVector4(0.0, 1.0, 0.0, 0.0));
            mMoonDir.setVec(LLVector4(0.0, 1.0, 0.0, 0.0));
        }

        LLVector4 light_dir = sun_up ? mSunDir : mMoonDir;

        mHWLightColors[0] = sun_up ? mSunDiffuse : mMoonDiffuse;

        LLLightState* light = gGL.getLight(0);
        light->setPosition(light_dir);

        light->setSunPrimary(sun_up);
        light->setDiffuse(mHWLightColors[0]);
        light->setDiffuseB(mMoonDiffuse);
        light->setAmbient(psky->getTotalAmbient());
        light->setSpecular(LLColor4::black);
        light->setConstantAttenuation(1.f);
        light->setLinearAttenuation(0.f);
        light->setQuadraticAttenuation(0.f);
        light->setSpotExponent(0.f);
        light->setSpotCutoff(180.f);
    }

    // Light 1 = Backlight (for avatars)
    // (set by enableLightsAvatar)

    S32 cur_light = 2;

    // Nearby lights = LIGHT 2-7

    mLightMovingMask = 0;

    static LLCachedControl<S32> local_light_count(gSavedSettings, "RenderLocalLightCount", 256);

    if (local_light_count >= 1)
    {
        for (light_set_t::iterator iter = mNearbyLights.begin();
             iter != mNearbyLights.end(); ++iter)
        {
            LLDrawable* drawable = iter->drawable;
            LLVOVolume* light = drawable->getVOVolume();
            if (!light)
            {
                continue;
            }

            if (light->isAttachment())
            {
                if (!sRenderAttachedLights)
                {
                    continue;
                }
            }

            if (drawable->isState(LLDrawable::ACTIVE))
            {
                mLightMovingMask |= (1<<cur_light);
            }

            //send linear light color to shader
            LLColor4  light_color = light->getLightLinearColor() * light_scale;
            light_color.mV[3] = 0.0f;

            F32 fade = iter->fade;
            if (fade < LIGHT_FADE_TIME)
            {
                // fade in/out light
                if (fade >= 0.f)
                {
                    fade = fade / LIGHT_FADE_TIME;
                    ((Light*) (&(*iter)))->fade += gFrameIntervalSeconds.value();
                }
                else
                {
                    fade = 1.f + fade / LIGHT_FADE_TIME;
                    ((Light*) (&(*iter)))->fade -= gFrameIntervalSeconds.value();
                }
                fade = llclamp(fade,0.f,1.f);
                light_color *= fade;
            }

            if (light_color.magVecSquared() < 0.001f)
            {
                continue;
            }

            LLVector3 light_pos(light->getRenderPosition());
            LLVector4 light_pos_gl(light_pos, 1.0f);

            F32 adjusted_radius = light->getLightRadius() * (sRenderDeferred ? 1.5f : 1.0f);
            if (adjusted_radius <= 0.001f)
            {
                continue;
            }

            F32 x = (3.f * (1.f + (light->getLightFalloff() * 2.0f)));  // why this magic?  probably trying to match a historic behavior.
            F32 linatten = x / adjusted_radius;                         // % of brightness at radius

            mHWLightColors[cur_light] = light_color;
            LLLightState* light_state = gGL.getLight(cur_light);

            light_state->setPosition(light_pos_gl);
            light_state->setDiffuse(light_color);
            light_state->setAmbient(LLColor4::black);
            light_state->setConstantAttenuation(0.f);
            light_state->setSize(light->getLightRadius() * 1.5f);
            light_state->setFalloff(light->getLightFalloff(DEFERRED_LIGHT_FALLOFF));

            if (sRenderDeferred)
            {
                light_state->setLinearAttenuation(linatten);
                light_state->setQuadraticAttenuation(light->getLightFalloff(DEFERRED_LIGHT_FALLOFF) + 1.f); // get falloff to match for forward deferred rendering lights
            }
            else
            {
                light_state->setLinearAttenuation(linatten);
                light_state->setQuadraticAttenuation(0.f);
            }


            if (light->isLightSpotlight() // directional (spot-)light
                && (LLPipeline::sRenderDeferred || RenderSpotLightsInNondeferred)) // these are only rendered as GL spotlights if we're in deferred rendering mode *or* the setting forces them on
            {
                LLQuaternion quat = light->getRenderRotation();
                LLVector3 at_axis(0,0,-1); // this matches deferred rendering's object light direction
                at_axis *= quat;

                light_state->setSpotDirection(at_axis);
                light_state->setSpotCutoff(90.f);
                light_state->setSpotExponent(2.f);

                LLVector3 spotParams = light->getSpotLightParams();

                const LLColor4 specular(0.f, 0.f, 0.f, spotParams[2]);
                light_state->setSpecular(specular);
            }
            else // omnidirectional (point) light
            {
                light_state->setSpotExponent(0.f);
                light_state->setSpotCutoff(180.f);

                // we use specular.z = 1.0 as a cheap hack for the shaders to know that this is omnidirectional rather than a spotlight
                const LLColor4 specular(0.f, 0.f, 1.f, 0.f);
                light_state->setSpecular(specular);
            }
            cur_light++;
            if (cur_light >= 8)
            {
                break; // safety
            }
        }
    }
    for ( ; cur_light < 8 ; cur_light++)
    {
        mHWLightColors[cur_light] = LLColor4::black;
        LLLightState* light = gGL.getLight(cur_light);
        light->setSunPrimary(true);
        light->setDiffuse(LLColor4::black);
        light->setAmbient(LLColor4::black);
        light->setSpecular(LLColor4::black);
    }

    // Bookmark comment to allow searching for mSpecialRenderMode == 3 (avatar edit mode),
    // prev site of forward (non-deferred) character light injection, removed by SL-13522 09/20

    // Init GL state
    for (S32 i = 0; i < 8; ++i)
    {
        gGL.getLight(i)->disable();
    }
    mLightMask = 0;
}

void LLPipeline::enableLights(U32 mask)
{
    assertInitialized();

    if (mLightMask != mask)
    {
        stop_glerror();
        if (mask)
        {
            stop_glerror();
            for (S32 i=0; i<8; i++)
            {
                LLLightState* light = gGL.getLight(i);
                if (mask & (1<<i))
                {
                    light->enable();
                    light->setDiffuse(mHWLightColors[i]);
                }
                else
                {
                    light->disable();
                    light->setDiffuse(LLColor4::black);
                }
            }
            stop_glerror();
        }
        mLightMask = mask;
        stop_glerror();
    }
}

void LLPipeline::enableLightsDynamic()
{
    assertInitialized();
    U32 mask = 0xff & (~2); // Local lights
    enableLights(mask);

    if (isAgentAvatarValid())
    {
        if (gAgentAvatarp->mSpecialRenderMode == 0) // normal
        {
            gPipeline.enableLightsAvatar();
        }
        else if (gAgentAvatarp->mSpecialRenderMode == 2)  // anim preview
        {
            gPipeline.enableLightsAvatarEdit(LLColor4(0.7f, 0.6f, 0.3f, 1.f));
        }
    }
}

void LLPipeline::enableLightsAvatar()
{
    U32 mask = 0xff; // All lights
    setupAvatarLights(false);
    enableLights(mask);
}

void LLPipeline::enableLightsPreview()
{
    disableLights();

    LLColor4 ambient = PreviewAmbientColor;
    gGL.setAmbientLightColor(ambient);

    LLColor4 diffuse0 = PreviewDiffuse0;
    LLColor4 specular0 = PreviewSpecular0;
    LLColor4 diffuse1 = PreviewDiffuse1;
    LLColor4 specular1 = PreviewSpecular1;
    LLColor4 diffuse2 = PreviewDiffuse2;
    LLColor4 specular2 = PreviewSpecular2;

    LLVector3 dir0 = PreviewDirection0;
    LLVector3 dir1 = PreviewDirection1;
    LLVector3 dir2 = PreviewDirection2;

    dir0.normVec();
    dir1.normVec();
    dir2.normVec();

    LLVector4 light_pos(dir0, 0.0f);

    LLLightState* light = gGL.getLight(1);

    light->enable();
    light->setPosition(light_pos);
    light->setDiffuse(diffuse0);
    light->setAmbient(ambient);
    light->setSpecular(specular0);
    light->setSpotExponent(0.f);
    light->setSpotCutoff(180.f);

    light_pos = LLVector4(dir1, 0.f);

    light = gGL.getLight(2);
    light->enable();
    light->setPosition(light_pos);
    light->setDiffuse(diffuse1);
    light->setAmbient(ambient);
    light->setSpecular(specular1);
    light->setSpotExponent(0.f);
    light->setSpotCutoff(180.f);

    light_pos = LLVector4(dir2, 0.f);
    light = gGL.getLight(3);
    light->enable();
    light->setPosition(light_pos);
    light->setDiffuse(diffuse2);
    light->setAmbient(ambient);
    light->setSpecular(specular2);
    light->setSpotExponent(0.f);
    light->setSpotCutoff(180.f);
}


void LLPipeline::enableLightsAvatarEdit(const LLColor4& color)
{
    U32 mask = 0x2002; // Avatar backlight only, set ambient
    setupAvatarLights(true);
    enableLights(mask);

    gGL.setAmbientLightColor(color);
}

void LLPipeline::enableLightsFullbright()
{
    assertInitialized();
    U32 mask = 0x1000; // Non-0 mask, set ambient
    enableLights(mask);
}

void LLPipeline::disableLights()
{
    enableLights(0); // no lighting (full bright)
}

//============================================================================

class LLMenuItemGL;
class LLInvFVBridge;
struct cat_folder_pair;
class LLVOBranch;
class LLVOLeaf;

void LLPipeline::findReferences(LLDrawable *drawablep)
{
    assertInitialized();
    if (mLights.find(drawablep) != mLights.end())
    {
        LL_INFOS() << "In mLights" << LL_ENDL;
    }
    if (std::find(mMovedList.begin(), mMovedList.end(), drawablep) != mMovedList.end())
    {
        LL_INFOS() << "In mMovedList" << LL_ENDL;
    }
    if (std::find(mShiftList.begin(), mShiftList.end(), drawablep) != mShiftList.end())
    {
        LL_INFOS() << "In mShiftList" << LL_ENDL;
    }
    if (mRetexturedList.find(drawablep) != mRetexturedList.end())
    {
        LL_INFOS() << "In mRetexturedList" << LL_ENDL;
    }

    if (std::find(mBuildQ1.begin(), mBuildQ1.end(), drawablep) != mBuildQ1.end())
    {
        LL_INFOS() << "In mBuildQ1" << LL_ENDL;
    }

    S32 count;

    count = gObjectList.findReferences(drawablep);
    if (count)
    {
        LL_INFOS() << "In other drawables: " << count << " references" << LL_ENDL;
    }
}

bool LLPipeline::verify()
{
    bool ok = assertInitialized();
    if (ok)
    {
        for (pool_set_t::iterator iter = mPools.begin(); iter != mPools.end(); ++iter)
        {
            LLDrawPool *poolp = *iter;
            if (!poolp->verify())
            {
                ok = false;
            }
        }
    }

    if (!ok)
    {
        LL_WARNS() << "Pipeline verify failed!" << LL_ENDL;
    }
    return ok;
}

//////////////////////////////
//
// Collision detection
//
//

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *  A method to compute a ray-AABB intersection.
 *  Original code by Andrew Woo, from "Graphics Gems", Academic Press, 1990
 *  Optimized code by Pierre Terdiman, 2000 (~20-30% faster on my Celeron 500)
 *  Epsilon value added by Klaus Hartmann. (discarding it saves a few cycles only)
 *
 *  Hence this version is faster as well as more robust than the original one.
 *
 *  Should work provided:
 *  1) the integer representation of 0.0f is 0x00000000
 *  2) the sign bit of the float is the most significant one
 *
 *  Report bugs: p.terdiman@codercorner.com
 *
 *  \param      aabb        [in] the axis-aligned bounding box
 *  \param      origin      [in] ray origin
 *  \param      dir         [in] ray direction
 *  \param      coord       [out] impact coordinates
 *  \return     true if ray intersects AABB
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//#define RAYAABB_EPSILON 0.00001f
#define IR(x)   ((U32&)x)

bool LLRayAABB(const LLVector3 &center, const LLVector3 &size, const LLVector3& origin, const LLVector3& dir, LLVector3 &coord, F32 epsilon)
{
    bool Inside = true;
    LLVector3 MinB = center - size;
    LLVector3 MaxB = center + size;
    LLVector3 MaxT;
    MaxT.mV[VX]=MaxT.mV[VY]=MaxT.mV[VZ]=-1.0f;

    // Find candidate planes.
    for(U32 i=0;i<3;i++)
    {
        if(origin.mV[i] < MinB.mV[i])
        {
            coord.mV[i] = MinB.mV[i];
            Inside      = false;

            // Calculate T distances to candidate planes
            if(IR(dir.mV[i]))   MaxT.mV[i] = (MinB.mV[i] - origin.mV[i]) / dir.mV[i];
        }
        else if(origin.mV[i] > MaxB.mV[i])
        {
            coord.mV[i] = MaxB.mV[i];
            Inside      = false;

            // Calculate T distances to candidate planes
            if(IR(dir.mV[i]))   MaxT.mV[i] = (MaxB.mV[i] - origin.mV[i]) / dir.mV[i];
        }
    }

    // Ray origin inside bounding box
    if(Inside)
    {
        coord = origin;
        return true;
    }

    // Get largest of the maxT's for final choice of intersection
    U32 WhichPlane = 0;
    if(MaxT.mV[1] > MaxT.mV[WhichPlane])    WhichPlane = 1;
    if(MaxT.mV[2] > MaxT.mV[WhichPlane])    WhichPlane = 2;

    // Check final candidate actually inside box
    if(IR(MaxT.mV[WhichPlane])&0x80000000) return false;

    for(U32 i=0;i<3;i++)
    {
        if(i!=WhichPlane)
        {
            coord.mV[i] = origin.mV[i] + MaxT.mV[WhichPlane] * dir.mV[i];
            if (epsilon > 0)
            {
                if(coord.mV[i] < MinB.mV[i] - epsilon || coord.mV[i] > MaxB.mV[i] + epsilon)    return false;
            }
            else
            {
                if(coord.mV[i] < MinB.mV[i] || coord.mV[i] > MaxB.mV[i])    return false;
            }
        }
    }
    return true;    // ray hits box
}

//////////////////////////////
//
// Macros, functions, and inline methods from other classes
//
//

void LLPipeline::setLight(LLDrawable *drawablep, bool is_light)
{
    if (drawablep && assertInitialized())
    {
        if (is_light)
        {
            mLights.insert(drawablep);
            drawablep->setState(LLDrawable::LIGHT);
        }
        else
        {
            drawablep->clearState(LLDrawable::LIGHT);
            mLights.erase(drawablep);
        }
    }
}

//static
void LLPipeline::toggleRenderType(U32 type)
{
    gPipeline.mRenderTypeEnabled[type] = !gPipeline.mRenderTypeEnabled[type];
    if (type == LLPipeline::RENDER_TYPE_WATER)
    {
        gPipeline.mRenderTypeEnabled[LLPipeline::RENDER_TYPE_VOIDWATER] = !gPipeline.mRenderTypeEnabled[LLPipeline::RENDER_TYPE_VOIDWATER];
    }
}

//static
void LLPipeline::toggleRenderTypeControl(U32 type)
{
    gPipeline.toggleRenderType(type);
}

//static
bool LLPipeline::hasRenderTypeControl(U32 type)
{
    return gPipeline.hasRenderType(type);
}

// Allows UI items labeled "Hide foo" instead of "Show foo"
//static
bool LLPipeline::toggleRenderTypeControlNegated(S32 type)
{
    return !gPipeline.hasRenderType(type);
}

//static
void LLPipeline::toggleRenderDebug(U64 bit)
{
    if (gPipeline.hasRenderDebugMask(bit))
    {
        LL_INFOS() << "Toggling render debug mask " << std::hex << bit << " off" << std::dec << LL_ENDL;
    }
    else
    {
        LL_INFOS() << "Toggling render debug mask " << std::hex << bit << " on" << std::dec << LL_ENDL;
    }
    gPipeline.mRenderDebugMask ^= bit;
}


//static
bool LLPipeline::toggleRenderDebugControl(U64 bit)
{
    return gPipeline.hasRenderDebugMask(bit);
}

//static
void LLPipeline::toggleRenderDebugFeature(U32 bit)
{
    gPipeline.mRenderDebugFeatureMask ^= bit;
}


//static
bool LLPipeline::toggleRenderDebugFeatureControl(U32 bit)
{
    return gPipeline.hasRenderDebugFeatureMask(bit);
}

void LLPipeline::setRenderDebugFeatureControl(U32 bit, bool value)
{
    if (value)
    {
        gPipeline.mRenderDebugFeatureMask |= bit;
    }
    else
    {
        gPipeline.mRenderDebugFeatureMask &= !bit;
    }
}

void LLPipeline::pushRenderDebugFeatureMask()
{
    mRenderDebugFeatureStack.push(mRenderDebugFeatureMask);
}

void LLPipeline::popRenderDebugFeatureMask()
{
    if (mRenderDebugFeatureStack.empty())
    {
        LL_ERRS() << "Depleted render feature stack." << LL_ENDL;
    }

    mRenderDebugFeatureMask = mRenderDebugFeatureStack.top();
    mRenderDebugFeatureStack.pop();
}

// static
void LLPipeline::setRenderScriptedBeacons(bool val)
{
    sRenderScriptedBeacons = val;
}

// static
void LLPipeline::toggleRenderScriptedBeacons()
{
    sRenderScriptedBeacons = !sRenderScriptedBeacons;
}

// static
bool LLPipeline::getRenderScriptedBeacons()
{
    return sRenderScriptedBeacons;
}

// static
void LLPipeline::setRenderScriptedTouchBeacons(bool val)
{
    sRenderScriptedTouchBeacons = val;
}

// static
void LLPipeline::toggleRenderScriptedTouchBeacons()
{
    sRenderScriptedTouchBeacons = !sRenderScriptedTouchBeacons;
}

// static
bool LLPipeline::getRenderScriptedTouchBeacons()
{
    return sRenderScriptedTouchBeacons;
}

// static
void LLPipeline::setRenderMOAPBeacons(bool val)
{
    sRenderMOAPBeacons = val;
}

// static
void LLPipeline::toggleRenderMOAPBeacons()
{
    sRenderMOAPBeacons = !sRenderMOAPBeacons;
}

// static
bool LLPipeline::getRenderMOAPBeacons()
{
    return sRenderMOAPBeacons;
}

// static
void LLPipeline::setRenderPhysicalBeacons(bool val)
{
    sRenderPhysicalBeacons = val;
}

// static
void LLPipeline::toggleRenderPhysicalBeacons()
{
    sRenderPhysicalBeacons = !sRenderPhysicalBeacons;
}

// static
bool LLPipeline::getRenderPhysicalBeacons()
{
    return sRenderPhysicalBeacons;
}

// static
void LLPipeline::setRenderParticleBeacons(bool val)
{
    sRenderParticleBeacons = val;
}

// static
void LLPipeline::toggleRenderParticleBeacons()
{
    sRenderParticleBeacons = !sRenderParticleBeacons;
}

// static
bool LLPipeline::getRenderParticleBeacons()
{
    return sRenderParticleBeacons;
}

// static
void LLPipeline::setRenderSoundBeacons(bool val)
{
    sRenderSoundBeacons = val;
}

// static
void LLPipeline::toggleRenderSoundBeacons()
{
    sRenderSoundBeacons = !sRenderSoundBeacons;
}

// static
bool LLPipeline::getRenderSoundBeacons()
{
    return sRenderSoundBeacons;
}

// static
void LLPipeline::setRenderBeacons(bool val)
{
    sRenderBeacons = val;
}

// static
void LLPipeline::toggleRenderBeacons()
{
    sRenderBeacons = !sRenderBeacons;
}

// static
bool LLPipeline::getRenderBeacons()
{
    return sRenderBeacons;
}

// static
void LLPipeline::setRenderHighlights(bool val)
{
    sRenderHighlight = val;
}

// static
void LLPipeline::toggleRenderHighlights()
{
    sRenderHighlight = !sRenderHighlight;
}

// static
bool LLPipeline::getRenderHighlights()
{
    return sRenderHighlight;
}

// <FS:PP> FIRE-33085 Region corner markers
void LLPipeline::setRenderRegionCornerBeacons(bool val)
{
    sRenderRegionCornerBeacons = val;
}

void LLPipeline::toggleRenderRegionCornerBeacons()
{
    sRenderRegionCornerBeacons = !sRenderRegionCornerBeacons;
}

bool LLPipeline::getRenderRegionCornerBeacons()
{
    return sRenderRegionCornerBeacons;
}
// </FS:PP>

// static
void LLPipeline::setRenderHighlightTextureChannel(LLRender::eTexIndex channel)
{
    if (channel != sRenderHighlightTextureChannel)
    {
        sRenderHighlightTextureChannel = channel;
    }
}

LLVOPartGroup* LLPipeline::lineSegmentIntersectParticle(const LLVector4a& start, const LLVector4a& end, LLVector4a* intersection,
                                                        S32* face_hit)
{
    LLVector4a local_end = end;

    LLVector4a position;

    LLDrawable* drawable = NULL;

    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;

        LLSpatialPartition* part = region->getSpatialPartition(LLViewerRegion::PARTITION_PARTICLE);
        if (part && hasRenderType(part->mDrawableType))
        {
            LLDrawable* hit = part->lineSegmentIntersect(start, local_end, true, false, true, false, face_hit, &position, NULL, NULL, NULL);
            if (hit)
            {
                drawable = hit;
                local_end = position;
            }
        }
    }

    LLVOPartGroup* ret = NULL;
    if (drawable)
    {
        //make sure we're returning an LLVOPartGroup
        llassert(drawable->getVObj()->getPCode() == LLViewerObject::LL_VO_PART_GROUP);
        ret = (LLVOPartGroup*) drawable->getVObj().get();
    }

    if (intersection)
    {
        *intersection = position;
    }

    return ret;
}

LLViewerObject* LLPipeline::lineSegmentIntersectInWorld(const LLVector4a& start, const LLVector4a& end,
                                                        bool pick_transparent,
                                                        bool pick_rigged,
                                                        bool pick_unselectable,
                                                        bool pick_reflection_probe,
                                                        S32* face_hit,
                                                        S32* gltf_node_hit,
                                                        S32* gltf_primitive_hit,
                                                        LLVector4a* intersection,         // return the intersection point
                                                        LLVector2* tex_coord,            // return the texture coordinates of the intersection point
                                                        LLVector4a* normal,               // return the surface normal at the intersection point
                                                        LLVector4a* tangent             // return the surface tangent at the intersection point
    )
{
    LLDrawable* drawable = NULL;

    LLVector4a local_end = end;

    LLVector4a position;

    sPickAvatar = false; //! LLToolMgr::getInstance()->inBuildMode();

    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;

        for (U32 j = 0; j < LLViewerRegion::NUM_PARTITIONS; j++)
        {
            if ((j == LLViewerRegion::PARTITION_VOLUME) ||
                (j == LLViewerRegion::PARTITION_BRIDGE) ||
                (j == LLViewerRegion::PARTITION_AVATAR) || // for attachments
                (j == LLViewerRegion::PARTITION_CONTROL_AV) ||
                (j == LLViewerRegion::PARTITION_TERRAIN) ||
                (j == LLViewerRegion::PARTITION_TREE) ||
                (j == LLViewerRegion::PARTITION_GRASS))  // only check these partitions for now
            {
                LLSpatialPartition* part = region->getSpatialPartition(j);
                if (part && hasRenderType(part->mDrawableType))
                {
                    LLDrawable* hit = part->lineSegmentIntersect(start, local_end, pick_transparent, pick_rigged, pick_unselectable, pick_reflection_probe, face_hit, &position, tex_coord, normal, tangent);
                    if (hit)
                    {
                        drawable = hit;
                        local_end = position;
                    }
                }
            }
        }
    }

    if (!sPickAvatar)
    {
        //save hit info in case we need to restore
        //due to attachment override
        LLVector4a local_normal;
        LLVector4a local_tangent;
        LLVector2 local_texcoord;
        S32 local_face_hit = -1;

        if (face_hit)
        {
            local_face_hit = *face_hit;
        }
        if (tex_coord)
        {
            local_texcoord = *tex_coord;
        }
        if (tangent)
        {
            local_tangent = *tangent;
        }
        else
        {
            local_tangent.clear();
        }
        if (normal)
        {
            local_normal = *normal;
        }
        else
        {
            local_normal.clear();
        }

        const F32 ATTACHMENT_OVERRIDE_DIST = 0.1f;

        //check against avatars
        sPickAvatar = true;
        for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
                iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
        {
            LLViewerRegion* region = *iter;

            LLSpatialPartition* part = region->getSpatialPartition(LLViewerRegion::PARTITION_AVATAR);
            if (part && hasRenderType(part->mDrawableType))
            {
                LLDrawable* hit = part->lineSegmentIntersect(start, local_end, pick_transparent, pick_rigged, pick_unselectable, pick_reflection_probe, face_hit, &position, tex_coord, normal, tangent);
                if (hit)
                {
                    LLVector4a delta;
                    delta.setSub(position, local_end);

                    if (!drawable ||
                        !drawable->getVObj()->isAttachment() ||
                        delta.getLength3().getF32() > ATTACHMENT_OVERRIDE_DIST)
                    { //avatar overrides if previously hit drawable is not an attachment or
                      //attachment is far enough away from detected intersection
                        drawable = hit;
                        local_end = position;
                    }
                    else
                    { //prioritize attachments over avatars
                        position = local_end;

                        if (face_hit)
                        {
                            *face_hit = local_face_hit;
                        }
                        if (tex_coord)
                        {
                            *tex_coord = local_texcoord;
                        }
                        if (tangent)
                        {
                            *tangent = local_tangent;
                        }
                        if (normal)
                        {
                            *normal = local_normal;
                        }
                    }
                }
            }
        }
    }

    // check all avatar nametags (silly, isn't it?)
    for (LLCharacter* character : LLCharacter::sInstances)
    {
        LLVOAvatar* avatar = (LLVOAvatar*)character;
        if (avatar->mNameText.notNull() &&
            avatar->mNameText->lineSegmentIntersect(start, local_end, position))
        {
            drawable = avatar->mDrawable;
            local_end = position;
        }
    }

    S32 node_hit = -1;
    S32 primitive_hit = -1;
    LLDrawable* hit = LL::GLTFSceneManager::instance().lineSegmentIntersect(start, local_end, pick_transparent, pick_rigged, pick_unselectable, pick_reflection_probe, &node_hit, &primitive_hit, &position, tex_coord, normal, tangent);
    if (hit)
    {
        drawable = hit;
        local_end = position;
    }

    if (gltf_node_hit)
    {
        *gltf_node_hit = node_hit;
    }

    if (gltf_primitive_hit)
    {
        *gltf_primitive_hit = primitive_hit;
    }

    if (intersection)
    {
        *intersection = position;
    }

    return drawable ? drawable->getVObj().get() : NULL;
}

LLViewerObject* LLPipeline::lineSegmentIntersectInHUD(const LLVector4a& start, const LLVector4a& end,
                                                      bool pick_transparent,
                                                      S32* face_hit,
                                                      LLVector4a* intersection,         // return the intersection point
                                                      LLVector2* tex_coord,            // return the texture coordinates of the intersection point
                                                      LLVector4a* normal,               // return the surface normal at the intersection point
                                                      LLVector4a* tangent               // return the surface tangent at the intersection point
    )
{
    LLDrawable* drawable = NULL;

    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
            iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;

        bool toggle = false;
        if (!hasRenderType(LLPipeline::RENDER_TYPE_HUD))
        {
            toggleRenderType(LLPipeline::RENDER_TYPE_HUD);
            toggle = true;
        }

        LLSpatialPartition* part = region->getSpatialPartition(LLViewerRegion::PARTITION_HUD);
        if (part)
        {
            LLDrawable* hit = part->lineSegmentIntersect(start, end, pick_transparent, false, true, false, face_hit, intersection, tex_coord, normal, tangent);
            if (hit)
            {
                drawable = hit;
            }
        }

        if (toggle)
        {
            toggleRenderType(LLPipeline::RENDER_TYPE_HUD);
        }
    }
    return drawable ? drawable->getVObj().get() : NULL;
}

LLSpatialPartition* LLPipeline::getSpatialPartition(LLViewerObject* vobj)
{
    if (vobj)
    {
        LLViewerRegion* region = vobj->getRegion();
        if (region)
        {
            return region->getSpatialPartition(vobj->getPartitionType());
        }
    }
    return NULL;
}

void LLPipeline::resetVertexBuffers(LLDrawable* drawable)
{
    if (!drawable)
    {
        return;
    }

    for (S32 i = 0; i < drawable->getNumFaces(); i++)
    {
        LLFace* facep = drawable->getFace(i);
        if (facep)
        {
            facep->clearVertexBuffer();
        }
    }
}

void LLPipeline::renderObjects(U32 type, bool texture, bool batch_texture, bool rigged)
{
    assertInitialized();
    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;

    if (rigged)
    {
        mSimplePool->pushRiggedBatches(type + 1, texture, batch_texture);
    }
    else
    {
        mSimplePool->pushBatches(type, texture, batch_texture);
    }

    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;
}

void LLPipeline::renderGLTFObjects(U32 type, bool texture, bool rigged)
{
    assertInitialized();
    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;

    if (rigged)
    {
        mSimplePool->pushRiggedGLTFBatches(type + 1, texture);
    }
    else
    {
        mSimplePool->pushGLTFBatches(type, texture);
    }

    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;

    if (!rigged)
    {
#if !LL_WINDOWS
        firedodo_directional_shadow_capture::skippedCustomGLTF();
#endif
        LL::GLTFSceneManager::instance().renderOpaque();
    }
    else
    {
#if !LL_WINDOWS
        firedodo_directional_shadow_capture::skippedCustomGLTF();
#endif
        LL::GLTFSceneManager::instance().render(true, true);
    }
}

// Currently only used for shadows -Cosmic,2023-04-19
void LLPipeline::renderAlphaObjects(bool rigged)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    assertInitialized();
    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;
    S32 sun_up = LLEnvironment::instance().getIsSunUp() ? 1 : 0;
    U32 target_width = LLRenderTarget::sCurResX;
    U32 type = LLRenderPass::PASS_ALPHA;
    // for gDeferredShadowAlphaMaskProgram
    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin;
    // for gDeferredShadowGLTFAlphaBlendProgram
    const LLVOAvatar* lastAvatarGLTF = nullptr;
    U64 lastMeshIdGLTF = 0;
    bool skipLastSkinGLTF;
    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);

    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
        LLDrawInfo* pparams = *i;
        LLCullResult::increment_iterator(i, end);

        if (rigged != (pparams->mAvatar != nullptr))
        {
            // Pool contains both rigged and non-rigged DrawInfos. Only draw
            // the objects we're interested in in this pass.
            continue;
        }

        if (rigged)
        {
            if (pparams->mGLTFMaterial)
            {
                gDeferredShadowGLTFAlphaBlendProgram.bind(rigged);
                LLGLSLShader::sCurBoundShaderPtr->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up);
                LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::DEFERRED_SHADOW_TARGET_WIDTH, (float)target_width);
                LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(ALPHA_BLEND_CUTOFF);
                LLRenderPass::pushRiggedGLTFBatch(*pparams, lastAvatarGLTF, lastMeshIdGLTF, skipLastSkinGLTF);
            }
            else
            {
                gDeferredShadowAlphaMaskProgram.bind(rigged);
                LLGLSLShader::sCurBoundShaderPtr->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up);
                LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::DEFERRED_SHADOW_TARGET_WIDTH, (float)target_width);
                LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(ALPHA_BLEND_CUTOFF);
                if (mSimplePool->uploadMatrixPalette(pparams->mAvatar, pparams->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
                {
                    mSimplePool->pushBatch(*pparams, true, true);
                }
            }
        }
        else
        {
            if (pparams->mGLTFMaterial)
            {
                gDeferredShadowGLTFAlphaBlendProgram.bind(rigged);
                LLGLSLShader::sCurBoundShaderPtr->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up);
                LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::DEFERRED_SHADOW_TARGET_WIDTH, (float)target_width);
                LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(ALPHA_BLEND_CUTOFF);
                LLRenderPass::pushGLTFBatch(*pparams);
            }
            else
            {
                gDeferredShadowAlphaMaskProgram.bind(rigged);
                LLGLSLShader::sCurBoundShaderPtr->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up);
                LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::DEFERRED_SHADOW_TARGET_WIDTH, (float)target_width);
                LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(ALPHA_BLEND_CUTOFF);
                mSimplePool->pushBatch(*pparams, true, true);
            }
        }
    }

    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;
}

// Currently only used for shadows -Cosmic,2023-04-19
void LLPipeline::renderMaskedObjects(U32 type, bool texture, bool batch_texture, bool rigged)
{
    assertInitialized();
    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;
    if (rigged)
    {
        mAlphaMaskPool->pushRiggedMaskBatches(type+1, texture, batch_texture);
    }
    else
    {
        mAlphaMaskPool->pushMaskBatches(type, texture, batch_texture);
    }
    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;
}

// Currently only used for shadows -Cosmic,2023-04-19
void LLPipeline::renderFullbrightMaskedObjects(U32 type, bool texture, bool batch_texture, bool rigged)
{
    assertInitialized();
    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;
    if (rigged)
    {
        mFullbrightAlphaMaskPool->pushRiggedMaskBatches(type+1, texture, batch_texture);
    }
    else
    {
        mFullbrightAlphaMaskPool->pushMaskBatches(type, texture, batch_texture);
    }
    gGL.loadMatrix(gGLModelView);
    gGLLastMatrix = NULL;
}

void apply_cube_face_rotation(U32 face)
{
    switch (face)
    {
        case 0:
            gGL.rotatef(90.f, 0, 1, 0);
            gGL.rotatef(180.f, 1, 0, 0);
        break;
        case 2:
            gGL.rotatef(-90.f, 1, 0, 0);
        break;
        case 4:
            gGL.rotatef(180.f, 0, 1, 0);
            gGL.rotatef(180.f, 0, 0, 1);
        break;
        case 1:
            gGL.rotatef(-90.f, 0, 1, 0);
            gGL.rotatef(180.f, 1, 0, 0);
        break;
        case 3:
            gGL.rotatef(90, 1, 0, 0);
        break;
        case 5:
            gGL.rotatef(180, 0, 0, 1);
        break;
    }
}

void validate_framebuffer_object()
{
#if !LL_WINDOWS
    GLenum status;
    status = glCheckFramebufferStatus(GL_FRAMEBUFFER_EXT);
    switch(status)
    {
        case GL_FRAMEBUFFER_COMPLETE:
            //framebuffer OK, no error.
            break;
        case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT:
            // frame buffer not OK: probably means unsupported depth buffer format
            LL_ERRS() << "Framebuffer Incomplete Missing Attachment." << LL_ENDL;
            break;
        case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT:
            // frame buffer not OK: probably means unsupported depth buffer format
            LL_ERRS() << "Framebuffer Incomplete Attachment." << LL_ENDL;
            break;
        case GL_FRAMEBUFFER_UNSUPPORTED:
            /* choose different formats */
            LL_ERRS() << "Framebuffer unsupported." << LL_ENDL;
            break;
        default:
            LL_ERRS() << "Unknown framebuffer status." << LL_ENDL;
            break;
    }
#endif
}

void LLPipeline::bindScreenToTexture()
{

}

static LLTrace::BlockTimerStatHandle FTM_RENDER_BLOOM("Bloom");

void LLPipeline::visualizeBuffers(LLRenderTarget* src, LLRenderTarget* dst, U32 bufferIndex)
{
    dst->bindTarget();
    gDeferredBufferVisualProgram.bind();
    gDeferredBufferVisualProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src, false, LLTexUnit::TFO_BILINEAR, bufferIndex);

    static LLStaticHashedString mipLevel("mipLevel");
    if (RenderBufferVisualization != 4)
        gDeferredBufferVisualProgram.uniform1f(mipLevel, 0);
    else
        gDeferredBufferVisualProgram.uniform1f(mipLevel, 8);

    mScreenTriangleVB->setBuffer();
    mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
    gDeferredBufferVisualProgram.unbind();
    dst->flush();
}

void LLPipeline::generateLuminance(LLRenderTarget* src, LLRenderTarget* dst)
{
    // luminance sample and mipmap generation
    {
        LL_PROFILE_GPU_ZONE("luminance sample");

        dst->bindTarget();

        LLGLDepthTest depth(GL_FALSE, GL_FALSE);

        gLuminanceProgram.bind();

        static LLCachedControl<F32> diffuse_luminance_scale(gSavedSettings, "RenderDiffuseLuminanceScale", 1.0f);

        S32 channel = 0;
        channel = gLuminanceProgram.enableTexture(LLShaderMgr::DEFERRED_DIFFUSE);
        if (channel > -1)
        {
            src->bindTexture(0, channel, LLTexUnit::TFO_POINT);
        }

        channel = gLuminanceProgram.enableTexture(LLShaderMgr::DEFERRED_EMISSIVE);
        if (channel > -1)
        {
            mGlow[1].bindTexture(0, channel);
        }

        channel = gLuminanceProgram.enableTexture(LLShaderMgr::NORMAL_MAP);
        if (channel > -1)
        {
            // bind the normal map to get the environment mask
            mRT->deferredScreen.bindTexture(2, channel, LLTexUnit::TFO_POINT);
        }

        static LLStaticHashedString diffuse_luminance_scale_s("diffuse_luminance_scale");
        gLuminanceProgram.uniform1f(diffuse_luminance_scale_s, diffuse_luminance_scale);

        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
        dst->flush();

        // note -- unbind AFTER the glGenerateMipMap so time in generatemipmap can be profiled under "Luminance"
        // also note -- keep an eye on the performance of glGenerateMipmap, might need to replace it with a mip generation shader
        gLuminanceProgram.unbind();
    }
}

void LLPipeline::generateExposure(LLRenderTarget* src, LLRenderTarget* dst, bool use_history) {
    // exposure sample
    {
        LL_PROFILE_GPU_ZONE("exposure sample");

        if (use_history)
        {
            // copy last frame's exposure into mLastExposure
            mLastExposure.bindTarget();
            gCopyProgram.bind();
            gGL.getTexUnit(0)->bind(dst);

            mScreenTriangleVB->setBuffer();
            mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

            mLastExposure.flush();
        }

        dst->bindTarget();

        LLGLDepthTest depth(GL_FALSE, GL_FALSE);

        LLGLSLShader* shader;
        if (use_history)
        {
            shader = &gExposureProgram;
        }
        else
        {
            shader = &gExposureProgramNoFade;
        }

        shader->bind();

        S32 channel = shader->enableTexture(LLShaderMgr::DEFERRED_EMISSIVE);
        if (channel > -1)
        {
            src->bindTexture(0, channel, LLTexUnit::TFO_TRILINEAR);
        }

        if (use_history)
        {
            channel = shader->enableTexture(LLShaderMgr::EXPOSURE_MAP);
            if (channel > -1)
            {
                mLastExposure.bindTexture(0, channel);
            }
        }

        static LLStaticHashedString dt("dt");
        static LLStaticHashedString noiseVec("noiseVec");
        static LLStaticHashedString dynamic_exposure_params("dynamic_exposure_params");
        static LLStaticHashedString dynamic_exposure_params2("dynamic_exposure_params2");
        static LLStaticHashedString dynamic_exposure_e("dynamic_exposure_enabled");
        static LLCachedControl<bool> should_auto_adjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);
        static LLCachedControl<bool> dynamic_exposure_enabled(gSavedSettings, "RenderDynamicExposureEnabled", true);
        static LLCachedControl<F32> dynamic_exposure_coefficient(gSavedSettings, "RenderDynamicExposureCoefficient", 0.175f);
        static LLCachedControl<F32> dynamic_exposure_speed_error(gSavedSettings, "RenderDynamicExposureSpeedError", 0.1f);
        static LLCachedControl<F32> dynamic_exposure_speed_target(gSavedSettings, "RenderDynamicExposureSpeedTarget", 2.f);

        LLSettingsSky::ptr_t sky = LLEnvironment::instance().getCurrentSky();

        F32 probe_ambiance = LLEnvironment::instance().getCurrentSky()->getReflectionProbeAmbiance(should_auto_adjust());

        F32 exp_min = 1.f;
        F32 exp_max = 1.f;

        static LLCachedControl<bool> use_exposure_sky_settings(gSavedSettings, "RenderUseExposureSkySettings", false);

        if (use_exposure_sky_settings)
        {
            if (dynamic_exposure_enabled)
            {
                exp_min = sky->getHDROffset(should_auto_adjust()) - sky->getHDRMin(should_auto_adjust());
                exp_max = sky->getHDROffset(should_auto_adjust()) + sky->getHDRMax(should_auto_adjust());
            }
            else
            {
                exp_min = sky->getHDROffset(should_auto_adjust());
                exp_max = sky->getHDROffset(should_auto_adjust());
            }
        }
        else if (dynamic_exposure_enabled)
        {
            if (probe_ambiance > 0.f)
            {
                F32 hdr_scale = sqrtf(LLEnvironment::instance().getCurrentSky()->getGamma()) * 2.f;

                if (hdr_scale > 1.f)
                {
                    exp_min = 1.f / hdr_scale;
                    exp_max = hdr_scale;
                }
            }
        }

        shader->uniform1f(dt, gFrameIntervalSeconds);
        shader->uniform2f(noiseVec, ll_frand() * 2.0f - 1.0f, ll_frand() * 2.0f - 1.0f);
        shader->uniform4f(dynamic_exposure_params, dynamic_exposure_coefficient, exp_min, exp_max, dynamic_exposure_speed_error);
        shader->uniform4f(dynamic_exposure_params2, sky->getHDROffset(should_auto_adjust()), exp_min, exp_max, dynamic_exposure_speed_target);

        static LLStaticHashedString sCinematicEyeAdapt("cinematic_eye_adaptation");
        shader->uniform1i(sCinematicEyeAdapt, RenderCinematicEyeAdaptation ? 1 : 0);

        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

        if (use_history)
        {
            gGL.getTexUnit(channel)->unbind(mLastExposure.getUsage());
        }
        shader->unbind();
        dst->flush();
    }
}

extern LLPointer<LLImageGL> gEXRImage;

void LLPipeline::tonemap(LLRenderTarget* src, LLRenderTarget* dst, bool gamma_correct)
{
    LL_PROFILE_GPU_ZONE("tonemap");

    dst->bindTarget();
    // gamma correct lighting
    {
        static LLCachedControl<bool> buildNoPost(gSavedSettings, "RenderDisablePostProcessing", false);

        LLGLDepthTest depth(GL_FALSE, GL_FALSE);

        // Apply gamma correction to the frame here.

        static LLCachedControl<bool> should_auto_adjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);

        LLSettingsSky::ptr_t psky = LLEnvironment::instance().getCurrentSky();

        bool no_post = gSnapshotNoPost || psky->getReflectionProbeAmbiance(should_auto_adjust) == 0.f || (buildNoPost && gFloaterTools && gFloaterTools->isAvailable());
        LLGLSLShader* shader = nullptr;
        if(gamma_correct)
        {
            bool legacy_gamma = psky->getReflectionProbeAmbiance(should_auto_adjust) == 0.f;
            if(legacy_gamma)
            {
                shader = no_post ? &gNoPostTonemapLegacyGammaCorrectProgram : &gDeferredPostTonemapLegacyGammaCorrectProgram;
            }
            else
            {
                shader = no_post ? &gNoPostTonemapGammaCorrectProgram : &gDeferredPostTonemapGammaCorrectProgram;
            }
        }
        else
        {
            shader = no_post ? &gNoPostTonemapProgram : &gDeferredPostTonemapProgram;
        }

        shader->bind();

        S32 channel = 0;

        shader->bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src, false, LLTexUnit::TFO_POINT);

        shader->bindTexture(LLShaderMgr::EXPOSURE_MAP, &mExposureMap);

        shader->uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES, (GLfloat)src->getWidth(), (GLfloat)src->getHeight());

        static LLCachedControl<F32> exposure(gSavedSettings, "RenderExposure", 1.f);

        F32 e = llclamp(exposure(), 0.5f, 4.f);

        static LLStaticHashedString s_exposure("exposure");
        static LLStaticHashedString tonemap_mix("tonemap_mix");
        static LLStaticHashedString tonemap_type("tonemap_type");

        shader->uniform1f(s_exposure, e);

        static LLCachedControl<U32> tonemap_type_setting(gSavedSettings, "RenderTonemapType", 0U);
        shader->uniform1i(tonemap_type, tonemap_type_setting);
        shader->uniform1f(tonemap_mix, psky->getTonemapMix(should_auto_adjust()));

        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

        gGL.getTexUnit(channel)->unbind(src->getUsage());
        shader->unbind();
    }
    dst->flush();
}

void LLPipeline::gammaCorrect(LLRenderTarget* src, LLRenderTarget* dst)
{
    LL_PROFILE_GPU_ZONE("gamma correct");

    dst->bindTarget();
    // gamma correct lighting
    {
        LLGLDepthTest depth(GL_FALSE, GL_FALSE);

        static LLCachedControl<bool> buildNoPost(gSavedSettings, "RenderDisablePostProcessing", false);
        static LLCachedControl<bool> should_auto_adjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);

        LLSettingsSky::ptr_t psky = LLEnvironment::instance().getCurrentSky();
        LLGLSLShader& shader = psky->getReflectionProbeAmbiance(should_auto_adjust) == 0.f ? gLegacyPostGammaCorrectProgram :
            gDeferredPostGammaCorrectProgram;

        shader.bind();
        shader.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src, false, LLTexUnit::TFO_POINT);
        shader.uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES, (GLfloat)src->getWidth(), (GLfloat)src->getHeight());

        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

        shader.unbind();
    }
    dst->flush();
}

void LLPipeline::copyScreenSpaceReflections(LLRenderTarget* src, LLRenderTarget* dst)
{

    if ((RenderScreenSpaceReflections || RenderUseSSGI) && !gCubeSnapshot)
    {
        // When only SSGI (low-frequency diffuse bounce) is active without sharp SSR,
        // update the scene copy every 2nd frame to halve full-screen color+depth copy cost.
        if (!RenderScreenSpaceReflections && RenderUseSSGI && (gFrameCount & 1u) != 0u)
        {
            return;
        }
        LL_PROFILE_GPU_ZONE("ssr copy");
        LLGLDepthTest depth(GL_TRUE, GL_TRUE, GL_ALWAYS);

        LLRenderTarget& depth_src = mRT->deferredScreen;

        dst->bindTarget();
        dst->clear();
        gCopyDepthProgram.bind();

        S32 diff_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DIFFUSE_MAP);
        S32 depth_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DEFERRED_DEPTH);

        gGL.getTexUnit(diff_map)->bind(src);
        gGL.getTexUnit(depth_map)->bind(&depth_src, true);

        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

        dst->flush();
    }
}

void LLPipeline::generateGlow(LLRenderTarget* src)
{
    LL_PROFILE_GPU_ZONE("glow generate");
    if (sRenderGlow)
    {
        mGlow[2].bindTarget();
        mGlow[2].clear();

        gGlowExtractProgram.bind();
        F32 maxAlpha = RenderGlowMaxExtractAlpha;
        F32 warmthAmount = RenderGlowWarmthAmount;
        LLVector3 lumWeights = RenderGlowLumWeights;
        LLVector3 warmthWeights = RenderGlowWarmthWeights;

        gGlowExtractProgram.uniform1f(LLShaderMgr::GLOW_MIN_LUMINANCE, 9999);
        gGlowExtractProgram.uniform1f(LLShaderMgr::GLOW_MAX_EXTRACT_ALPHA, maxAlpha);
        gGlowExtractProgram.uniform3f(LLShaderMgr::GLOW_LUM_WEIGHTS, lumWeights.mV[0], lumWeights.mV[1],
            lumWeights.mV[2]);
        gGlowExtractProgram.uniform3f(LLShaderMgr::GLOW_WARMTH_WEIGHTS, warmthWeights.mV[0], warmthWeights.mV[1],
            warmthWeights.mV[2]);
        gGlowExtractProgram.uniform1f(LLShaderMgr::GLOW_WARMTH_AMOUNT, warmthAmount);

        if (RenderGlowNoise)
        {
            S32 channel = gGlowExtractProgram.enableTexture(LLShaderMgr::GLOW_NOISE_MAP);
            if (channel > -1)
            {
                gGL.getTexUnit(channel)->bindManual(LLTexUnit::TT_TEXTURE, mTrueNoiseMap);
                gGL.getTexUnit(channel)->setTextureFilteringOption(LLTexUnit::TFO_POINT);
            }
            gGlowExtractProgram.uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES,
                                          (GLfloat)mGlow[2].getWidth(),
                                          (GLfloat)mGlow[2].getHeight());
        }

        {
            LLGLEnable blend_on(GL_BLEND);

            gGL.setSceneBlendType(LLRender::BT_ADD_WITH_ALPHA);

            gGlowExtractProgram.bindTexture(LLShaderMgr::DIFFUSE_MAP, src);

            gGL.color4f(1, 1, 1, 1);
            gPipeline.enableLightsFullbright();

            mScreenTriangleVB->setBuffer();
            mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

            mGlow[2].flush();
        }

        gGlowExtractProgram.unbind();

        // power of two between 1 and 1024
        U32 glowResPow = RenderGlowResolutionPow;
        const U32 glow_res = llmax(1, llmin(1024, 1 << glowResPow));

        S32 kernel = RenderGlowIterations * 2;
        F32 delta = RenderGlowWidth / glow_res;
        // Use half the glow width if we have the res set to less than 9 so that it looks
        // almost the same in either case.
        if (glowResPow < 9)
        {
            delta *= 0.5f;
        }
        F32 strength = RenderGlowStrength;

        gGlowProgram.bind();
        gGlowProgram.uniform1f(LLShaderMgr::GLOW_STRENGTH, strength);

        for (S32 i = 0; i < kernel; i++)
        {
            mGlow[i % 2].bindTarget();
            mGlow[i % 2].clear();

            if (i == 0)
            {
                gGlowProgram.bindTexture(LLShaderMgr::DIFFUSE_MAP, &mGlow[2]);
            }
            else
            {
                gGlowProgram.bindTexture(LLShaderMgr::DIFFUSE_MAP, &mGlow[(i - 1) % 2]);
            }

            if (i % 2 == 0)
            {
                gGlowProgram.uniform2f(LLShaderMgr::GLOW_DELTA, delta, 0);
            }
            else
            {
                gGlowProgram.uniform2f(LLShaderMgr::GLOW_DELTA, 0, delta);
            }

            mScreenTriangleVB->setBuffer();
            mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

            mGlow[i % 2].flush();
        }

        gGlowProgram.unbind();

    }
    else // !sRenderGlow, skip the glow ping-pong and just clear the result target
    {
        mGlow[1].bindTarget();
        mGlow[1].clear();
        mGlow[1].flush();
    }
}

void LLPipeline::applyCAS(LLRenderTarget* src, LLRenderTarget* dst, F32 sharpnessOverride)
{
    static LLCachedControl<F32> cas_sharpness(gSavedSettings, "RenderCASSharpness", 0.4f);
    LL_PROFILE_GPU_ZONE("cas");
    F32 effective_sharpness = (sharpnessOverride >= 0.0f) ? sharpnessOverride : cas_sharpness();
    if (effective_sharpness == 0.0f || !gCASProgram.isComplete() || !gCASLegacyGammaProgram.isComplete())
    {
        gPipeline.copyRenderTarget(src, dst);
        return;
    }

    LLGLSLShader* sharpen_shader = &gCASProgram;
    static LLCachedControl<bool> should_auto_adjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);

    LLSettingsSky::ptr_t psky = LLEnvironment::instance().getCurrentSky();
    bool legacy_gamma = psky->getReflectionProbeAmbiance(should_auto_adjust) == 0.f;
    if(legacy_gamma)
    {
        sharpen_shader = &gCASLegacyGammaProgram;
    }

    // Bind setup:
    dst->bindTarget();

    sharpen_shader->bind();

    {
        static LLStaticHashedString cas_param_0("cas_param_0");
        static LLStaticHashedString cas_param_1("cas_param_1");
        static LLStaticHashedString out_screen_res("out_screen_res");

        varAU4(const0);
        varAU4(const1);
        CasSetup(const0, const1,
            effective_sharpness,         // Sharpness tuning knob (0.0 to 1.0).
            (AF1)src->getWidth(), (AF1)src->getHeight(),  // Input size.
            (AF1)dst->getWidth(), (AF1)dst->getHeight()); // Output size.

        sharpen_shader->uniform4uiv(cas_param_0, 1, const0);
        sharpen_shader->uniform4uiv(cas_param_1, 1, const1);

        sharpen_shader->uniform2f(out_screen_res, (AF1)dst->getWidth(), (AF1)dst->getHeight());
    }

    sharpen_shader->bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src, false, LLTexUnit::TFO_POINT);

    // Draw
    gPipeline.mScreenTriangleVB->setBuffer();
    gPipeline.mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

    sharpen_shader->unbind();

    dst->flush();
}

void LLPipeline::applyFXAA(LLRenderTarget* src, LLRenderTarget* dst)
{
    LL_PROFILE_GPU_ZONE("FXAA");
    {
        llassert(!gCubeSnapshot);
        bool multisample = RenderFSAAType == 1 && gFXAAProgram[0].isComplete() && mFXAAMap.isComplete();

        // Present everything.
        if (multisample)
        {
            LL_PROFILE_GPU_ZONE("aa");
            S32 width = dst->getWidth();
            S32 height = dst->getHeight();

            // bake out texture2D with RGBL for FXAA shader
            mFXAAMap.bindTarget();
            mFXAAMap.clear(GL_COLOR_BUFFER_BIT);

            LLGLSLShader* shader = &gGlowCombineFXAAProgram;
            shader->bind();

            S32 channel = shader->enableTexture(LLShaderMgr::DEFERRED_DIFFUSE, src->getUsage());
            if (channel > -1)
            {
                src->bindTexture(0, channel, LLTexUnit::TFO_BILINEAR);
            }

            {
                LLGLDepthTest depth_test(GL_TRUE, GL_TRUE, GL_ALWAYS);
                mScreenTriangleVB->setBuffer();
                mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
            }

            shader->disableTexture(LLShaderMgr::DEFERRED_DIFFUSE, src->getUsage());
            shader->unbind();

            mFXAAMap.flush();

            dst->bindTarget();

            static LLCachedControl<U32> aa_quality(gSavedSettings, "RenderFSAASamples", 0U);
            U32 fsaa_quality = std::clamp(aa_quality(), 0U, 3U);

            shader = &gFXAAProgram[fsaa_quality];
            shader->bind();

            channel = shader->enableTexture(LLShaderMgr::DIFFUSE_MAP, mFXAAMap.getUsage());
            if (channel > -1)
            {
                mFXAAMap.bindTexture(0, channel, LLTexUnit::TFO_BILINEAR);
            }

            gGLViewport[0] = gViewerWindow->getWorldViewRectRaw().mLeft;
            gGLViewport[1] = gViewerWindow->getWorldViewRectRaw().mBottom;
            gGLViewport[2] = gViewerWindow->getWorldViewRectRaw().getWidth();
            gGLViewport[3] = gViewerWindow->getWorldViewRectRaw().getHeight();

#if !LL_WINDOWS
            llSetGLViewport(gGLViewport[0], gGLViewport[1], gGLViewport[2], gGLViewport[3]);
#endif

            F32 scale_x = (F32)width / mFXAAMap.getWidth();
            F32 scale_y = (F32)height / mFXAAMap.getHeight();
            shader->uniform2f(LLShaderMgr::FXAA_TC_SCALE, scale_x, scale_y);
            shader->uniform2f(LLShaderMgr::FXAA_RCP_SCREEN_RES, 1.f / width * scale_x, 1.f / height * scale_y);
            shader->uniform4f(LLShaderMgr::FXAA_RCP_FRAME_OPT, -0.5f / width * scale_x, -0.5f / height * scale_y,
                0.5f / width * scale_x, 0.5f / height * scale_y);
            shader->uniform4f(LLShaderMgr::FXAA_RCP_FRAME_OPT2, -2.f / width * scale_x, -2.f / height * scale_y,
                2.f / width * scale_x, 2.f / height * scale_y);

            {
                LLGLDepthTest depth_test(GL_TRUE, GL_TRUE, GL_ALWAYS);
                S32 depth_channel = shader->getTextureChannel(LLShaderMgr::DEFERRED_DEPTH);
                gGL.getTexUnit(depth_channel)->bind(&mRT->deferredScreen, true);

                mScreenTriangleVB->setBuffer();
                mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
            }

            shader->unbind();
            dst->flush();
        }
        else {
            copyRenderTarget(src, dst);
        }
    }
}

void LLPipeline::generateSMAABuffers(LLRenderTarget* src)
{
    llassert(!gCubeSnapshot);
    bool multisample = (RenderFSAAType == 2 || RenderFSAAType == 3) && gSMAAEdgeDetectProgram[0].isComplete() && mFXAAMap.isComplete() && mSMAABlendBuffer.isComplete();

    // Present everything.
    if (multisample)
    {
        LL_PROFILE_GPU_ZONE("SMAA Edge");
        static LLCachedControl<U32> aa_quality(gSavedSettings, "RenderFSAASamples", 0U);
        U32 fsaa_quality = (RenderFSAAType == 3 && aa_quality() < 2U) ? 3U : std::clamp(aa_quality(), 0U, 3U);

        S32 width = src->getWidth();
        S32 height = src->getHeight();

        float rt_metrics[] = { 1.f / width, 1.f / height, (float)width, (float)height };

        LLGLDepthTest    depth(GL_FALSE, GL_FALSE);

        static LLCachedControl<bool> use_sample(gSavedSettings, "RenderSMAAUseSample", false);
        //static LLCachedControl<bool> use_stencil(gSavedSettings, "RenderSMAAUseStencil", true);
        {
            //LLGLState stencil(GL_STENCIL_TEST, use_stencil);

            // Bind setup:
            LLRenderTarget& dest = mFXAAMap;
            LLGLSLShader& edge_shader = gSMAAEdgeDetectProgram[fsaa_quality];

            dest.bindTarget();
            dest.clear(GL_COLOR_BUFFER_BIT);

            edge_shader.bind();
            edge_shader.uniform4fv(sSmaaRTMetrics, 1, rt_metrics);

            S32 channel = edge_shader.enableTexture(LLShaderMgr::DEFERRED_DIFFUSE, src->getUsage());
            if (channel > -1)
            {
                if (!use_sample)
                {
                    src->bindTexture(0, channel, LLTexUnit::TFO_BILINEAR);
                }
                else
                {
                    gGL.getTexUnit(channel)->bindManual(LLTexUnit::TT_TEXTURE, mSMAASampleMap);
                    gGL.getTexUnit(channel)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
                }
                gGL.getTexUnit(channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
            }

            //if (use_stencil)
            //{
            //    glStencilFunc(GL_ALWAYS, 1, 0xFF);
            //    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
            //    glStencilMask(0xFF);
            //}
            mScreenTriangleVB->setBuffer();
            mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

            edge_shader.unbind();
            dest.flush();

            gGL.getTexUnit(channel)->unbindFast(LLTexUnit::TT_TEXTURE);
        }

        {
            //LLGLState stencil(GL_STENCIL_TEST, use_stencil);

            // Bind setup:
            LLRenderTarget& dest = mSMAABlendBuffer;
            LLGLSLShader& blend_weights_shader = gSMAABlendWeightsProgram[fsaa_quality];

            dest.bindTarget();
            dest.clear(GL_COLOR_BUFFER_BIT);

            blend_weights_shader.bind();
            blend_weights_shader.uniform4fv(sSmaaRTMetrics, 1, rt_metrics);

            S32 edge_tex_channel = blend_weights_shader.enableTexture(LLShaderMgr::SMAA_EDGE_TEX, mFXAAMap.getUsage());
            if (edge_tex_channel > -1)
            {
                mFXAAMap.bindTexture(0, edge_tex_channel, LLTexUnit::TFO_BILINEAR);
                gGL.getTexUnit(edge_tex_channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
            }
            S32 area_tex_channel = blend_weights_shader.enableTexture(LLShaderMgr::SMAA_AREA_TEX, LLTexUnit::TT_TEXTURE);
            if (area_tex_channel > -1)
            {
                gGL.getTexUnit(area_tex_channel)->bindManual(LLTexUnit::TT_TEXTURE, mSMAAAreaMap);
                gGL.getTexUnit(area_tex_channel)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
                gGL.getTexUnit(area_tex_channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
            }
            S32 search_tex_channel = blend_weights_shader.enableTexture(LLShaderMgr::SMAA_SEARCH_TEX, LLTexUnit::TT_TEXTURE);
            if (search_tex_channel > -1)
            {
                gGL.getTexUnit(search_tex_channel)->bindManual(LLTexUnit::TT_TEXTURE, mSMAASearchMap);
                gGL.getTexUnit(search_tex_channel)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
                gGL.getTexUnit(search_tex_channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
            }

            //if (use_stencil)
            //{
            //    glStencilFunc(GL_EQUAL, 1, 0xFF);
            //    glStencilMask(0x00);
            //}
            mScreenTriangleVB->setBuffer();
            mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
            //if (use_stencil)
            //{
            //    glStencilFunc(GL_ALWAYS, 0, 0xFF);
            //}
            blend_weights_shader.unbind();
            dest.flush();
            gGL.getTexUnit(edge_tex_channel)->unbindFast(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(area_tex_channel)->unbindFast(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(search_tex_channel)->unbindFast(LLTexUnit::TT_TEXTURE);
        }
    }
}

void LLPipeline::applySMAA(LLRenderTarget* src, LLRenderTarget* dst)
{
    LL_PROFILE_GPU_ZONE("SMAA");
    llassert(!gCubeSnapshot);
    bool multisample = (RenderFSAAType == 2 || RenderFSAAType == 3) && gSMAAEdgeDetectProgram[0].isComplete() && mFXAAMap.isComplete() && mSMAABlendBuffer.isComplete();

    // Present everything.
    if (multisample)
    {
        static LLCachedControl<U32> aa_quality(gSavedSettings, "RenderFSAASamples", 0U);
        U32 fsaa_quality = (RenderFSAAType == 3 && aa_quality() < 2U) ? 3U : std::clamp(aa_quality(), 0U, 3U);

        S32 width = src->getWidth();
        S32 height = src->getHeight();

        float rt_metrics[] = { 1.f / width, 1.f / height, (float)width, (float)height };

        LLGLDepthTest    depth(GL_FALSE, GL_FALSE);

        static LLCachedControl<bool> use_sample(gSavedSettings, "RenderSMAAUseSample", false);
        //static LLCachedControl<bool> use_stencil(gSavedSettings, "RenderSMAAUseStencil", true);

        {
            //LLGLDisable stencil(GL_STENCIL_TEST);

            // Bind setup:
            LLRenderTarget* bound_target = dst;
            LLGLSLShader& blend_shader = gSMAANeighborhoodBlendProgram[fsaa_quality];

            bound_target->bindTarget();
            bound_target->clear(GL_COLOR_BUFFER_BIT);

            blend_shader.bind();
            blend_shader.uniform4fv(sSmaaRTMetrics, 1, rt_metrics);

            S32 diffuse_channel = blend_shader.enableTexture(LLShaderMgr::DEFERRED_DIFFUSE);
            if(diffuse_channel > -1)
            {
                src->bindTexture(0, diffuse_channel, LLTexUnit::TFO_BILINEAR);
                gGL.getTexUnit(diffuse_channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
            }

            S32 blend_channel = blend_shader.enableTexture(LLShaderMgr::SMAA_BLEND_TEX);
            if (blend_channel > -1)
            {
                mSMAABlendBuffer.bindTexture(0, blend_channel, LLTexUnit::TFO_BILINEAR);
            }

            mScreenTriangleVB->setBuffer();
            mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

            bound_target->flush();
            blend_shader.unbind();
            gGL.getTexUnit(diffuse_channel)->unbindFast(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(blend_channel)->unbindFast(LLTexUnit::TT_TEXTURE);
        }
    }
    else
    {
        copyRenderTarget(src, dst);
    }
}

// <FS:Firedodo> 3D-Guided Neural Rendering & DLSS
void LLPipeline::generateVelocityBuffer()
{
    LL_PROFILE_GPU_ZONE("generateVelocityBuffer");
    if (!gDeferredVelocityProgram.isComplete() || !mRT->deferredVelocity.isComplete())
    {
        return;
    }

    LLViewerCamera* camera = LLViewerCamera::getInstance();
    if (!camera) return;

    LLMatrix4 cur_vp = camera->getCurrentViewProjMatrix();
    LLMatrix4 prev_vp = camera->getPrevViewProjMatrix();

    glm::mat4 glm_cur_vp = glm::make_mat4(cur_vp.mMatrix[0]);
    glm::mat4 glm_prev_vp = glm::make_mat4(prev_vp.mMatrix[0]);

    // Compute clip-space transformation from current to previous frame:
    // prev_clip = prev_view_proj * inverse(cur_view_proj) * cur_clip
    glm::mat4 clip_to_prev_clip = firedodo_dlss::relativeClipTransform(glm_cur_vp,glm_prev_vp);
    const LLMatrix4& sky_current = camera->getCurrentSkyViewProjMatrix();
    const LLMatrix4& sky_previous = camera->getPrevSkyViewProjMatrix();
    const glm::mat4 sky_clip_to_prev_clip = firedodo_dlss::relativeClipTransform(
        glm::make_mat4(sky_current.mMatrix[0]),glm::make_mat4(sky_previous.mMatrix[0]));

    LLVector2 cur_jitter = camera->getCurrentJitter();
    LLVector2 prev_jitter = camera->getPrevJitter();
    const auto currentJitterUV=firedodo_dlss::projectionJitterToUV(cur_jitter.mV[0],cur_jitter.mV[1]);
    const auto previousJitterUV=firedodo_dlss::projectionJitterToUV(prev_jitter.mV[0],prev_jitter.mV[1]);
    const auto& history_probe = firedodo_dlss::historyProbe();
    if (history_probe.active(LLFrameTimer::getFrameCount()))
    {
        F32 delta = 0.f;
        for (unsigned c=0;c<4;++c) for (unsigned r=0;r<4;++r)
            delta = llmax(delta, fabsf(cur_vp.mMatrix[c][r]-prev_vp.mMatrix[c][r]));
        LL_INFOS("Firedodo") << "DLSSHistoryProbe v1 stage=velocity frame=" << LLFrameTimer::getFrameCount()
            << " currentFrame=" << history_probe.current << " previousFrame=" << history_probe.previous
            << " updates=" << history_probe.updates << " jitterFrame=" << history_probe.jitterFrame
            << " jitterUpdates=" << history_probe.jitterUpdates << " matrixDelta=" << delta
            << " jitter=" << cur_jitter.mV[0] << ',' << cur_jitter.mV[1]
            << " previousJitter=" << prev_jitter.mV[0] << ',' << prev_jitter.mV[1]
            << " velocitySize=" << mRT->deferredVelocity.getWidth() << 'x' << mRT->deferredVelocity.getHeight()
            << " depthSize=" << mRT->deferredScreen.getWidth() << 'x' << mRT->deferredScreen.getHeight()
            << " depthTexture=" << mRT->deferredScreen.getDepth() << LL_ENDL;
    }

    LLGLDepthTest depth(GL_FALSE, GL_FALSE);
    mRT->deferredVelocity.bindTarget();
    mRT->deferredVelocity.clear(GL_COLOR_BUFFER_BIT);

    static LLStaticHashedString sClipToPrevClip("clip_to_prev_clip");
    static LLStaticHashedString sSkyClipToPrevClip("sky_clip_to_prev_clip");
    static LLStaticHashedString sCurrentJitter("current_jitter");
    static LLStaticHashedString sPrevJitter("prev_jitter");

    gDeferredVelocityProgram.bind();
    gDeferredVelocityProgram.uniformMatrix4fv(sClipToPrevClip, 1, GL_FALSE, glm::value_ptr(clip_to_prev_clip));
    gDeferredVelocityProgram.uniformMatrix4fv(sSkyClipToPrevClip, 1, GL_FALSE, glm::value_ptr(sky_clip_to_prev_clip));
    gDeferredVelocityProgram.uniform2f(sCurrentJitter, currentJitterUV[0], currentJitterUV[1]);
    gDeferredVelocityProgram.uniform2f(sPrevJitter, previousJitterUV[0], previousJitterUV[1]);

    S32 depth_channel = gDeferredVelocityProgram.enableTexture(LLShaderMgr::DEFERRED_DEPTH);
    if (depth_channel > -1)
    {
        // screen shares the FBO depth attachment, but does not own its texture
        // (screen.getDepth() is zero). Sample the actual depth owner.
        gGL.getTexUnit(depth_channel)->bind(&mRT->deferredScreen, true);
    }

    mScreenTriangleVB->setBuffer();
    mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

    mRT->deferredVelocity.flush();
    gDeferredVelocityProgram.unbind();

#if !LL_WINDOWS
    // Sparse diagnostic readback, not a performance measurement. Read actual
    // producer textures before interop; never infer their contents from binding.
    const auto probe_frame = LLFrameTimer::getFrameCount();
    if (history_probe.active(probe_frame) && (probe_frame-history_probe.start)%200 == 0
        && mRT->deferredScreen.getWidth() == mRT->deferredVelocity.getWidth()
        && mRT->deferredScreen.getHeight() == mRT->deferredVelocity.getHeight()
        && glGetTextureSubImage)
    {
        struct ProbeApi
        {
            decltype(::glGetTextureSubImage) glGetTextureSubImage = ::glGetTextureSubImage;
            decltype(::glBindBuffer) glBindBuffer = ::glBindBuffer;
        } api;
        const int w = mRT->deferredVelocity.getWidth(), h = mRT->deferredVelocity.getHeight();
        for (int gy=1;gy<=3;++gy) for (int gx=1;gx<=5;++gx)
        {
            const int x = w*gx/6, y = h*gy/4;
            float d = -1.f, mv[2] = {0.f,0.f};
            if (!firedodo_dlss::readProbePixel(api, mRT->deferredScreen.getDepth(), GL_DEPTH_COMPONENT,
                    x, y, &d, sizeof(d)) ||
                !firedodo_dlss::readProbePixel(api, mRT->deferredVelocity.getTexture(), GL_RG,
                    x, y, mv, sizeof(mv))) continue;
            const glm::vec2 uv((x+.5f)/w, (y+.5f)/h);
            const glm::vec2 current = uv-glm::vec2(currentJitterUV[0],currentJitterUV[1]);
            const glm::vec4 previous = (d>=1.f ? sky_clip_to_prev_clip : clip_to_prev_clip)
                *glm::vec4(uv*2.f-1.f,d*2.f-1.f,1.f);
            const bool valid = previous.w>1e-6f && std::isfinite(previous.x)
                && std::isfinite(previous.y) && std::isfinite(previous.z) && std::isfinite(previous.w);
            glm::vec2 expected(0.f);
            if (valid)
                expected = current-(glm::vec2(previous)/previous.w*.5f+.5f
                    -glm::vec2(previousJitterUV[0],previousJitterUV[1]));
            LL_INFOS("Firedodo") << "DLSSPixelProbe v2 frame=" << probe_frame
                << " xy=" << x << ',' << y << " size=" << w << 'x' << h
                << " depth=" << d << " background=" << (d>=1.f)
                << " previousW=" << previous.w << " validProjection=" << valid
                << " actualUV=" << mv[0] << ',' << mv[1]
                << " expectedUV=" << expected.x << ',' << expected.y
                << " errorPixels=" << (mv[0]-expected.x)*w << ',' << (mv[1]-expected.y)*h
                << LL_ENDL;
        }
    }
#else
    (void)history_probe; (void)clip_to_prev_clip; (void)sky_clip_to_prev_clip;
    (void)currentJitterUV; (void)previousJitterUV;
#endif

    if (depth_channel > -1)
    {
        gGL.getTexUnit(depth_channel)->unbindFast(LLTexUnit::TT_TEXTURE);
    }
}

void LLPipeline::applyDLSS(LLRenderTarget* src, LLRenderTarget* dst)
{
    LL_PROFILE_GPU_ZONE("applyDLSS");
    llassert(!gCubeSnapshot);

    const bool d3d12_renderer_enabled =
        FiredodoRenderBridge::getInstance().isD3D12SwapChainActive() ||
        (gSavedSettings.controlExists("RenderD3D12SwapChain") && gSavedSettings.getBOOL("RenderD3D12SwapChain"));
    const bool is_main_world_dlss_pass =
        d3d12_renderer_enabled &&
        !gCubeSnapshot && !gSnapshot && !sShadowRender && !sReflectionRender &&
        !sImpostorRender && !sRenderingHUDs &&
        (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD) &&
        !mHeroProbeManager.isRenderingPlanarMirror() && (mRT == &mMainRT);

    bool evaluated = false;
    if (is_main_world_dlss_pass)
    {
        // Generate high-precision screen-space motion vectors from depth buffer and camera transforms
        {
            llrt_telemetry::Scope cpu(llrt_telemetry::Stage::DLSSVelocity);
            generateVelocityBuffer();
        }

        llrt_telemetry::Scope guidanceCPU(llrt_telemetry::Stage::DLSSGuidance);
        Firedodo3DGuidancePack pack;
        pack.mColorSource = src;
        pack.mColorTarget = dst;
        // Match the depth sampled by generateVelocityBuffer; screen is a borrower
        // with getDepth()==0, which would skip the NGX depth copy entirely.
        pack.mDepthBuffer = &mRT->deferredScreen;
        pack.mMotionVectors = &mRT->deferredVelocity;
        pack.mNormals = &mRT->deferredScreen;
        pack.mMaterialORM = &mRT->deferredScreen;
        pack.mAlbedo = &mRT->deferredScreen;
        LLViewerCamera* camera = LLViewerCamera::getInstance();
        pack.mNearClip = camera ? camera->getNear() : 0.1f;
        pack.mFarClip = camera ? camera->getFar() : 1024.0f;
        pack.mFieldOfViewRad = camera ? camera->getView() : 1.0f;
        pack.mCurrentViewProj = camera ? camera->getCurrentViewProjMatrix() : LLMatrix4();
        pack.mPreviousViewProj = camera ? camera->getPrevViewProjMatrix() : LLMatrix4();
        pack.mCameraJitter = camera ? camera->getCurrentJitter() : LLVector2();

        static LLVector3 sLastCamPos;
        static U32 sStartupWarmup = 30;
        static U32 sPostTeleportWarmup = 0;
        static bool sWasStarted = false;
        static U32 sLoginWarmup = 0;
        static bool hadCameraJitter = false;
        const bool hasCameraJitter = pack.mCameraJitter.mV[0]!=0.f || pack.mCameraJitter.mV[1]!=0.f;
        bool resetHistory = hasCameraJitter != hadCameraJitter;
        hadCameraJitter = hasCameraJitter;

        // Flush history during startup or login loading screen to avoid blending with 2D progress screens
        if (LLStartUp::getStartupState() < STATE_STARTED)
        {
            resetHistory = true;
            sWasStarted = false;
        }
        else
        {
            if (!sWasStarted)
            {
                // Transitioned into the 3D world for the first time after login!
                sWasStarted = true;
                sLoginWarmup = 60; // 60 frames (~1-2 seconds) of clean history while textures stream in
            }
            if (sLoginWarmup > 0)
            {
                sLoginWarmup--;
                resetHistory = true;
            }
        }

        if (sStartupWarmup > 0)
        {
            sStartupWarmup--;
            resetHistory = true;
        }

        if (gAgent.getTeleportState() != LLAgent::TELEPORT_NONE)
        {
            resetHistory = true;
            sPostTeleportWarmup = 15;
        }
        else if (sPostTeleportWarmup > 0)
        {
            sPostTeleportWarmup--;
            resetHistory = true;
        }

        if (camera)
        {
            LLVector3 camPos = camera->getOrigin();
            if ((camPos - sLastCamPos).lengthSquared() > 4.0f)
            {
                resetHistory = true;
            }
            sLastCamPos = camPos;
        }

        pack.mResetHistory = resetHistory;

        guidanceCPU.finish();
        llrt_telemetry::Scope evaluateCPU(llrt_telemetry::Stage::DLSSEvaluate);
        evaluated = FiredodoRenderBridge::getInstance().evaluateDLSS(pack);
        evaluateCPU.finish();
    }

    // If DLSS or DLSSNR did not evaluate (e.g. on AMD / non-NVIDIA or when DLSS inactive),
    // execute high-performance AMD FidelityFX (CAS) reconstruction pass into dst
    if (!evaluated)
    {
        llrt_telemetry::Scope cpu(llrt_telemetry::Stage::DLSSFallback);
        static bool sLoggedFallback = false;
        if (!sLoggedFallback)
        {
            sLoggedFallback = true;
            LL_INFOS("Firedodo") << "Super-resolution fallback selected: "
                                  << (gCASProgram.isComplete() ? "OpenGL CAS" : "OpenGL copy") << LL_ENDL;
        }
        if (gCASProgram.isComplete())
        {
            // Mode-specific sharpening for FidelityFX reconstruction:
            // Lower internal resolutions require higher edge-contrast sharpening.
            F32 cas_sharp = 0.45f;
            switch (FiredodoRenderBridge::getInstance().getDLSSMode())
            {
                case EFiredodoDLSSMode::UltraPerformance: // 33% resolution
                    cas_sharp = 0.85f;
                    break;
                case EFiredodoDLSSMode::Performance:      // 50% resolution
                    cas_sharp = 0.70f;
                    break;
                case EFiredodoDLSSMode::Balanced:         // 58% resolution
                    cas_sharp = 0.55f;
                    break;
                case EFiredodoDLSSMode::Quality:          // 67% resolution
                    cas_sharp = 0.45f;
                    break;
                case EFiredodoDLSSMode::DLAA:             // 100% resolution
                default:
                    cas_sharp = 0.35f;
                    break;
            }
            applyCAS(src, dst, cas_sharp);
        }
        else
        {
            copyRenderTarget(src, dst);
        }
    }
}

void LLPipeline::applyNeuralMaterials(LLRenderTarget* src, LLRenderTarget* dst)
{
    LL_PROFILE_GPU_ZONE("applyNeuralMaterials");
    if (!gNeuralMaterialProgram.isComplete() || !src || !dst)
    {
        copyRenderTarget(src, dst);
        return;
    }

    F32 nrIntensity     = gSavedSettings.controlExists("RenderNRIntensity") ? gSavedSettings.getF32("RenderNRIntensity") : 1.0f;
    F32 localTone       = gSavedSettings.controlExists("RenderNRLocalTone") ? gSavedSettings.getF32("RenderNRLocalTone") : 1.0f;
    F32 localStructure  = gSavedSettings.controlExists("RenderNRLocalStructure") ? gSavedSettings.getF32("RenderNRLocalStructure") : 1.0f;
    F32 skinStructure   = gSavedSettings.controlExists("RenderNRSkinStructure") ? gSavedSettings.getF32("RenderNRSkinStructure") : 1.0f;
    U32 nrStyle         = gSavedSettings.controlExists("RenderNRStyle") ? gSavedSettings.getU32("RenderNRStyle") : 0U;
    bool autoMask       = gSavedSettings.controlExists("RenderNRAutoMask") ? gSavedSettings.getBOOL("RenderNRAutoMask") : true;

    dst->bindTarget();

    gNeuralMaterialProgram.bind();

    static LLStaticHashedString sScreenRes("screen_res");
    static LLStaticHashedString sNRIntensity("nr_intensity");
    static LLStaticHashedString sLocalTone("local_tone_strength");
    static LLStaticHashedString sLocalStructure("local_structure_strength");
    static LLStaticHashedString sSkinStructure("skin_structure_strength");
    static LLStaticHashedString sNRStyle("nr_style");
    static LLStaticHashedString sAutoMask("auto_mask");
    static LLStaticHashedString sFrameIndex("frame_index");

    gNeuralMaterialProgram.uniform2f(sScreenRes, (F32)dst->getWidth(), (F32)dst->getHeight());
    gNeuralMaterialProgram.uniform1f(sNRIntensity, nrIntensity);
    gNeuralMaterialProgram.uniform1f(sLocalTone, localTone);
    gNeuralMaterialProgram.uniform1f(sLocalStructure, localStructure);
    gNeuralMaterialProgram.uniform1f(sSkinStructure, skinStructure);
    gNeuralMaterialProgram.uniform1f(sNRStyle, static_cast<F32>(nrStyle));
    gNeuralMaterialProgram.uniform1f(sAutoMask, autoMask ? 1.0f : 0.0f);
    gNeuralMaterialProgram.uniform1f(sFrameIndex, (F32)FiredodoRenderBridge::getInstance().getFrameCounter());

    gNeuralMaterialProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src, false, LLTexUnit::TFO_BILINEAR);
    if (mRT && mRT->deferredScreen.isComplete())
    {
        gNeuralMaterialProgram.bindTexture(LLShaderMgr::NORMAL_MAP, &mRT->deferredScreen, false, LLTexUnit::TFO_BILINEAR, 2);
        gNeuralMaterialProgram.bindTexture(LLShaderMgr::DEFERRED_DEPTH, &mRT->deferredScreen, true, LLTexUnit::TFO_POINT);
    }

    {
        LLGLDepthTest depth_test(GL_TRUE, GL_TRUE, GL_ALWAYS);
        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
    }

    gNeuralMaterialProgram.unbindTexture(LLShaderMgr::DEFERRED_DIFFUSE);
    if (mRT && mRT->deferredScreen.isComplete())
    {
        gNeuralMaterialProgram.unbindTexture(LLShaderMgr::NORMAL_MAP);
        gNeuralMaterialProgram.unbindTexture(LLShaderMgr::DEFERRED_DEPTH);
    }

    gNeuralMaterialProgram.unbind();
    dst->flush();
}
// </FS:Firedodo>

void LLPipeline::copyRenderTarget(LLRenderTarget* src, LLRenderTarget* dst)
{

    LL_PROFILE_GPU_ZONE("copyRenderTarget");
    dst->bindTarget();

    gDeferredPostNoDoFProgram.bind();

    gDeferredPostNoDoFProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src);
    gDeferredPostNoDoFProgram.bindTexture(LLShaderMgr::DEFERRED_DEPTH, &mRT->deferredScreen, true);

    {
        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
    }

    gDeferredPostNoDoFProgram.unbind();

    dst->flush();
}

void LLPipeline::combineGlow(LLRenderTarget* src, LLRenderTarget* dst)
{
    LL_PROFILE_GPU_ZONE("glow combine");

    // Go ahead and do our glow combine here in our destination.  We blit this later into the front buffer.
    dst->bindTarget();

    {

        gGlowCombineProgram.bind();

        gGlowCombineProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src);
        gGlowCombineProgram.bindTexture(LLShaderMgr::DEFERRED_EMISSIVE, &mGlow[1]);

        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
    }

    dst->flush();
}

// <FS:Beq> updated Vignette code (based on original Exo Vignette)
bool LLPipeline::renderVignette(LLRenderTarget* src, LLRenderTarget* dst)
{
    if (RenderVignette.mV[0] > 0.f)
    {
        LL_PROFILE_GPU_ZONE("Vignette");
        dst->bindTarget();
        LLGLSLShader *shader = &gPostVignetteProgram;

        // bind the progam and output to screentriangle VBO
        shader->bind();

        S32 channel = shader->enableTexture(LLShaderMgr::DEFERRED_DIFFUSE, src->getUsage());
        if (channel > -1)
        {
            src->bindTexture(0, channel, LLTexUnit::TFO_POINT);
        }
        else
        {
            LL_ERRS("vignette") << "Failed to bind diffuse texture" << LL_ENDL;
        }

        shader->uniform2f(
            LLShaderMgr::DEFERRED_SCREEN_RES,
            (GLfloat)dst->getWidth(),
            (GLfloat)dst->getHeight());
        shader->uniform3fv(
            LLShaderMgr::RENDER_VIGNETTE,
            1,
            RenderVignette.mV);

        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
        stop_glerror();

        shader->disableTexture(LLShaderMgr::DEFERRED_DIFFUSE, src->getUsage());
        shader->unbind();
        dst->flush();
        return true;
    }
    else
    {
        return false;
    }
}
// </FS:Beq>

// <FS:Beq> Render Snapshot frame oerlay
bool LLPipeline::renderSnapshotFrame(LLRenderTarget* src, LLRenderTarget* dst)
{
    static LLCachedControl<bool> show_frame(gSavedSettings, "FSSnapshotShowCaptureFrame", false);
    static LLCachedControl<bool> show_guides(gSavedSettings, "FSSnapshotShowGuides", false);

    mSnapshotGuideState.active = false;
    mSnapshotGuideState.show_guides = false;

    float left   = 0.f;
    float top    = 0.f;
    float right  = 1.f;
    float bottom = 1.f;

    // TODO - add debug settings to control the appearance of the snapshot frameand guides
    static LLCachedControl<LLColor3> border_color(gSavedSettings, "FSSnapshotFrameBorderColor", LLColor3(1.f, 0.f, 0.f));
    static LLCachedControl<LLColor3> guide_color(gSavedSettings, "FSSnapshotFrameGuideColor", LLColor3(1.f, 1.f, 0.f));
    static LLCachedControl<F32> border_thickness(gSavedSettings, "FSSnapshotFrameBorderWidth", 2.0f);
    static LLCachedControl<F32> guide_thickness(gSavedSettings, "FSSnapshotFrameGuideWidth", 2.0f);
    static LLCachedControl<F32> guide_visibility(gSavedSettings, "FSSnapshotGuideVisibility", 0.5f);
    static LLCachedControl<std::string> guide_style_setting(gSavedSettings, "FSSnapshotGuideStyle", std::string("rule_of_thirds"));

    SnapshotGuideState::Style guide_style = SnapshotGuideState::Style::RuleOfThirds;
    SnapshotGuideState::GoldenOrientation golden_orientation = SnapshotGuideState::GoldenOrientation::TopLeft;
    const std::string style_value = guide_style_setting();
    if (style_value == "golden_ratio" || style_value == "golden_ratio_top_left")
    {
        guide_style = SnapshotGuideState::Style::GoldenRatio;
        golden_orientation = SnapshotGuideState::GoldenOrientation::TopLeft;
    }
    else if (style_value == "golden_ratio_top_right")
    {
        guide_style = SnapshotGuideState::Style::GoldenRatio;
        golden_orientation = SnapshotGuideState::GoldenOrientation::TopRight;
    }
    else if (style_value == "golden_ratio_bottom_left")
    {
        guide_style = SnapshotGuideState::Style::GoldenRatio;
        golden_orientation = SnapshotGuideState::GoldenOrientation::BottomLeft;
    }
    else if (style_value == "golden_ratio_bottom_right")
    {
        guide_style = SnapshotGuideState::Style::GoldenRatio;
        golden_orientation = SnapshotGuideState::GoldenOrientation::BottomRight;
    }
    else if (style_value == "diagonal")
    {
        guide_style = SnapshotGuideState::Style::Diagonal;
    }
    else
    {
        guide_style = SnapshotGuideState::Style::RuleOfThirds;
    }
    const F32 guide_visibility_value = show_guides ? (F32)guide_visibility : 0.f;
    const bool simple_snapshot_visible = LLFloaterReg::instanceVisible("simple_snapshot");
    const bool flickr_snapshot_visible = LLFloaterReg::instanceVisible("flickr");
    const bool primfeed_snapshot_visible = LLFloaterReg::instanceVisible("primfeed"); // <FS:Beq/> Primfeed integration
    const bool snapshot_visible = LLFloaterReg::instanceVisible("snapshot");
    const bool any_snapshot_visible = simple_snapshot_visible || flickr_snapshot_visible || primfeed_snapshot_visible || snapshot_visible; // <FS:Beq/> Primfeed integration
    if (!show_frame || !any_snapshot_visible || !gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
    {
        return false;
    }
    LLSnapshotLivePreview * previewView = nullptr;
    if (snapshot_visible)
    {
        auto * floater =dynamic_cast<LLFloaterSnapshotBase*>(LLFloaterReg::findInstance("snapshot"));
        previewView = floater->impl->getPreviewView();
    }
    // Note: simple_snapshot not supported as there can be more than one active and more complex selection is required
    if (flickr_snapshot_visible && !previewView)
    {
        auto * floater = dynamic_cast<LLFloaterFlickr*>(LLFloaterReg::findInstance("flickr"));
        previewView = floater->getPreviewView();
    }
     // <FS:Beq> Primfeed integration
    if (primfeed_snapshot_visible && !previewView)
    {
        auto * floater = dynamic_cast<FSFloaterPrimfeed*>(LLFloaterReg::findInstance("primfeed"));
        previewView = floater->getPreviewView();
    }
    // </FS:Beq>
    if(!previewView)
    {
        return false;
    }

    static LLCachedControl<bool> keep_aspect(gSavedSettings, "KeepAspectForSnapshot", false);

    S32 snapshot_width;
    S32 snapshot_height;
    previewView->getSize(snapshot_width, snapshot_height);
    F32 screen_aspect = float(gViewerWindow->getWindowWidthRaw()) / float(gViewerWindow->getWindowHeightRaw());
    F32 snapshot_aspect = float(snapshot_width) / float(snapshot_height);

    if (keep_aspect || (std::fabs(screen_aspect - snapshot_aspect) < 1e-6f) )
    {
        top    = 0.0f;
        left   = 0.0f;
        bottom = 1.0f;
        right  = 1.0f;
    }

    float w = screen_aspect;
    float h = 1.0;
    if (snapshot_aspect > screen_aspect)
    {
        float frame_width = w;
        float frame_height = frame_width / snapshot_aspect;
        // Centre this box in [0..1]x[0..1]
        float y_offset = 0.5f * (h - frame_height);
        left   = 0.f;
        top    = y_offset / h;
        right  = 1.f;
        bottom = (y_offset + frame_height) / h;
    }
    else
    {
        float frame_height = h;
        float frame_width = h * snapshot_aspect;
        // Centre this box in [0..1]x[0..1]
        float x_offset = 0.5f * (w - frame_width);
        left   = x_offset / w;
        top    = 0.f;
        right  = (x_offset + frame_width) / w;
        bottom = 1.f;

    }
    LL_PROFILE_GPU_ZONE("Snapshot Frame");
    dst->bindTarget();
    LLGLSLShader *shader = &gPostSnapshotFrameProgram;

    // bind the program and output to screentriangle VBO
    shader->bind();

    S32 channel = shader->enableTexture(LLShaderMgr::DEFERRED_DIFFUSE, src->getUsage());
    if (channel > -1)
    {
        src->bindTexture(0, channel, LLTexUnit::TFO_POINT);
    }
    else
    {
        LL_ERRS("snapshot_frame") << "Failed to bind diffuse texture" << LL_ENDL;
    }

    shader->uniform2f(
        LLShaderMgr::DEFERRED_SCREEN_RES,
        (GLfloat)dst->getWidth(),
        (GLfloat)dst->getHeight());

    // Assuming frame_rect is a static or accessible variable containing the frame dimensions
    shader->uniform4f(
        LLShaderMgr::SNAPSHOT_FRAME_RECT,
        (GLfloat)left,
        (GLfloat)top,
        (GLfloat)right,
        (GLfloat)bottom);

    shader->uniform3fv(
        LLShaderMgr::SNAPSHOT_BORDER_COLOR,
        1,
        border_color().mV);

    shader->uniform1f(
        LLShaderMgr::SNAPSHOT_BORDER_THICKNESS,
        (GLfloat)border_thickness);

    // Guides are rendered in a later UI pass; no additional uniforms required here.

    mScreenTriangleVB->setBuffer();
    mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
    stop_glerror();

    shader->disableTexture(LLShaderMgr::DEFERRED_DIFFUSE, src->getUsage());
    shader->unbind();
    dst->flush();

    if (show_frame && show_guides && gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
    {
        mSnapshotGuideState.active = true;
        mSnapshotGuideState.show_guides = true;
        mSnapshotGuideState.left = left;
        mSnapshotGuideState.right = right;
        mSnapshotGuideState.bottom = bottom;
        mSnapshotGuideState.top = top;
        mSnapshotGuideState.color = guide_color();
        mSnapshotGuideState.thickness = guide_thickness();
        mSnapshotGuideState.visibility = llclamp(guide_visibility_value, 0.f, 1.f);
        mSnapshotGuideState.style = guide_style;
        mSnapshotGuideState.golden_orientation = golden_orientation;
    }

    return true;
}
// </FS:Beq>

void LLPipeline::renderDoF(LLRenderTarget* src, LLRenderTarget* dst)
{
    LL_PROFILE_GPU_ZONE("dof");
    {
        sDoFEnabled = // <FS:Beq/> // FIRE-32023 Render focus point
            (RenderDepthOfFieldInEditMode || !LLToolMgr::getInstance()->inBuildMode()) &&
            RenderDepthOfField &&
            !gCubeSnapshot;

        gViewerWindow->setup3DViewport();

        if (sDoFEnabled) // <FS:Beq/> // FIRE-32023 Render focus point
        {
            LLGLDisable blend(GL_BLEND);

            // depth of field focal plane calculations
            static F32 current_distance = 16.f;
            static F32 start_distance = 16.f;
            static F32 transition_time = 1.f;

            LLVector3 focus_point;

            // <FS:Beq> FIRE-16728 focus point lock & free focus DoF - based on a feature developed by NiranV Dean

            if (LLPipeline::FSFocusPointLocked && !sLastFocusPoint.isExactlyZero())
            {
                focus_point = sLastFocusPoint;
            }
            else
            {
            // </FS:Beq>
            LLViewerObject* obj = LLViewerMediaFocus::getInstance()->getFocusedObject();
            if (obj && obj->mDrawable && obj->isSelected())
            { // focus on selected media object
                S32 face_idx = LLViewerMediaFocus::getInstance()->getFocusedFace();
                if (obj && obj->mDrawable)
                {
                    LLFace* face = obj->mDrawable->getFace(face_idx);
                    if (face)
                    {
                        focus_point = face->getPositionAgent();
                    }
                }
            }
            }// <FS:Beq/> support focus point lock

            if (focus_point.isExactlyZero())
            {
                if (LLViewerJoystick::getInstance()->getOverrideCamera() || LLPipeline::FSFocusPointFollowsPointer) // <FS:Beq/> FIRE-16728 Add free aim mouse and focus lock
                { // focus on point under cursor
                    focus_point.set(gDebugRaycastIntersection.getF32ptr());
                }
                else if (gAgentCamera.cameraMouselook())
                { // focus on point under mouselook crosshairs
                    LLVector4a result;
                    result.clear();

                    gViewerWindow->cursorIntersect(-1, -1, 512.f, nullptr, -1, false, false, true, true, nullptr, nullptr, nullptr, &result);

                    focus_point.set(result.getF32ptr());
                }
                else
                {
                    // focus on alt-zoom target
                    LLViewerRegion* region = gAgent.getRegion();
                    if (region)
                    {
                        focus_point = LLVector3(gAgentCamera.getFocusGlobal() - region->getOriginGlobal());
                    }
                }
            }

            // <FS:Beq> FIRE-16728 Add free aim mouse and focus lock
            sLastFocusPoint = focus_point;
            // </FS:Beq>
            LLVector3 eye = LLViewerCamera::getInstance()->getOrigin();
            F32 target_distance = 16.f;
            if (!focus_point.isExactlyZero())
            {
                target_distance = LLViewerCamera::getInstance()->getAtAxis() * (focus_point - eye);
            }

            if (transition_time >= 1.f && fabsf(current_distance - target_distance) / current_distance > 0.01f)
            { // large shift happened, interpolate smoothly to new target distance
                transition_time = 0.f;
                start_distance = current_distance;
            }
            else if (transition_time < 1.f)
            { // currently in a transition, continue interpolating
                transition_time += 1.f / CameraFocusTransitionTime * gFrameIntervalSeconds.value();
                transition_time = llmin(transition_time, 1.f);

                F32 t = cosf(transition_time * F_PI + F_PI) * 0.5f + 0.5f;
                current_distance = start_distance + (target_distance - start_distance) * t;
            }
            else
            { // small or no change, just snap to target distance
                current_distance = target_distance;
            }

            // convert to mm
            F32 subject_distance = current_distance * 1000.f;
            F32 fnumber = CameraFNumber;
            F32 default_focal_length = CameraFocalLength;

            F32 fov = LLViewerCamera::getInstance()->getView();

            const F32 default_fov = CameraFieldOfView * F_PI / 180.f;

            // F32 aspect_ratio = (F32) mRT->screen.getWidth()/(F32)mRT->screen.getHeight();

            F32 dv = 2.f * default_focal_length * tanf(default_fov / 2.f);

            F32 focal_length = dv / (2 * tanf(fov / 2.f));

            // F32 tan_pixel_angle = tanf(LLDrawable::sCurPixelAngle);

            // from wikipedia -- c = |s2-s1|/s2 * f^2/(N(S1-f))
            // where     N = fnumber
            //           s2 = dot distance
            //           s1 = subject distance
            //           f = focal length
            //

            F32 blur_constant = focal_length * focal_length / (fnumber * (subject_distance - focal_length));
            blur_constant /= 1000.f; // convert to meters for shader
            F32 magnification = focal_length / (subject_distance - focal_length);
            // <FS:Beq> FIRE-13989 DOF should be equivalent in all resolutions of the same rendered image
            F32 screen_to_target_scale_factor = (F32)gViewerWindow->getWindowHeightRaw()/dst->getHeight();
            F32 adj_COF = CameraMaxCoF / screen_to_target_scale_factor;
            // </FS:Beq>
            { // build diffuse+bloom+CoF
                mRT->deferredLight.bindTarget();

                gDeferredCoFProgram.bind();

                gDeferredCoFProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src, LLTexUnit::TFO_POINT);
                gDeferredCoFProgram.bindTexture(LLShaderMgr::DEFERRED_DEPTH, &mRT->deferredScreen, true);

                gDeferredCoFProgram.uniform1f(LLShaderMgr::DEFERRED_DEPTH_CUTOFF, RenderEdgeDepthCutoff);
                gDeferredCoFProgram.uniform1f(LLShaderMgr::DEFERRED_NORM_CUTOFF, RenderEdgeNormCutoff);
                gDeferredCoFProgram.uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES, (GLfloat)dst->getWidth(), (GLfloat)dst->getHeight());
                gDeferredCoFProgram.uniform1f(LLShaderMgr::DOF_FOCAL_DISTANCE, -subject_distance / 1000.f);
                gDeferredCoFProgram.uniform1f(LLShaderMgr::DOF_BLUR_CONSTANT, blur_constant);
                // <FS:Beq> FIRE-13989 DOF should be equivalent in all resolutions of the same rendered image
                // gDeferredCoFProgram.uniform1f(LLShaderMgr::DOF_TAN_PIXEL_ANGLE, tanf(1.f / LLDrawable::sCurPixelAngle));
                gDeferredCoFProgram.uniform1f(LLShaderMgr::DOF_TAN_PIXEL_ANGLE, tanf(1.f / LLDrawable::sCurPixelAngle) * screen_to_target_scale_factor);
                // </FS:Beq>
                gDeferredCoFProgram.uniform1f(LLShaderMgr::DOF_MAGNIFICATION, magnification);
                // <FS:Beq> FIRE-13989 DOF should be equivalent in all resolutions of the same rendered image
                // gDeferredCoFProgram.uniform1f(LLShaderMgr::DOF_MAX_COF, CameraMaxCoF);
                // divide by the screen->target ratio so tha a larger target (ratio < 1) has a higher MaxCoF value
                gDeferredCoFProgram.uniform1f(LLShaderMgr::DOF_MAX_COF, adj_COF);
                // </FS:Beq>
                gDeferredCoFProgram.uniform1f(LLShaderMgr::DOF_RES_SCALE, CameraDoFResScale);

                mScreenTriangleVB->setBuffer();
                mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
                gDeferredCoFProgram.unbind();
                mRT->deferredLight.flush();
            }

            U32 dof_width = (U32)(mRT->screen.getWidth() * CameraDoFResScale);
            U32 dof_height = (U32)(mRT->screen.getHeight() * CameraDoFResScale);

            { // perform DoF sampling at half-res (preserve alpha channel)
                src->bindTarget();
#if !LL_WINDOWS
                llSetGLViewport(0, 0, dof_width, dof_height);
#endif

                gGL.setColorMask(true, false);

                gDeferredPostProgram.bind();
                gDeferredPostProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, &mRT->deferredLight, LLTexUnit::TFO_POINT);

                gDeferredPostProgram.uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES, (GLfloat)dst->getWidth(), (GLfloat)dst->getHeight());
                // <FS:Beq> FIRE-13989 DOF should be equivalent in all resolutions of the same rendered image
                // gDeferredPostProgram.uniform1f(LLShaderMgr::DOF_MAX_COF, CameraMaxCoF);
                gDeferredPostProgram.uniform1f(LLShaderMgr::DOF_MAX_COF, adj_COF);
                // </FS:Beq>
                gDeferredPostProgram.uniform1f(LLShaderMgr::DOF_RES_SCALE, CameraDoFResScale);

                mScreenTriangleVB->setBuffer();
                mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

                gDeferredPostProgram.unbind();

                src->flush();
                gGL.setColorMask(true, true);
            }

            { // combine result based on alpha

                dst->bindTarget();
#if !LL_WINDOWS
                llSetGLViewport(0, 0, dst->getWidth(), dst->getHeight());
#endif

                gDeferredDoFCombineProgram.bind();
                gDeferredDoFCombineProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, src, LLTexUnit::TFO_POINT);
                gDeferredDoFCombineProgram.bindTexture(LLShaderMgr::DEFERRED_LIGHT, &mRT->deferredLight, LLTexUnit::TFO_POINT);

                gDeferredDoFCombineProgram.uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES, (GLfloat)dst->getWidth(), (GLfloat)dst->getHeight());
                // <FS:Beq> FIRE-13989 DOF should be equivalent in all resolutions of the same rendered image
                // gDeferredDoFCombineProgram.uniform1f(LLShaderMgr::DOF_MAX_COF, CameraMaxCoF);
                gDeferredDoFCombineProgram.uniform1f(LLShaderMgr::DOF_MAX_COF, adj_COF);
                // </FS:Beq>
                gDeferredDoFCombineProgram.uniform1f(LLShaderMgr::DOF_RES_SCALE, CameraDoFResScale);
                gDeferredDoFCombineProgram.uniform1f(LLShaderMgr::DOF_WIDTH, (dof_width - 1) / (F32)src->getWidth());
                gDeferredDoFCombineProgram.uniform1f(LLShaderMgr::DOF_HEIGHT, (dof_height - 1) / (F32)src->getHeight());

                mScreenTriangleVB->setBuffer();
                mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

                gDeferredDoFCombineProgram.unbind();

                dst->flush();
            }
        }
        else
        {
            copyRenderTarget(src, dst);
        }
    }
}

void LLPipeline::renderFinalize()
{
    // CPU wall-time attribution only; no GPU queries or synchronization.
    const S32 finalize_camera = static_cast<S32>(LLViewerCamera::sCurCameraID);
    const bool measure_finalize = !gCubeSnapshot && !gSnapshot && !sReflectionRender &&
        !sImpostorRender && !sRenderingHUDs &&
        LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        LLStartUp::getStartupState() >= STATE_STARTED;
    using FinalizeClock = std::chrono::steady_clock;
    struct FinalizePhase { const char* name; double milliseconds; };
    std::array<FinalizePhase, 24> finalize_phases{};
    size_t finalize_phase_count = 0;
    FinalizeClock::time_point finalize_started{}, finalize_previous{};
    if (measure_finalize) finalize_started = finalize_previous = FinalizeClock::now();
    const auto mark_finalize = [&](const char* phase)
    {
        if (!measure_finalize) return;
        const auto now = FinalizeClock::now();
        if (finalize_phase_count < finalize_phases.size())
        {
            finalize_phases[finalize_phase_count++] = {
                phase, std::chrono::duration<double, std::milli>(now - finalize_previous).count()};
        }
        finalize_previous = now;
    };

    llrt_telemetry::Scope setupCPU(llrt_telemetry::Stage::PostSetup);
    llassert(!gCubeSnapshot);
    LLVertexBuffer::unbind();
    LLGLState::checkStates();

    assertInitialized();

    if (!gCubeSnapshot && (!gSnapshot || firedodoIsNativeD3D12FullCutoverActive()) && !sReflectionRender && !sImpostorRender &&
        !sRenderingHUDs && (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD) &&
        firedodoIsNativeD3D12FullCutoverActive())
    {
        extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
        extern void firedodoSetNativeUiCustomViewport(bool active, S32 x, S32 y, S32 width, S32 height) noexcept;
        LLGLDisable disableScissor(GL_SCISSOR_TEST);
        LLRenderTarget::sCurFBO = 0;
        gGLViewport[0] = gViewerWindow->getWorldViewRectRaw().mLeft;
        gGLViewport[1] = gViewerWindow->getWorldViewRectRaw().mBottom;
        gGLViewport[2] = gViewerWindow->getWorldViewRectRaw().getWidth();
        gGLViewport[3] = gViewerWindow->getWorldViewRectRaw().getHeight();
        struct FiredodoPermanentGLDisable : public LLGLState
        {
            explicit FiredodoPermanentGLDisable(LLGLenum state) : LLGLState(state, DISABLED_STATE)
            {
                mWasEnabled = false;
            }
        };
        if (firedodoIsNativeD3D12ZeroGlModeActive())
        {
            firedodoSetNativeUiCustomViewport(true, gGLViewport[0], gGLViewport[1], gGLViewport[2], gGLViewport[3]);
            gGL.setColorMask(true, true);
            gGL.setSceneBlendType(LLRender::BT_ALPHA);
            FiredodoPermanentGLDisable resetBlend(GL_BLEND);
            return;
        }
#if !LL_WINDOWS
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        llSetGLViewport(gGLViewport[0], gGLViewport[1], gGLViewport[2], gGLViewport[3]);
        gGL.setColorMask(true, true);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gGL.setSceneBlendType(LLRender::BT_ALPHA);
        FiredodoPermanentGLDisable resetBlend(GL_BLEND);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
#endif
        return;
    }

    LL_RECORD_BLOCK_TIME(FTM_RENDER_BLOOM);
    LL_PROFILE_GPU_ZONE("renderFinalize");

    gGL.color4f(1, 1, 1, 1);
    LLGLDepthTest depth(GL_FALSE);
    LLGLDisable blend(GL_BLEND);
    LLGLDisable cull(GL_CULL_FACE);

    enableLightsFullbright();

    gGL.setColorMask(true, true);
#if !LL_WINDOWS
    glClearColor(0, 0, 0, 0);
#endif

    static LLCachedControl<bool> has_hdr(gSavedSettings, "RenderHDREnabled", true);
    bool hdr = gGLManager.mGLVersion > 4.05f && has_hdr();
    // The scene remains at the DLSS render resolution up to this point. Use
    // the low-res pong target as its pre-upscale post-process buffer.
    LLRenderTarget* preDLSSBuffer = RenderFSAAType == 3 ? &mPostPongMap : &mPostPingMap;
    setupCPU.finish();
    mark_finalize("setup");
    if (hdr)
    {
        {
            llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostSSR);
            copyScreenSpaceReflections(&mRT->screen, &mSceneMap);
            mark_finalize("ssr");
        }

        llrt_telemetry::Scope exposureCPU(llrt_telemetry::Stage::PostExposure);
        generateLuminance(&mRT->screen, &mLuminanceMap);

        generateExposure(&mLuminanceMap, &mExposureMap);
        exposureCPU.finish();
        mark_finalize("exposure");

        static LLCachedControl<F32> cas_sharpness(gSavedSettings, "RenderCASSharpness", 0.4f);
        bool apply_cas = cas_sharpness != 0.0f && gCASProgram.isComplete() && gCASLegacyGammaProgram.isComplete();

        {
            llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostTonemap);
            tonemap(&mRT->screen, apply_cas ? &mRT->deferredLight : preDLSSBuffer, !apply_cas);
            mark_finalize("tonemap");
        }

        if (apply_cas)
        {
            llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostCAS);
            // Gamma Corrects
            applyCAS(&mRT->deferredLight, preDLSSBuffer);
            mark_finalize("cas");
        }
    }
    else
    {
        if (RenderScreenSpaceReflections || RenderUseSSGI)
        {
            llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostSSR);
            copyScreenSpaceReflections(&mRT->screen, &mSceneMap);
            mark_finalize("ssr");
        }
        llrt_telemetry::Scope gammaCPU(llrt_telemetry::Stage::PostGamma);
        gammaCorrect(&mRT->screen, preDLSSBuffer);
        mark_finalize("gamma");
    }

#if !LL_WINDOWS
    // Capture the three live OpenGL stages from one frame so the native sky
    // diagnostic can be compared with Firestorm's actual deferred pipeline.
    // This is deliberately before glow/DoF/DLSS: preDLSSBuffer is the exact
    // final SDR input that the viewer would hand to those later consumers.
    static LLCachedControl<bool> capture_sky_oracle_once(
        gSavedSettings, "RenderExperimentalD3D12SkyGLOracleCaptureOnce", false);
    if (capture_sky_oracle_once)
    {
        gSavedSettings.setBOOL("RenderExperimentalD3D12SkyGLOracleCaptureOnce", false);
        const std::string directory = gDirUtilp->getExpandedFilename(
            LL_PATH_LOGS, "firedodo-sky-oracle-" + LLUUID::generateNewID().asString());
        if (LLFile::mkdir(directory) != 0)
        {
            LL_WARNS("Firedodo") << "Sky GL oracle capture directory creation failed: "
                                  << directory << LL_ENDL;
        }
        else
        {
            firedodo_alpha_capture::capturedBytes = 0;
            firedodo_alpha_capture::limitReported = false;
            const std::string frame = "frame=" + std::to_string(gFrameCount);

            if (mRT->deferredScreen.getNumTextures() > 3)
            {
                firedodo_alpha_capture::snapshot(
                    directory + "/01-deferred-emissive",
                    static_cast<int>(mRT->deferredScreen.getWidth()),
                    static_cast<int>(mRT->deferredScreen.getHeight()),
                    mRT->deferredScreen.getTexture(3),
                    frame + "\nstage=raw deferred emissive G-buffer attachment 3");
            }
            else
            {
                LL_WARNS("Firedodo")
                    << "Sky GL oracle has no deferred emissive attachment; textures="
                    << mRT->deferredScreen.getNumTextures() << LL_ENDL;
            }

            firedodo_alpha_capture::snapshot(
                directory + "/02-linear-scene",
                static_cast<int>(mRT->screen.getWidth()),
                static_cast<int>(mRT->screen.getHeight()),
                mRT->screen.getTexture(0),
                frame + "\nstage=Firestorm deferred linear scene before presentation");
            firedodo_alpha_capture::snapshot(
                directory + "/03-predlss-sdr",
                static_cast<int>(preDLSSBuffer->getWidth()),
                static_cast<int>(preDLSSBuffer->getHeight()),
                preDLSSBuffer->getTexture(0),
                frame + "\nstage=Firestorm final SDR preDLSS buffer before glow");

            LL_INFOS("Firedodo") << "Sky GL oracle capture complete: " << directory
                                  << " frame=" << gFrameCount << LL_ENDL;
        }
    }
#endif

    mark_finalize("oracle");

    LLVertexBuffer::unbind();

    {
        llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostGlow);
        generateGlow(preDLSSBuffer);
        mark_finalize("glow");
    }

    LLRenderTarget* sourceBuffer = preDLSSBuffer;
    LLRenderTarget* targetBuffer = RenderFSAAType == 3 ? &mFXAAMap : &mPostPongMap;

    gGLViewport[0] = gViewerWindow->getWorldViewRectRaw().mLeft;
    gGLViewport[1] = gViewerWindow->getWorldViewRectRaw().mBottom;
    gGLViewport[2] = gViewerWindow->getWorldViewRectRaw().getWidth();
    gGLViewport[3] = gViewerWindow->getWorldViewRectRaw().getHeight();
#if !LL_WINDOWS
    llSetGLViewport(gGLViewport[0], gGLViewport[1], gGLViewport[2], gGLViewport[3]);
#endif
    mark_finalize("viewport");

    if((RenderDepthOfFieldInEditMode || !LLToolMgr::getInstance()->inBuildMode()) &&
        RenderDepthOfField &&
        !gCubeSnapshot)
    {
        llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostDoF);
        renderDoF(sourceBuffer, targetBuffer);
        std::swap(sourceBuffer, targetBuffer);
        mark_finalize("dof");
    }

    // <FS:Firedodo> 3D-Guided Neural Rendering & DLSS
    if (RenderFSAAType == 3)
    {
        llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostDLSS);
        applyDLSS(sourceBuffer, &mDLSSOutputTarget);
        sourceBuffer = &mDLSSOutputTarget;
        targetBuffer = &mPostPingMap;
        mark_finalize("dlss");
    }
    else if (RenderFSAAType == 1)
    {
        llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostFXAA);
        applyFXAA(sourceBuffer, targetBuffer);
        std::swap(sourceBuffer, targetBuffer);
        mark_finalize("fxaa");
    }
    else if (RenderFSAAType == 2)
    {
        llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostSMAA);
        generateSMAABuffers(sourceBuffer);
        applySMAA(sourceBuffer, targetBuffer);
        std::swap(sourceBuffer, targetBuffer);
        mark_finalize("smaa");
    }

    // Real-time 3D-guided neural material & surface reconstruction pass
    if (FiredodoRenderBridge::getInstance().is3DGuidedNeuralRenderingEnabled() &&
        !FiredodoRenderBridge::getInstance().isDLSSNRActive())
    {
        llrt_telemetry::Scope cpu(llrt_telemetry::Stage::PostNeural);
        applyNeuralMaterials(sourceBuffer, targetBuffer);
        std::swap(sourceBuffer, targetBuffer);
        mark_finalize("neural");
    }
    // </FS:Firedodo>

    // Combine Glow (Bloom) on top of the resolved, anti-aliased & neural-reconstructed frame
    llrt_telemetry::Scope combineCPU(llrt_telemetry::Stage::PostCombine);
    combineGlow(sourceBuffer, targetBuffer);
    std::swap(sourceBuffer, targetBuffer);
    combineCPU.finish();
    mark_finalize("combine");

    // <FS:Beq> Restore shader post proc for Vignette
    llrt_telemetry::Scope auxiliaryCPU(llrt_telemetry::Stage::PostAuxiliary);
    LLRenderTarget* auxActiveBuffer = sourceBuffer;
    LLRenderTarget* auxTargetBuffer = RenderFSAAType == 3
        ? ((auxActiveBuffer == &mPostPingMap) ? &mDLSSOutputTarget : &mPostPingMap)
        : ((auxActiveBuffer == &mPostPingMap) ? &mPostPongMap : &mPostPingMap);
    if (RenderFSAAType && RenderFSAAType != 3)
    {
        auxTargetBuffer = (auxActiveBuffer == &mRT->screen) ? &mPostPingMap : &mRT->screen;
    }
// [RLVa:KB] - @setsphere
    if (RlvActions::hasBehaviour(RLV_BHVR_SETSPHERE))
    {
        LLShaderEffectParams params(auxActiveBuffer, auxTargetBuffer, false);
        LLVfxManager::instance().runEffect(EVisualEffect::RlvSphere, &params);
        // flip the buffers round
        auxActiveBuffer = params.m_pDstBuffer;
        auxTargetBuffer = params.m_pSrcBuffer;
    }
// [/RLVa:KB]

    if (renderVignette(auxActiveBuffer, auxTargetBuffer))
    {
        std::swap(auxActiveBuffer, auxTargetBuffer);
    };
    // </FS:Beq>
    // <FS:Beq> new shader for snapshot frame helper
    if (renderSnapshotFrame(auxActiveBuffer, auxTargetBuffer))
    {
        std::swap(auxActiveBuffer, auxTargetBuffer);
    };

    sourceBuffer = auxActiveBuffer;
    // </FS:Beq>
    if (RenderBufferVisualization > -1)
    {
        switch (RenderBufferVisualization)
        {
        case 0:
        case 1:
        case 2:
        case 3:
            visualizeBuffers(&mRT->deferredScreen, sourceBuffer, RenderBufferVisualization);
            break;
        case 4:
            visualizeBuffers(&mLuminanceMap, sourceBuffer, 0);
            break;
        case 5:
        {
            if (RenderFSAAType > 0)
            {
                visualizeBuffers(&mFXAAMap, sourceBuffer, 0);
            }
            break;
        }
        case 6:
        {
            if (RenderFSAAType == 2)
            {
                visualizeBuffers(&mSMAABlendBuffer, sourceBuffer, 0);
            }
            break;
        }
        default:
            break;
        }
    }

    // Present the screen target.
    auxiliaryCPU.finish();
    mark_finalize("aux");
    llrt_telemetry::Scope screenCPU(llrt_telemetry::Stage::PostScreen);

    gDeferredPostNoDoFNoiseProgram.bind(); // Add noise as part of final render to screen pass to avoid damaging other post effects

    // Whatever is last in the above post processing chain should _always_ be rendered directly here.  If not, expect problems.
    gDeferredPostNoDoFNoiseProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, sourceBuffer);
    gDeferredPostNoDoFNoiseProgram.bindTexture(LLShaderMgr::DEFERRED_DEPTH, &mRT->deferredScreen, true);

    gDeferredPostNoDoFNoiseProgram.uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES, (GLfloat)sourceBuffer->getWidth(), (GLfloat)sourceBuffer->getHeight());

    {
        LLGLDepthTest depth_test(GL_TRUE, GL_TRUE, GL_ALWAYS);
        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
    }

    gDeferredPostNoDoFNoiseProgram.unbind();

    screenCPU.finish();
    mark_finalize("screen");
    llrt_telemetry::Scope tailCPU(llrt_telemetry::Stage::PostTail);
    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    renderSnapshotGuidesOverlay(); // <FS:Beq/> Render snapshot guides as part of UI
    renderFocusPoint(); // <FS:Beq/> FIRE-32023 render focus point

    if (hasRenderDebugMask(LLPipeline::RENDER_DEBUG_PHYSICS_SHAPES))
    {
        renderPhysicsDisplay();
    }

    /*if (LLRenderTarget::sUseFBO && !gCubeSnapshot)
    { // copy depth buffer from mRT->screen to framebuffer
        LLRenderTarget::copyContentsToFramebuffer(mRT->screen, 0, 0, mRT->screen.getWidth(), mRT->screen.getHeight(), 0, 0,
                                                  mRT->screen.getWidth(), mRT->screen.getHeight(),
                                                  GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT, GL_NEAREST);
    }*/

    LLVertexBuffer::unbind();

    if (FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationPending() &&
        FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesWater())
    {
        // Water and both sorted-alpha pools are now staged. Complete only after
        // post-deferred drawing; a missing water layer remains a valid frame.
        FiredodoRenderBridge::getInstance().completeSkyTerrainDLSSPresentation(nullptr);
    }

    // flush calls made to "addTrianglesDrawn" so far to stats machinery
    recordTrianglesDrawn();
    mark_finalize("tail");
    if (measure_finalize)
    {
        const double finalize_total =
            std::chrono::duration<double, std::milli>(finalize_previous - finalize_started).count();
        static FinalizeClock::time_point next_finalize_report{};
        if (finalize_total > 20.0 && finalize_previous >= next_finalize_report)
        {
            next_finalize_report = finalize_previous + std::chrono::seconds(2);
            std::ostringstream phases;
            phases << std::fixed << std::setprecision(3);
            for (size_t i = 0; i < finalize_phase_count; ++i)
            {
                if (i) phases << ",";
                phases << finalize_phases[i].name << ":" << finalize_phases[i].milliseconds;
            }
            LL_WARNS("Firedodo") << "FinalizeSlow frame=" << LLFrameTimer::getFrameCount()
                << " camera=" << finalize_camera
                << " hdr=" << hdr << " aa=" << RenderFSAAType
                << " totalMs=" << finalize_total << " phasesMs=[" << phases.str() << "]"
                << " cpuWallTime=1 gpuWaitAdded=0" << LL_ENDL;
        }
    }

}

void LLPipeline::bindLightFunc(LLGLSLShader& shader)
{
    S32 channel = shader.enableTexture(LLShaderMgr::DEFERRED_LIGHTFUNC);
    if (channel > -1)
    {
        gGL.getTexUnit(channel)->bindManual(LLTexUnit::TT_TEXTURE, mLightFunc);
    }

    channel = shader.enableTexture(LLShaderMgr::DEFERRED_BRDF_LUT, LLTexUnit::TT_TEXTURE);
    if (channel > -1)
    {
        mPbrBrdfLut.bindTexture(0, channel);
    }
}

void LLPipeline::bindShadowMaps(LLGLSLShader& shader)
{
    shader.uniform1i(LLShaderMgr::CUBE_SNAPSHOT, (gCubeSnapshot || mHeroProbeManager.isRenderingPlanarMirror()) ? 1 : 0);

    for (U32 i = 0; i < 4; i++)
    {
        LLRenderTarget* shadow_target = getSunShadowTarget(i);
        if (shadow_target)
        {
            S32 channel = shader.enableTexture(LLShaderMgr::DEFERRED_SHADOW0 + i, LLTexUnit::TT_TEXTURE);
            if (channel > -1)
            {
                gGL.getTexUnit(channel)->bind(getSunShadowTarget(i), true);
            }
        }
    }

    for (U32 i = 4; i < 6; i++)
    {
        S32 channel = shader.enableTexture(LLShaderMgr::DEFERRED_SHADOW0 + i);
        if (channel > -1)
        {
            LLRenderTarget* shadow_target = getSpotShadowTarget(i - 4);
            if (shadow_target)
            {
                gGL.getTexUnit(channel)->bind(shadow_target, true);
            }
        }
    }
}

void LLPipeline::bindDeferredShaderFast(LLGLSLShader& shader)
{
    if (shader.mCanBindFast)
    { // was previously fully bound, use fast path
        shader.bind();
        shader.uniform1i(LLShaderMgr::CUBE_SNAPSHOT, (gCubeSnapshot || mHeroProbeManager.isRenderingPlanarMirror()) ? 1 : 0);
        bindLightFunc(shader);
        bindShadowMaps(shader);
        bindReflectionProbes(shader);
        std::string cpuSkyDiagnostic;
        FiredodoRenderBridge::getInstance().captureNativeWorldCpuSkyBinding(
            LLFrameTimer::getFrameCount(),shader,cpuSkyDiagnostic);
    }
    else
    { //wasn't previously bound, use slow path
        bindDeferredShader(shader);
        shader.mCanBindFast = true;
    }
}

void LLPipeline::bindDeferredShader(LLGLSLShader& shader, LLRenderTarget* light_target, LLRenderTarget* depth_target)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LLRenderTarget* deferred_target       = &mRT->deferredScreen;
    LLRenderTarget* deferred_light_target = &mRT->deferredLight;

    shader.bind();
    shader.uniform1i(LLShaderMgr::CUBE_SNAPSHOT, (gCubeSnapshot || mHeroProbeManager.isRenderingPlanarMirror()) ? 1 : 0);
    S32 channel = 0;
    channel = shader.enableTexture(LLShaderMgr::DEFERRED_DIFFUSE, deferred_target->getUsage());
    if (channel > -1)
    {
        deferred_target->bindTexture(0,channel, LLTexUnit::TFO_POINT); // frag_data[0]
        gGL.getTexUnit(channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }

    channel = shader.enableTexture(LLShaderMgr::DEFERRED_SPECULAR, deferred_target->getUsage());
    if (channel > -1)
    {
        deferred_target->bindTexture(1, channel, LLTexUnit::TFO_POINT); // frag_data[1]
        gGL.getTexUnit(channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }

    channel = shader.enableTexture(LLShaderMgr::NORMAL_MAP, deferred_target->getUsage());
    if (channel > -1)
    {
        deferred_target->bindTexture(2, channel, LLTexUnit::TFO_POINT); // frag_data[2]
        gGL.getTexUnit(channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }

    channel = shader.enableTexture(LLShaderMgr::DEFERRED_EMISSIVE, deferred_target->getUsage());
    if (channel > -1)
    {
        deferred_target->bindTexture(3, channel, LLTexUnit::TFO_POINT); // frag_data[3]
        gGL.getTexUnit(channel)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }

    channel = shader.enableTexture(LLShaderMgr::DEFERRED_DEPTH, deferred_target->getUsage());
    if (channel > -1)
    {
        if (depth_target)
        {
            gGL.getTexUnit(channel)->bind(depth_target, true);
        }
        else
        {
            gGL.getTexUnit(channel)->bind(deferred_target, true);
        }
        stop_glerror();
    }

    channel = shader.enableTexture(LLShaderMgr::EXPOSURE_MAP);
    if (channel > -1)
    {
        gGL.getTexUnit(channel)->bind(&mExposureMap);
    }

    if (shader.getUniformLocation(LLShaderMgr::VIEWPORT) != -1)
    {
        shader.uniform4f(LLShaderMgr::VIEWPORT, (F32) gGLViewport[0],
                                    (F32) gGLViewport[1],
                                    (F32) gGLViewport[2],
                                    (F32) gGLViewport[3]);
    }

    if (sReflectionRender && !shader.getUniformLocation(LLShaderMgr::MODELVIEW_MATRIX))
    {
        shader.uniformMatrix4fv(LLShaderMgr::MODELVIEW_MATRIX, 1, false, glm::value_ptr(mReflectionModelView));
    }

    channel = shader.enableTexture(LLShaderMgr::DEFERRED_NOISE);
    if (channel > -1)
    {
        gGL.getTexUnit(channel)->bindManual(LLTexUnit::TT_TEXTURE, mNoiseMap);
        gGL.getTexUnit(channel)->setTextureFilteringOption(LLTexUnit::TFO_POINT);
    }

    bindLightFunc(shader);

    stop_glerror();

    light_target = light_target ? light_target : deferred_light_target;
    channel = shader.enableTexture(LLShaderMgr::DEFERRED_LIGHT, light_target->getUsage());
    if (channel > -1)
    {
        if (light_target->isComplete())
        {
            light_target->bindTexture(0, channel, LLTexUnit::TFO_POINT);
        }
        else
        {
            gGL.getTexUnit(channel)->bindFast(LLViewerFetchedTexture::sWhiteImagep);
        }
    }

    stop_glerror();

    bindShadowMaps(shader);

    stop_glerror();

    F32 mat[16*6];
    for (U32 i = 0; i < 16; i++)
    {
        mat[i] = glm::value_ptr(mSunShadowMatrix[0])[i];
        mat[i+16] = glm::value_ptr(mSunShadowMatrix[1])[i];
        mat[i+32] = glm::value_ptr(mSunShadowMatrix[2])[i];
        mat[i+48] = glm::value_ptr(mSunShadowMatrix[3])[i];
        mat[i+64] = glm::value_ptr(mSunShadowMatrix[4])[i];
        mat[i+80] = glm::value_ptr(mSunShadowMatrix[5])[i];
    }

    shader.uniformMatrix4fv(LLShaderMgr::DEFERRED_SHADOW_MATRIX, 6, false, mat);

    stop_glerror();

    if (!LLPipeline::sReflectionProbesEnabled)
    {
        channel = shader.enableTexture(LLShaderMgr::ENVIRONMENT_MAP, LLTexUnit::TT_CUBE_MAP);
        if (channel > -1)
        {
            LLCubeMap* cube_map = gSky.mVOSkyp ? gSky.mVOSkyp->getCubeMap() : NULL;
            if (cube_map)
            {
                cube_map->enable(channel);
                cube_map->bind();
            }

            F32* m = gGLModelView;

            F32 mat[] = { m[0], m[1], m[2],
                          m[4], m[5], m[6],
                          m[8], m[9], m[10] };

            shader.uniformMatrix3fv(LLShaderMgr::DEFERRED_ENV_MAT, 1, true, mat);
        }
    }

    bindReflectionProbes(shader);

    // <FS:Firedodo> Ensure sceneMap is bound for SSGI even if reflection probes are disabled
    channel = shader.enableTexture(LLShaderMgr::SCENE_MAP);
    if (channel > -1)
    {
        firedodo_bridge::bindOptionalRenderTarget(*gGL.getTexUnit(channel), mSceneMap,
                                                  LLViewerFetchedTexture::sWhiteImagep);
    }
    // </FS:Firedodo>

    /*if (gCubeSnapshot)
    { // we only really care about the first two values, but the shader needs increasing separation between clip planes
        shader.uniform4f(LLShaderMgr::DEFERRED_SHADOW_CLIP, 1.f, 64.f, 128.f, 256.f);
    }
    else*/
    {
        shader.uniform4fv(LLShaderMgr::DEFERRED_SHADOW_CLIP, 1, mSunClipPlanes.mV);
    }
    shader.uniform1f(LLShaderMgr::DEFERRED_SUN_WASH, RenderDeferredSunWash);
    shader.uniform1f(LLShaderMgr::DEFERRED_SHADOW_NOISE, RenderShadowNoise);
    shader.uniform1f(LLShaderMgr::DEFERRED_BLUR_SIZE, RenderShadowBlurSize);

// <FS:WW> Compute scale factor to match AO appearance between view and snapshot.
    F32 screen_to_target_scale_factor = (F32)gViewerWindow->getWindowHeightRaw() / deferred_target->getHeight();
    //shader.uniform1f(LLShaderMgr::DEFERRED_SSAO_RADIUS, RenderSSAOScale);
    shader.uniform1f(LLShaderMgr::DEFERRED_SSAO_RADIUS, RenderSSAOScale / screen_to_target_scale_factor);
    //shader.uniform1f(LLShaderMgr::DEFERRED_SSAO_MAX_RADIUS, (GLfloat)RenderSSAOMaxScale);
    shader.uniform1f(LLShaderMgr::DEFERRED_SSAO_MAX_RADIUS, RenderSSAOMaxScale / screen_to_target_scale_factor);
    // </FS:WW>

    F32 ssao_factor = RenderSSAOFactor;
    shader.uniform1f(LLShaderMgr::DEFERRED_SSAO_FACTOR, ssao_factor);
    shader.uniform1f(LLShaderMgr::DEFERRED_SSAO_FACTOR_INV, 1.0f/ssao_factor);

    LLVector3 ssao_effect = RenderSSAOEffect;

    F32 matrix_diag = (ssao_effect[0] + 2.0f*ssao_effect[1])/3.0f;
    F32 matrix_nondiag = (ssao_effect[0] - ssao_effect[1])/3.0f;
    // This matrix scales (proj of color onto <1/rt(3),1/rt(3),1/rt(3)>) by
    // value factor, and scales remainder by saturation factor
    F32 ssao_effect_mat[] = {   matrix_diag, matrix_nondiag, matrix_nondiag,
                                matrix_nondiag, matrix_diag, matrix_nondiag,
                                matrix_nondiag, matrix_nondiag, matrix_diag};
    shader.uniformMatrix3fv(LLShaderMgr::DEFERRED_SSAO_EFFECT_MAT, 1, GL_FALSE, ssao_effect_mat);

    //F32 shadow_offset_error = 1.f + RenderShadowOffsetError * fabsf(LLViewerCamera::getInstance()->getOrigin().mV[2]);
    F32 shadow_bias_error = RenderShadowBiasError * fabsf(LLViewerCamera::getInstance()->getOrigin().mV[2])/3000.f;
    F32 shadow_bias       = RenderShadowBias + shadow_bias_error;

    shader.uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES, (GLfloat)deferred_target->getWidth(), (GLfloat)deferred_target->getHeight());
    shader.uniform1f(LLShaderMgr::DEFERRED_NEAR_CLIP, LLViewerCamera::getInstance()->getNear()*2.f);
    shader.uniform1f (LLShaderMgr::DEFERRED_SHADOW_OFFSET, RenderShadowOffset); //*shadow_offset_error);
    shader.uniform1f(LLShaderMgr::DEFERRED_SHADOW_BIAS, shadow_bias);
    shader.uniform1f(LLShaderMgr::DEFERRED_SPOT_SHADOW_OFFSET, RenderSpotShadowOffset);
    shader.uniform1f(LLShaderMgr::DEFERRED_SPOT_SHADOW_BIAS, RenderSpotShadowBias);

    shader.uniform3fv(LLShaderMgr::DEFERRED_SUN_DIR, 1, mTransformedSunDir.mV);
    shader.uniform3fv(LLShaderMgr::DEFERRED_MOON_DIR, 1, mTransformedMoonDir.mV);
    shader.uniform2f(LLShaderMgr::DEFERRED_SHADOW_RES, (GLfloat)mRT->shadow[0].getWidth(), (GLfloat)mRT->shadow[0].getHeight());
    shader.uniform2f(LLShaderMgr::DEFERRED_PROJ_SHADOW_RES, (GLfloat)mSpotShadow[0].getWidth(), (GLfloat)mSpotShadow[0].getHeight());
    shader.uniform1f(LLShaderMgr::DEFERRED_DEPTH_CUTOFF, RenderEdgeDepthCutoff);
    shader.uniform1f(LLShaderMgr::DEFERRED_NORM_CUTOFF, RenderEdgeNormCutoff);

    shader.uniform1i(LLShaderMgr::CUBE_SNAPSHOT, (gCubeSnapshot || mHeroProbeManager.isRenderingPlanarMirror()) ? 1 : 0);

    if (shader.getUniformLocation(LLShaderMgr::DEFERRED_NORM_MATRIX) >= 0)
    {
        glm::mat4 norm_mat = glm::transpose(glm::inverse(get_current_modelview()));
        shader.uniformMatrix4fv(LLShaderMgr::DEFERRED_NORM_MATRIX, 1, false, glm::value_ptr(norm_mat));
    }

    // auto adjust legacy sun color if needed
    static LLCachedControl<bool> should_auto_adjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);
    static LLCachedControl<F32> auto_adjust_sun_color_scale(gSavedSettings, "RenderSkyAutoAdjustSunColorScale", 1.f);
    LLSettingsSky::ptr_t psky = LLEnvironment::instance().getCurrentSky();
    LLColor3 sun_diffuse(mSunDiffuse.mV);
    if (should_auto_adjust && psky->canAutoAdjust())
    {
        sun_diffuse *= auto_adjust_sun_color_scale;
    }

    shader.uniform3fv(LLShaderMgr::SUNLIGHT_COLOR, 1, sun_diffuse.mV);
    shader.uniform3fv(LLShaderMgr::MOONLIGHT_COLOR, 1, mMoonDiffuse.mV);

    shader.uniform1f(LLShaderMgr::REFLECTION_PROBE_MAX_LOD, mReflectionMapManager.mMaxProbeLOD);

    // <FS:Firedodo> Pass camera projection matrix and RTX contact shadows state to deferred shaders
    glm::mat4 proj = get_current_projection();
    shader.uniformMatrix4fv(LLShaderMgr::PROJECTION_MATRIX, 1, GL_FALSE, glm::value_ptr(proj));

    static LLStaticHashedString sRTXContactShadows("rtx_contact_shadows");
    shader.uniform1i(sRTXContactShadows, RenderRTXContactShadows ? 1 : 0);

    static LLStaticHashedString sRTXReplaceShadows("rtx_replace_shadows");
    shader.uniform1i(sRTXReplaceShadows, RenderRTXReplaceShadows ? 1 : 0);

    static LLStaticHashedString sRTXShadowPenumbra("rtx_shadow_penumbra");
    shader.uniform1f(sRTXShadowPenumbra, RenderRTXShadowPenumbra);

    static LLStaticHashedString sVolumetricRays("volumetric_rays");
    shader.uniform1i(sVolumetricRays, RenderVolumetricRays ? 1 : 0);

    F32 haze_mod = 1.0f;
    if (psky)
    {
        F32 haze = psky->getHazeDensity() * psky->getDensityMultiplier();
        haze_mod = llclamp(0.45f + 0.55f * haze, 0.20f, 2.5f);
    }
    else
    {
        haze_mod = llclamp(0.5f + 0.5f * gSky.getFogRatio(), 0.20f, 2.5f);
    }

    static LLStaticHashedString sVolumetricDensity("volumetric_density");
    shader.uniform1f(sVolumetricDensity, RenderVolumetricDensity * haze_mod);

    static LLStaticHashedString sUseGTAO("use_gtao");
    shader.uniform1i(sUseGTAO, RenderUseGTAO ? 1 : 0);

    static LLStaticHashedString sGTAORadius("gtao_radius");
    shader.uniform1f(sGTAORadius, RenderGTAORadius);

    glm::mat4 inv_view = glm::inverse(get_current_modelview());
    static LLStaticHashedString sInvViewMat("inv_modelview");
    shader.uniformMatrix4fv(sInvViewMat, 1, GL_FALSE, glm::value_ptr(inv_view));

    static LLStaticHashedString sFrameTime("time");
    shader.uniform1f(sFrameTime, (F32)gFrameTimeSeconds);

    static LLStaticHashedString sRTXLocalContactShadows("rtx_local_contact_shadows");
    shader.uniform1i(sRTXLocalContactShadows, RenderRTXLocalContactShadows ? 1 : 0);

    static LLStaticHashedString sSpecularOcclusion("use_specular_occlusion");
    shader.uniform1i(sSpecularOcclusion, RenderSpecularOcclusion ? 1 : 0);

    static LLStaticHashedString sSSGIEmissiveBounce("ssgi_emissive_bounce");
    shader.uniform1f(sSSGIEmissiveBounce, RenderSSGIEmissiveBounce);

    static LLStaticHashedString sWaterCaustics("use_water_caustics");
    shader.uniform1i(sWaterCaustics, RenderWaterCaustics ? 1 : 0);

    static LLStaticHashedString sWaterCausticsIntensity("water_caustics_intensity");
    shader.uniform1f(sWaterCausticsIntensity, RenderWaterCausticsIntensity);
    // </FS:Firedodo>
    std::string cpuSkyDiagnostic;
    FiredodoRenderBridge::getInstance().captureNativeWorldCpuSkyBinding(
        LLFrameTimer::getFrameCount(),shader,cpuSkyDiagnostic);
}


LLColor3 pow3f(LLColor3 v, F32 f)
{
    v.mV[0] = powf(v.mV[0], f);
    v.mV[1] = powf(v.mV[1], f);
    v.mV[2] = powf(v.mV[2], f);
    return v;
}

LLVector4 pow4fsrgb(LLVector4 v, F32 f)
{
    v.mV[0] = powf(v.mV[0], f);
    v.mV[1] = powf(v.mV[1], f);
    v.mV[2] = powf(v.mV[2], f);
    return v;
}

namespace
{
#if !LL_WINDOWS
bool defaultProbeSourceView()
{
    return gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
        firedodo_native::activeDefaultProbeViewerCapture().active();
}

// These queries witness the linked program and original scalar UBO. The only
// image bytes copied here belong to analytic lookup tables, never scene/probe
// render targets. Ordinary main-view capture is deliberately a separate path.
void captureDefaultProbeSoften(LLGLSLShader& shader,LLRenderTarget& screen,LLRenderTarget& deferred) noexcept
{
    using namespace firedodo_native;
    auto& source=activeDefaultProbeViewerCapture();
    if(!defaultProbeSourceView()) return;
    try
    {
        auto* scene=source.scene();
        if(!scene || scene->observation.frame!=static_cast<Id>(LLFrameTimer::getFrameCount()) ||
            scene->census.pass(ReflectionProbeSourcePass::Lighting).drawn ||
            scene->observation.extent.width!=screen.getWidth() || scene->observation.extent.height!=screen.getHeight())
            { source.fail("default-source-soften-frame-or-duplicate"); return; }
        ++scene->census.pass(ReflectionProbeSourcePass::Lighting).drawn;
        struct Api
        {
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
            decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
            decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
            decltype(::glGetActiveUniformBlockiv) glGetActiveUniformBlockiv=::glGetActiveUniformBlockiv;
            decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
            decltype(::glGetInteger64i_v) glGetInteger64i_v=::glGetInteger64i_v;
            decltype(::glGetNamedBufferParameteriv) glGetNamedBufferParameteriv=::glGetNamedBufferParameteriv;
            decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
            decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
            decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
            decltype(&::glGetError) glGetError=&::glGetError;
            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
        } api;
        if(glGetError()!=GL_NO_ERROR || !shader.mProgramObject || !glGetTextureLevelParameteriv)
            { source.fail("default-source-soften-dirty-or-missing-api"); return; }
        const auto location=[&](const char* name,GLenum type,bool optional=false) -> GLint {
            GLuint index=GL_INVALID_INDEX; glGetUniformIndices(shader.mProgramObject,1,&name,&index);
            if(index==GL_INVALID_INDEX) return optional?-1:-2;
            GLint actual=0,count=0;
            glGetActiveUniformsiv(shader.mProgramObject,1,&index,GL_UNIFORM_TYPE,&actual);
            glGetActiveUniformsiv(shader.mProgramObject,1,&index,GL_UNIFORM_SIZE,&count);
            if(actual!=static_cast<GLint>(type) || count!=1) return -2;
            const GLint result=glGetUniformLocation(shader.mProgramObject,name);
            return result<0?-2:result;
        };
        const auto integer=[&](const char* name,int& value,bool optional=false) {
            const auto at=location(name,GL_INT,optional);
            if(at==-1) { value=0; return true; }
            if(at<0) return false; glGetUniformiv(shader.mProgramObject,at,&value);
            return glGetError()==GL_NO_ERROR;
        };
        const auto values=[&](const char* name,GLenum type,float* output) {
            const auto at=location(name,type); if(at<0) return false;
            glGetUniformfv(shader.mProgramObject,at,output); return glGetError()==GL_NO_ERROR;
        };
        auto& features=scene->features;
        if(deferred.getNumTextures()!=4 || screen.getNumTextures()!=1 || !deferred.getDepth() || !screen.getTexture(0))
            { source.fail("default-source-gbuffer-attachment-count"); return; }
        std::array<ProbeSourceTextureFormatObservation,6> sourceFormats{};
        for(unsigned index=0;index<sourceFormats.size();++index)
        {
            const GLuint texture=index<4?deferred.getTexture(index):index==4?deferred.getDepth():screen.getTexture(0);
            std::string formatDiagnostic;
            if(!captureProbeSourceTextureFormat(api,texture,sourceFormats[index],formatDiagnostic))
            {
                LL_WARNS("Firedodo") << "NativeDefaultProbeSource FORMAT_REJECT role=" << index
                    << " detail=" << formatDiagnostic << LL_ENDL;
                source.fail("default-source-texture-storage-format"); return;
            }
            if(index<5) features.gbufferFormats[index]=sourceFormats[index].effectiveFormat;
            else features.sourceHdrFormat=sourceFormats[index].effectiveFormat;
            if(sourceFormats[index].canonicalized)
            {
                const auto& storage=sourceFormats[index];
                LL_INFOS("Firedodo") << "NativeDefaultProbeSource FORMAT_STORAGE role=" << index
                    << " reported=" << storage.reportedFormat << " effective=" << storage.effectiveFormat
                    << " bits=" << storage.rgbaBits[0] << ',' << storage.rgbaBits[1] << ','
                    << storage.rgbaBits[2] << ',' << storage.rgbaBits[3]
                    << " types=" << storage.rgbaTypes[0] << ',' << storage.rgbaTypes[1] << ','
                    << storage.rgbaTypes[2] << ',' << storage.rgbaTypes[3] << LL_ENDL;
            }
        }
        features.refmapLevel=-1;
        const auto define=[&](const char* name,std::string& output) {
            auto local=shader.mDefines.find(name);
            if(local!=shader.mDefines.end()) { output=local->second; return true; }
            auto global=LLGLSLShader::sGlobalDefines.find(name);
            if(global!=LLGLSLShader::sGlobalDefines.end()) { output=global->second; return true; }
            return false;
        };
        std::string level;
        const auto expectedLevel=source.sameLevelMode?source.sameLevelDefault->config.probeLevel:0u;
        if(!define("REFMAP_LEVEL",level) || level!=std::to_string(expectedLevel))
        {
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource LINKED_PROFILE_REJECT program="
                << shader.mProgramObject << " shader=" << shader.mName << " refmapLevel=" << level
                << " detail=requires-linked-default-only-refmap-level" << LL_ENDL;
            source.fail("default-source-linked-probe-profile"); return;
        }
        DefaultProbeCubeSnapshotScope cubeScope;
        cubeScope.defaultSourceCube=defaultProbeSourceView();
        cubeScope.shaderLevel=shader.mShaderLevel;
        cubeScope.refmapLevel=level;
        cubeScope.linkedDefinesObserved=true;
        std::string consumerDefine;
        cubeScope.ssrDefined=define("SSR",consumerDefine);
        cubeScope.sunShadowDefined=define("SUN_SHADOW",consumerDefine);
        cubeScope.spotShadowDefined=define("SPOT_SHADOW",consumerDefine);
        cubeScope.hasSunShadowDefined=define("HAS_SUN_SHADOW",consumerDefine);
        cubeScope.hasShadowsFeature=shader.mFeatures.hasShadows;
        DefaultProbeCubeSnapshotObservation cubeObservation;
        std::string cubeDiagnostic;
        SpatialDefaultProbeCubeSnapshotScope spatialCubeScope;spatialCubeScope.linked=cubeScope;
        spatialCubeScope.actualDefaultSourceCube=source.sameLevelMode && defaultProbeSourceView();
        const bool cubeCaptured=source.sameLevelMode?
            captureSpatialDefaultProbeCubeSnapshot(api,shader.mProgramObject,spatialCubeScope,cubeObservation,cubeDiagnostic):
            captureDefaultProbeCubeSnapshot(api,shader.mProgramObject,cubeScope,cubeObservation,cubeDiagnostic);
        if(!cubeCaptured)
        {
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource LINKED_PROFILE_REJECT program="
                << shader.mProgramObject << " shader=" << shader.mName << " shaderLevel=" << shader.mShaderLevel
                << " refmapLevel=" << level << " ssr=" << cubeScope.ssrDefined
                << " sunShadow=" << cubeScope.sunShadowDefined << " spotShadow=" << cubeScope.spotShadowDefined
                << " hasSunShadow=" << cubeScope.hasSunShadowDefined
                << " hasShadows=" << cubeScope.hasShadowsFeature << " detail=" << cubeDiagnostic << LL_ENDL;
            source.fail("default-source-linked-probe-profile"); return;
        }
        features.cubeSnapshot=cubeObservation.cubeSnapshot;
        LL_INFOS("Firedodo") << "NativeDefaultProbeSource LINKED_PROFILE frame=" << scene->observation.frame
            << " program=" << shader.mProgramObject << " refmapLevel=" << level
            << " cubeSnapshot=" << features.cubeSnapshot << " uniformActive=" << cubeObservation.uniformActive
            << " detail=" << cubeDiagnostic << LL_ENDL;
        features.refmapLevel=static_cast<int>(expectedLevel);
        int flag=0;
        const auto feature=[&](const char* name,bool& output) {
            if(!integer(name,flag,true) || (flag!=0 && flag!=1)) return false;
            output=flag!=0; return true;
        };
        if(!feature("use_ssgi",features.ssgi) || !feature("use_sss",features.sss) ||
            !feature("use_cloud_shadows",features.cloudShadows) || !feature("volumetric_rays",features.volumetric) ||
            !feature("use_water_caustics",features.waterCaustics))
            { source.fail("default-source-linked-post-features"); return; }
        // Stock SSAO and SSR explicitly bypass cube_snapshot, independently
        // of their compiled permutations. HERO/planar paths do not bypass it.
        features.ssao=false;
        if(!integer("has_planar_mirror",features.hasPlanarMirror,true))
            { source.fail("default-source-planar-uniform"); return; }
        std::string hero;
        if(location("has_planar_mirror",GL_INT,true)==-1 && define("HERO_PROBES",hero))
            { source.fail("default-source-unobserved-hero-planar"); return; }
        auto& manager=gPipeline.mReflectionMapManager;
        const auto block=glGetUniformBlockIndex(shader.mProgramObject,"ReflectionProbes");
        const auto& data=manager.firedodoProbeData();
        ProbeUniformBufferObservation probeBuffer;
        std::string probeBufferDiagnostic;
        if(!captureProbeUniformBufferBinding(api,shader.mProgramObject,block,
            manager.firedodoProbeUniformBufferName(),sizeof(data),probeBuffer,probeBufferDiagnostic))
        {
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource UBO_REJECT detail=" << probeBufferDiagnostic << LL_ENDL;
            source.fail("default-source-probe-ubo-layout-or-range"); return;
        }
        LL_INFOS("Firedodo") << "NativeDefaultProbeSource UBO frame=" << scene->observation.frame
            << " blockBytes=" << probeBuffer.blockBytes << " binding=" << probeBuffer.binding
            << " indexedSize=" << probeBuffer.indexedSize << " allocationBytes=" << probeBuffer.allocationBytes
            << " effectiveBytes=" << probeBuffer.effectiveBytes << LL_ENDL;
        features.heroProbeCount=data.heroProbeCount;
        features.observed=true;
        if(!(source.sameLevelMode?features.supportedAtLevel(expectedLevel):features.supported()) ||
            data.refmapCount<1 || data.refIndex[0][0]<0)
        {
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource PROFILE_REJECT frame=" << scene->observation.frame
                << " rawFormats=" << sourceFormats[0].reportedFormat << ',' << sourceFormats[1].reportedFormat << ','
                << sourceFormats[2].reportedFormat << ',' << sourceFormats[3].reportedFormat << ','
                << sourceFormats[4].reportedFormat << ',' << sourceFormats[5].reportedFormat
                << " effectiveFormats=" << features.gbufferFormats[0] << ',' << features.gbufferFormats[1] << ','
                << features.gbufferFormats[2] << ',' << features.gbufferFormats[3] << ','
                << features.gbufferFormats[4] << ',' << features.sourceHdrFormat
                << " cubeSnapshot=" << features.cubeSnapshot << " refmapLevel=" << features.refmapLevel
                << " heroProbeCount=" << features.heroProbeCount << " planar=" << features.hasPlanarMirror
                << " ssao=" << features.ssao << " ssgi=" << features.ssgi << " sss=" << features.sss
                << " cloudShadows=" << features.cloudShadows << " volumetric=" << features.volumetric
                << " waterCaustics=" << features.waterCaustics << " hdri=" << features.hdri
                << " refmapCount=" << data.refmapCount << " refIndex0=" << data.refIndex[0][0] << LL_ENDL;
            source.fail("default-source-effective-profile-unsupported"); return;
        }
        ImpostorLightingObservation lighting; TerrainLightingParameters inactive;
        std::string diagnostic;
        if(source.sameLevelMode && !source.reserveSource(8192))return;
        if(!captureImpostorPostLighting(api,shader.mProgramObject,inactive,lighting,diagnostic) ||
            !captureDeferredSkyColorPolicy(api,shader.mProgramObject,scene->observation.frame,scene->observation.extent,
                scene->skyPolicy,diagnostic))
        {
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource LIGHTING_REJECT detail=" << diagnostic << LL_ENDL;
            source.fail("default-source-effective-soften-lighting"); return;
        }
        scene->lighting=lighting.lighting;
        WaterAbsorptionSnapshot absorption;
        if(!captureWaterAbsorption(api,shader.mProgramObject,scene->observation.frame,scene->observation.extent,
            absorption,diagnostic)) {
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource ABSORPTION_REJECT detail=" << diagnostic << LL_ENDL;
            source.fail("default-source-effective-water-absorption"); return;
        }
        scene->waterAbsorption=absorption;
        auto& pbr=scene->pbrLighting; pbr={}; pbr.frame=scene->observation.frame;
        pbr.probesEnabled=LLPipeline::sReflectionProbesEnabled;
        if(source.sameLevelMode)
        {
            const auto expectedInvProj=terrainLightingInverseProjection(scene->observation.projection);
            if(!waterAbsorptionProjectionMatches(absorption.inverseProjection,expectedInvProj))
            {
                source.fail("default-source-effective-water-absorption-projection");
                return;
            }
            pbr.inverseProjection=expectedInvProj;
        }
        else
        {
            pbr.inverseProjection=absorption.inverseProjection;
        }
        std::array<float,9> environment{};
        if(!values("env_mat",GL_FLOAT_MAT3,environment.data()) ||
            !values("max_probe_lod",GL_FLOAT,&pbr.maxProbeLod) ||
            !integer("use_specular_occlusion",flag))
            { source.fail("default-source-effective-probe-scalars"); return; }
        pbr.specularOcclusion=flag!=0;
        for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column)
            pbr.environmentTransform[row*3+column]=environment[column*3+row];
        auto& influence=scene->defaultProbeInfluence;
        influence={};
        for(unsigned index=0;index<4;++index) influence.index[index]=data.refIndex[0][index];
        if(source.sameLevelMode && influence.index[1]==-1) influence.index[2]=0;
        if(!source.sameLevelMode || influence.index[3]<0)
            std::memcpy(influence.box.data(),data.refBox[0].mMatrix,sizeof(float)*16);
        std::copy_n(data.refSphere[0].mV,4,influence.sphere.begin());
        std::copy_n(data.refParams[0].mV,4,influence.parameters.begin());
        pbr.irradianceScale=influence.parameters[0]; pbr.radianceScale=influence.parameters[1];
        std::copy_n(influence.sphere.begin(),3,pbr.defaultProbeCenterEye.begin()); pbr.defaultProbeRadius=influence.sphere[3];
        if(influence.index[1]<-1 || influence.index[2]<0 || influence.index[2]>64 ||
            (influence.index[1]==-1 && influence.index[2]!=0) ||
            (influence.index[1]>=0 && static_cast<std::size_t>(influence.index[1])*4+influence.index[2]>4096))
            { source.fail("default-source-default-probe-neighbor-range"); return; }
        if(!source.reserveSource(static_cast<std::size_t>(influence.index[2]),sizeof(std::int32_t)))return;
        for(int index=0;index<influence.index[2];++index)
        {
            const auto offset=influence.index[1]*4+index;
            influence.neighbors.push_back(data.refNeighbor[offset]);
        }
        const auto originalLut=[&](const char* name,GLuint expected,bool legacy,SkyTextureSnapshot& output) {
            const auto at=location(name,GL_SAMPLER_2D); if(at<0 || !expected) return false;
            GLint unit=-1,active=0,texture=0,sampler=0,maximum=0;
            glGetUniformiv(shader.mProgramObject,at,&unit); glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
            glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maximum);
            if(unit<0 || unit>=maximum) return false;
            glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture); glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
            glActiveTexture(static_cast<GLenum>(active));
            if(texture<=0 || static_cast<GLuint>(texture)!=expected || sampler || glGetError()!=GL_NO_ERROR) return false;
            if(source.sameLevelMode)
            {
                if(!source.reserveSource(28,sizeof(SkyTextureMip)))return false;
                GLint width=0,height=0;glGetTextureLevelParameteriv(expected,0,GL_TEXTURE_WIDTH,&width);
                glGetTextureLevelParameteriv(expected,0,GL_TEXTURE_HEIGHT,&height);
                if(width<=0 || height<=0 || width>4096 || height>4096 ||
                    std::size_t(width)*std::size_t(height)>source.remainingSource()/32)return false;
            }
            const bool captured=legacy?captureLegacyLightFunc(expected,output):
                captureCachedSkyTexture2D(source.activeTextureCache(),api,expected,0,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,
                    expected,output,&diagnostic,nullptr,
                    source.sameLevelMode?source.remainingSource()/2:SkyTextureSnapshot::maxBytes)==SkyTextureCheck::Ready;
            if(!captured)return false;
            if(!legacy && source.sameLevelMode)
            {
                for(const auto& mip:output.mips)if(!source.reserveSource(mip.bytes.size()))return false;
                if(!source.reserveTextureMips(expected,output))return false;
            }
            else
            {
                for(const auto& mip:output.mips)if(!source.reserveSource(mip.bytes.size(),2))return false;
            }
            return true;
        };
        if(!originalLut("brdfLut",gPipeline.mPbrBrdfLut.getTexture(0),false,pbr.brdf) ||
            !originalLut("lightFunc",gPipeline.mLightFunc,true,pbr.legacyLightFunc))
            { source.fail("default-source-original-analytic-lookups"); return; }
        if(source.sameLevelMode)
        {
            const auto& selection=manager.firedodoSourceSelection();auto& packet=*source.sameLevelDefault;
            if(!manager.firedodoSourceSelectionCurrent(selection) || !(selection.source==packet.source) ||
                selection.view!=scene->observation.view || !source.reserveSource(2,SpatialProbeVolumeSnapshot::byteSize) ||
                !source.reserveSource(selection.rows.size(),2*sizeof(ProbeSourceIdentity)) ||
                !source.reserveSource(selection.volume.influences().size(),3*sizeof(WaterProbeInfluence)))
                {source.fail("same-level-default-source-selection-or-budget");return;}
            for(const auto& row:selection.volume.influences())
                if(!source.reserveSource(row.neighbors.size(),3*sizeof(std::int32_t)))return;
            if(!source.reserveSource(258,2*sizeof(std::uint32_t)) ||
                packet.spatial.capture(selection.frame,selection.revision,expectedLevel,selection.volume,
                    pbr.environmentTransform)!=SpatialProbeCheck::Ready)
                {source.fail("same-level-default-source-spatial-selection");return;}
            packet.selection=selection;
        }
        auto& pass=scene->census.pass(ReflectionProbeSourcePass::Lighting);
        pass.observed=pass.complete=true; ++pass.captured;
        if(glGetError()!=GL_NO_ERROR) source.fail("default-source-soften-query-error");
    }
    catch(...) { source.fail("default-source-soften-capture-ownership"); }
}

// Observe only linked scalar lighting, original analytic LUT and source-eye
// selector ownership. No rendered probe or scene image is read here.
void captureLocalPbrProbeSoften(LLGLSLShader& shader,LLRenderTarget& screen) noexcept
{
    using namespace firedodo_native;
    auto& source=probePbrViewerCapture();
    if(!source.active()||!gCubeSnapshot||LLPipeline::sReflectionRender||LLPipeline::sShadowRender||
        LLPipeline::sRenderingHUDs||LLPipeline::sImpostorRender)return;
    const auto reject=[&](const char* reason){source.fail(PbrMeshMode::Opaque,reason);};
    try
    {
        const auto* face=source.current();auto& manager=gPipeline.mReflectionMapManager;
        const auto& selection=manager.firedodoSourceSelection();
        if(!face||face->source.frame!=static_cast<Id>(LLFrameTimer::getFrameCount())||
            face->camera.extent.width!=screen.getWidth()||face->camera.extent.height!=screen.getHeight()||
            !manager.firedodoSourceSelectionCurrent(selection))
            {reject("local-pbr-soften-source-scope");return;}
        struct Api
        {
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
            decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
            decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
            decltype(::glGetActiveUniformBlockiv) glGetActiveUniformBlockiv=::glGetActiveUniformBlockiv;
            decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
            decltype(::glGetInteger64i_v) glGetInteger64i_v=::glGetInteger64i_v;
            decltype(::glGetNamedBufferParameteriv) glGetNamedBufferParameteriv=::glGetNamedBufferParameteriv;
            decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
            decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
            decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
            decltype(&::glGetError) glGetError=&::glGetError;
            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
        } api;
        if(glGetError()!=GL_NO_ERROR||shader.mShaderLevel<3||!shader.mFeatures.hasReflectionProbes)
            {reject("local-pbr-soften-linked-program");return;}
        const auto location=[&](const char* name,GLenum type,bool optional=false)->GLint {
            GLuint index=GL_INVALID_INDEX;glGetUniformIndices(shader.mProgramObject,1,&name,&index);
            if(index==GL_INVALID_INDEX)return optional?-1:-2;
            GLint actual=0,count=0;glGetActiveUniformsiv(shader.mProgramObject,1,&index,GL_UNIFORM_TYPE,&actual);
            glGetActiveUniformsiv(shader.mProgramObject,1,&index,GL_UNIFORM_SIZE,&count);
            if(actual!=static_cast<GLint>(type)||count!=1)return -2;
            const auto at=glGetUniformLocation(shader.mProgramObject,name);return at<0?-2:at;
        };
        const auto integer=[&](const char* name,int& value,bool optional=false) {
            const auto at=location(name,GL_INT,optional);if(at==-1){value=0;return true;}
            if(at<0)return false;glGetUniformiv(shader.mProgramObject,at,&value);return glGetError()==GL_NO_ERROR;
        };
        const auto values=[&](const char* name,GLenum type,float* output) {
            const auto at=location(name,type);if(at<0)return false;
            glGetUniformfv(shader.mProgramObject,at,output);return glGetError()==GL_NO_ERROR;
        };
        std::string level;const auto found=shader.mDefines.find("REFMAP_LEVEL");
        if(found!=shader.mDefines.end())level=found->second;
        else {const auto global=LLGLSLShader::sGlobalDefines.find("REFMAP_LEVEL");
            if(global!=LLGLSLShader::sGlobalDefines.end())level=global->second;}
        LocalProbeCubeSnapshotScope cubeScope;cubeScope.actualLocalSourceCube=true;
        cubeScope.linked.shaderLevel=shader.mShaderLevel;cubeScope.linked.refmapLevel=level;
        cubeScope.linked.linkedDefinesObserved=true;
        const auto defined=[&](const char* name) {
            return shader.mDefines.count(name)||LLGLSLShader::sGlobalDefines.count(name);
        };
        cubeScope.linked.ssrDefined=defined("SSR");cubeScope.linked.sunShadowDefined=defined("SUN_SHADOW");
        cubeScope.linked.spotShadowDefined=defined("SPOT_SHADOW");cubeScope.linked.hasSunShadowDefined=defined("HAS_SUN_SHADOW");
        cubeScope.linked.hasShadowsFeature=shader.mFeatures.hasShadows;
        DefaultProbeCubeSnapshotObservation cubeObservation;std::string cubeDiagnostic;
        int planar=0;
        if(level!=std::to_string(face->config.probeLevel)||
            !captureLocalProbeCubeSnapshot(api,shader.mProgramObject,cubeScope,cubeObservation,cubeDiagnostic)||
            !integer("has_planar_mirror",planar,true)||planar||manager.firedodoProbeData().heroProbeCount)
            {reject("local-pbr-linked-source-profile");return;}
        ProbeUniformBufferObservation buffer;std::string diagnostic;
        const auto block=glGetUniformBlockIndex(shader.mProgramObject,"ReflectionProbes");
        if(!captureProbeUniformBufferBinding(api,shader.mProgramObject,block,
            manager.firedodoProbeUniformBufferName(),sizeof(manager.firedodoProbeData()),buffer,diagnostic))
            {reject("local-pbr-selector-ubo-binding");return;}
        ImpostorLightingObservation lighting;TerrainLightingParameters inactive;
        if(!captureImpostorPostLighting(api,shader.mProgramObject,inactive,lighting,diagnostic))
            {reject("local-pbr-linked-lighting");return;}
        if(source.capturesEnvironment())
        {
            auto& environment=localProbeEnvironmentCapture();auto* scene=environment.scene();
            if(!environment.localMode || !scene || scene->skyPolicy.frameId ||
                !captureDeferredSkyColorPolicy(api,shader.mProgramObject,face->source.frame,face->camera.extent,
                    scene->skyPolicy,diagnostic))
            {reject("local-environment-linked-sky-policy");return;}
        }
        TerrainPbrLightingSnapshot pbr;pbr.frame=face->source.frame;pbr.probesEnabled=true;
        pbr.inverseProjection=terrainLightingInverseProjection(face->camera.projection);
        std::array<float,9> environment{};int specular=0;
        if(!values("env_mat",GL_FLOAT_MAT3,environment.data())||!values("max_probe_lod",GL_FLOAT,&pbr.maxProbeLod)||
            !integer("use_specular_occlusion",specular)||(specular!=0&&specular!=1))
            {reject("local-pbr-linked-probe-scalars");return;}
        pbr.specularOcclusion=specular!=0;
        for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)pbr.environmentTransform[r*3+c]=environment[c*3+r];
        const auto& global=selection.volume.influences()[0];
        pbr.irradianceScale=global.parameters[0];pbr.radianceScale=global.parameters[1];
        std::copy_n(global.sphere.begin(),3,pbr.defaultProbeCenterEye.begin());pbr.defaultProbeRadius=global.sphere[3];
        const auto lutAt=location("brdfLut",GL_SAMPLER_2D);GLint unit=-1,maximum=0,active=0,texture=0,sampler=0;
        if(lutAt<0){reject("local-pbr-brdf-uniform");return;}
        glGetUniformiv(shader.mProgramObject,lutAt,&unit);glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maximum);
        if(unit<0||unit>=maximum){reject("local-pbr-brdf-unit");return;}
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);glGetIntegerv(GL_SAMPLER_BINDING,&sampler);glActiveTexture(active);
        if(texture<=0||static_cast<GLuint>(texture)!=gPipeline.mPbrBrdfLut.getTexture(0)||sampler||glGetError()!=GL_NO_ERROR||
            face->payloadBytes>=source.byteLimit()||
            captureCachedSkyTexture2D(source.textureCache(),api,texture,0,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,texture,pbr.brdf,
                &diagnostic,nullptr,source.remainingPayloadBytes())!=SkyTextureCheck::Ready)
            {reject("local-pbr-original-brdf-asset");return;}
        if(source.capturesSimple())
        {
            // SIMPLE shares the original legacy deferred lighting terminal.
            // Retain its analytic lookup after checking the actual linked
            // binding and remaining face budget, before any asset readback.
            std::size_t remaining=source.remainingPayloadBytes();
            for(const auto& mip:pbr.brdf.mips)
            {
                if(mip.bytes.size()>remaining){reject("local-opaque-analytic-lut-budget");return;}
                remaining-=mip.bytes.size();
            }
            const auto legacyAt=location("lightFunc",GL_SAMPLER_2D);
            if(legacyAt<0){reject("local-opaque-light-func-uniform");return;}
            glGetUniformiv(shader.mProgramObject,legacyAt,&unit);
            if(unit<0||unit>=maximum){reject("local-opaque-light-func-unit");return;}
            glGetIntegerv(GL_ACTIVE_TEXTURE,&active);glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
            glActiveTexture(static_cast<GLenum>(active));
            GLint width=0,height=0;
            if(texture>0)
            {
                glGetTextureLevelParameteriv(texture,0,GL_TEXTURE_WIDTH,&width);
                glGetTextureLevelParameteriv(texture,0,GL_TEXTURE_HEIGHT,&height);
            }
            if(texture<=0||static_cast<GLuint>(texture)!=gPipeline.mLightFunc||sampler||
                width<=0||height<=0||width>1024||height>1024||
                std::size_t(width)*std::size_t(height)>remaining/16||glGetError()!=GL_NO_ERROR||
                !captureLegacyLightFunc(texture,pbr.legacyLightFunc))
                {reject("local-opaque-original-light-func-asset-or-budget");return;}
        }
        source.lighting(selection,lighting.lighting,pbr);
    }
    catch(...){reject("local-pbr-soften-ownership");}
}

void captureDefaultProbeWaterCopy(LLGLSLShader& shader,LLRenderTarget& color,
    LLRenderTarget& depth,LLRenderTarget& checkpoint) noexcept
{
    using namespace firedodo_native;
    auto& source=activeDefaultProbeViewerCapture();
    if(!defaultProbeSourceView()) return;
    try
    {
        auto* scene=source.scene();
        if(!scene || scene->observation.extent.width!=color.getWidth() ||
            scene->observation.extent.height!=color.getHeight() ||
            !glGetTextureLevelParameteriv || !checkpoint.getDepth() || checkpoint.getNumTextures()!=1 ||
            color.getNumTextures()!=1 || !depth.getDepth())
            { source.fail("default-source-water-copy-targets"); return; }
        GLint colorFormat=0,depthFormat=0;
        glGetTextureLevelParameteriv(checkpoint.getTexture(0),0,GL_TEXTURE_INTERNAL_FORMAT,&colorFormat);
        glGetTextureLevelParameteriv(checkpoint.getDepth(),0,GL_TEXTURE_INTERNAL_FORMAT,&depthFormat);
        scene->waterCheckpointColorFormat=static_cast<std::uint32_t>(colorFormat);
        scene->waterCheckpointDepthFormat=static_cast<std::uint32_t>(depthFormat);
        scene->waterCheckpointExtent={checkpoint.getWidth(),checkpoint.getHeight()};
        if(colorFormat!=GL_RGBA16F || depthFormat!=GL_DEPTH_COMPONENT24)
            { source.fail("default-source-water-copy-checkpoint-format"); return; }
        GLint current=0,active=0,maximum=0;
        glGetIntegerv(GL_CURRENT_PROGRAM,&current); glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maximum);
        if(current<=0 || static_cast<GLuint>(current)!=shader.mProgramObject || maximum<=0)
            { source.fail("default-source-water-copy-program"); return; }
        struct Restore { GLint active; ~Restore(){glActiveTexture(static_cast<GLenum>(active));} } restore{active};
        WaterSceneSampling sampling;
        const char* names[]{"diffuseMap","depthMap"};
        const GLuint textures[]{color.getTexture(0),depth.getDepth()};
        for(unsigned index=0;index<2;++index)
        {
            GLuint uniform=GL_INVALID_INDEX;
            glGetUniformIndices(shader.mProgramObject,1,&names[index],&uniform);
            if(uniform==GL_INVALID_INDEX) { source.fail("default-source-water-copy-sampler-inactive"); return; }
            GLint type=0,count=0; glGetActiveUniformsiv(shader.mProgramObject,1,&uniform,GL_UNIFORM_TYPE,&type);
            glGetActiveUniformsiv(shader.mProgramObject,1,&uniform,GL_UNIFORM_SIZE,&count);
            if(type!=GL_SAMPLER_2D || count!=1) { source.fail("default-source-water-copy-sampler-type"); return; }
            const auto location=glGetUniformLocation(shader.mProgramObject,names[index]);
            GLint unit=-1;if(location>=0)glGetUniformiv(shader.mProgramObject,location,&unit);
            if(unit<0 || unit>=maximum || !textures[index]) { source.fail("default-source-water-copy-sampler-unit"); return; }
            glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
            GLint actual=0,sampler=0;glGetIntegerv(GL_TEXTURE_BINDING_2D,&actual);glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
            if(actual<=0 || static_cast<GLuint>(actual)!=textures[index] || sampler)
                { source.fail("default-source-water-copy-binding"); return; }
            const auto integer=[](GLenum field) {GLint result=0;glGetTexParameteriv(GL_TEXTURE_2D,field,&result);return result;};
            GLfloat anisotropy=1;
            if(gGLManager.mHasAnisotropic)glGetTexParameterfv(GL_TEXTURE_2D,0x84fe,&anisotropy);
            if(!waterSceneSamplerFromGL(integer(GL_TEXTURE_MIN_FILTER),integer(GL_TEXTURE_MAG_FILTER),
                integer(GL_TEXTURE_WRAP_S),integer(GL_TEXTURE_WRAP_T),integer(GL_TEXTURE_BASE_LEVEL),
                integer(GL_TEXTURE_COMPARE_MODE),anisotropy,sampling.samplers[index]))
                { source.fail("default-source-water-copy-sampling"); return; }
        }
        if(glGetError()!=GL_NO_ERROR) { source.fail("default-source-water-copy-query"); return; }
        sampling.captured=true;scene->waterCopySampling=sampling;
    }
    catch(...) { source.fail("default-source-water-copy-ownership"); }
}
#endif
}

void firedodo_native::captureReflectionProbeSourceWaterCopy(LLGLSLShader& shader,LLRenderTarget& color,
    LLRenderTarget& depth,LLRenderTarget& checkpoint) noexcept
{
#if !LL_WINDOWS
    captureDefaultProbeWaterCopy(shader,color,depth,checkpoint);
#else
    (void)shader; (void)color; (void)depth; (void)checkpoint;
#endif
}

void LLPipeline::renderDeferredLighting()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LL_PROFILE_GPU_ZONE("renderDeferredLighting");
    if (!sCull)
    {
        return;
    }

    llassert(!sRenderingHUDs);

    F32 light_scale = 1.f;

    if (gCubeSnapshot && !mHeroProbeManager.isRenderingPlanarMirror())
    { //darken local lights when probe ambiance is above 1
        light_scale = mReflectionMapManager.mLightScale;
    }

    LLRenderTarget *screen_target         = &mRT->screen;
    LLRenderTarget* deferred_light_target = &mRT->deferredLight;

    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("deferred");
        LLViewerCamera *camera = LLViewerCamera::getInstance();

        if (gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_HUD))
        {
            gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_HUD);
        }

        const bool is_main_world_d3d12_pass =
            !gCubeSnapshot && !sShadowRender && !sReflectionRender &&
            !sImpostorRender && !sRenderingHUDs &&
            (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD) &&
            !mHeroProbeManager.isRenderingPlanarMirror() && (mRT == &mMainRT);

        if (is_main_world_d3d12_pass)
        {
            U32 defW = 1920u;
            U32 defH = 1080u;
            resolveZeroGlSafeMainViewportExtent(mRT, false, defW, defH);
            (void)firedodoRecordNativeD3D12DeferredLightingAndPostPass(defW, defH);
            for (U32 i = 0; i < 16; ++i)
            {
                gGLLastModelView[i] = gGLModelView[i];
                gGLLastProjection[i] = gGLProjection[i];
            }
            return;
        }

        // Hardware DirectX Raytracing (DXR) & DLSS 3.5 Ray Reconstruction
        if (is_main_world_d3d12_pass &&
            (FiredodoRenderBridge::getInstance().isDXREnabled() || FiredodoRenderBridge::getInstance().isDLSSRREnabled()))
        {
            Firedodo3DGuidancePack pack;
            pack.mDepthBuffer = &mRT->screen;
            pack.mMotionVectors = &mRT->deferredVelocity;
            pack.mNormals = &mRT->deferredScreen;
            pack.mMaterialORM = &mRT->deferredScreen;
            pack.mCurrentViewProj = camera ? camera->getCurrentViewProjMatrix() : LLMatrix4();
            pack.mPreviousViewProj = camera ? camera->getPrevViewProjMatrix() : LLMatrix4();
            pack.mCameraPosition = camera ? camera->getOrigin() : LLVector3();
            pack.mCameraForward = camera ? camera->getAtAxis() : LLVector3(0.0f, 1.0f, 0.0f);

            if (FiredodoRenderBridge::getInstance().isDXREnabled())
            {
                FiredodoRenderBridge::getInstance().dispatchRayTracing(pack);
            }

            // DLSS 3.5 Ray Reconstruction (DLSS-RR) AI Denoising on RTX Tensor Cores
            if (FiredodoRenderBridge::getInstance().isDLSSRREnabled())
            {
                FiredodoRenderBridge::getInstance().evaluateDLSSRR(pack);
            }
        }
        // </FS:Firedodo>

        gGL.setColorMask(true, true);

        // draw a cube around every light
        LLVertexBuffer::unbind();

        LLGLEnable cull(GL_CULL_FACE);
        LLGLEnable blend(GL_BLEND);

        glm::mat4 mat = get_current_modelview();

        setupHWLights();  // to set mSun/MoonDir;

        glm::vec4 tc(mSunDir);
        tc = mat * tc;
        mTransformedSunDir.set(tc);

        glm::vec4 tc_moon(mMoonDir);
        tc_moon = mat * tc_moon;
        mTransformedMoonDir.set(tc_moon);

        auto& terrain_bridge=FiredodoRenderBridge::getInstance();
        const bool native_ao_main_view=!gCubeSnapshot && !mHeroProbeManager.isRenderingPlanarMirror();
        if(native_ao_main_view)
            terrain_bridge.beginNativeAmbientOcclusionCapture(LLFrameTimer::getFrameCount(),
                mRT->deferredScreen.getWidth(),mRT->deferredScreen.getHeight(),RenderDeferredSSAO,
                deferred_light_target->getInternalFormat(),screen_target->getInternalFormat());
        const bool terrain_light_map_ready=(RenderDeferredSSAO && !gCubeSnapshot) ||
            RenderShadowDetail>0 || mHeroProbeManager.isRenderingPlanarMirror();
        if (terrain_light_map_ready)
        {
            LL_PROFILE_GPU_ZONE("sun program");
            deferred_light_target->bindTarget();
            {  // paint shadow/SSAO light map (direct lighting lightmap)
                LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("renderDeferredLighting - sun shadow");

                if (mHeroProbeManager.isRenderingPlanarMirror())
                {
                    // In planar mirror pass, fill deferred_light_target with unshadowed full direct lighting
#if !LL_WINDOWS
                    glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
                    deferred_light_target->clear(GL_COLOR_BUFFER_BIT);
                    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
#else
                    deferred_light_target->clear(GL_COLOR_BUFFER_BIT);
#endif
                }
                else
                {
                    LLGLSLShader& sun_shader = gCubeSnapshot ? gDeferredSunProbeProgram : gDeferredSunProgram;
                    bindDeferredShader(sun_shader, deferred_light_target);
                    mScreenTriangleVB->setBuffer();
#if !LL_WINDOWS
                    glClearColor(1, 1, 1, 1);
                    deferred_light_target->clear(GL_COLOR_BUFFER_BIT);
                    glClearColor(0, 0, 0, 0);
#else
                    deferred_light_target->clear(GL_COLOR_BUFFER_BIT);
#endif

                    sun_shader.uniform2f(LLShaderMgr::DEFERRED_SCREEN_RES,
                                                  (GLfloat)deferred_light_target->getWidth(),
                                                  (GLfloat)deferred_light_target->getHeight());

                    {
                        LLGLDisable   blend(GL_BLEND);
                        LLGLDepthTest depth(GL_TRUE, GL_FALSE, GL_ALWAYS);
                        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
                        if(native_ao_main_view)
                            terrain_bridge.captureNativeDirectionalContactShadow(LLFrameTimer::getFrameCount(),
                                sun_shader.mProgramObject,deferred_light_target->getWidth(),
                                deferred_light_target->getHeight(),mRT->deferredScreen.getDepth());
                        if(native_ao_main_view)
                            terrain_bridge.captureNativeProjectorShadow(LLFrameTimer::getFrameCount(),
                                sun_shader.mProgramObject,deferred_light_target->getWidth(),
                                deferred_light_target->getHeight());
                        if(native_ao_main_view && RenderDeferredSSAO)
                            terrain_bridge.captureNativeAmbientOcclusion(LLFrameTimer::getFrameCount(),
                                sun_shader.mProgramObject,deferred_light_target->getWidth(),
                                deferred_light_target->getHeight());
                    }

                    unbindDeferredShader(sun_shader);
                }
            }
            deferred_light_target->flush();
        }

        if (RenderDeferredSSAO && !gCubeSnapshot)
        {
            // soften direct lighting lightmap
            LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("renderDeferredLighting - soften shadow");
            LL_PROFILE_GPU_ZONE("soften shadow");
            // blur lightmap
            screen_target->bindTarget();
#if !LL_WINDOWS
            glClearColor(1, 1, 1, 1);
            screen_target->clear(GL_COLOR_BUFFER_BIT);
            glClearColor(0, 0, 0, 0);
#else
            screen_target->clear(GL_COLOR_BUFFER_BIT);
#endif

            bindDeferredShader(gDeferredBlurLightProgram);

            LLVector3 go = RenderShadowGaussian;
            const U32 kern_length = 4;
            F32       blur_size = RenderShadowBlurSize;
            F32       dist_factor = RenderShadowBlurDistFactor;

            // sample symmetrically with the middle sample falling exactly on 0.0
            F32 x = 0.f;

            LLVector3 gauss[32];  // xweight, yweight, offset

            for (U32 i = 0; i < kern_length; i++)
            {
                gauss[i].mV[0] = llgaussian(x, go.mV[0]);
                gauss[i].mV[1] = llgaussian(x, go.mV[1]);
                gauss[i].mV[2] = x;
                x += 1.f;
            }

            gDeferredBlurLightProgram.uniform2f(sDelta, 1.f, 0.f);
            gDeferredBlurLightProgram.uniform1f(sDistFactor, dist_factor);
            gDeferredBlurLightProgram.uniform3fv(sKern, kern_length, gauss[0].mV);
            gDeferredBlurLightProgram.uniform1f(sKernScale, blur_size * (kern_length / 2.f - 0.5f));

            {
                LLGLDisable   blend(GL_BLEND);
                LLGLDepthTest depth(GL_TRUE, GL_FALSE, GL_ALWAYS);
                mScreenTriangleVB->setBuffer();
                mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
                if(native_ao_main_view)
                    terrain_bridge.captureNativeAmbientOcclusionBlur(LLFrameTimer::getFrameCount(),
                        gDeferredBlurLightProgram.mProgramObject,screen_target->getWidth(),
                        screen_target->getHeight(),0);
            }

            screen_target->flush();
            unbindDeferredShader(gDeferredBlurLightProgram);

            bindDeferredShader(gDeferredBlurLightProgram, screen_target);

            deferred_light_target->bindTarget();

            gDeferredBlurLightProgram.uniform2f(sDelta, 0.f, 1.f);

            {
                LLGLDisable   blend(GL_BLEND);
                LLGLDepthTest depth(GL_TRUE, GL_FALSE, GL_ALWAYS);
                mScreenTriangleVB->setBuffer();
                mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
                if(native_ao_main_view)
                    terrain_bridge.captureNativeAmbientOcclusionBlur(LLFrameTimer::getFrameCount(),
                        gDeferredBlurLightProgram.mProgramObject,deferred_light_target->getWidth(),
                        deferred_light_target->getHeight(),1);
            }
            deferred_light_target->flush();
            unbindDeferredShader(gDeferredBlurLightProgram);
        }

        // The coordinated aggregate creates the same-frame terrain lighting
        // owner and its local-light requests.  Flush it before querying those
        // requests so the current nearby-light set can be deep-captured below.
        if(!gCubeSnapshot) LLDrawPoolTerrain::flushNativeSkyTerrainDiagnostic();
        firedodo_native::TerrainPointLightSnapshot terrain_point_lights;
        const firedodo_native::TerrainPointLightSnapshot* terrain_point_lights_ptr=nullptr;
        firedodo_native::TerrainSpotLightSnapshot terrain_spot_lights;
        const firedodo_native::TerrainSpotLightSnapshot* terrain_spot_lights_ptr=nullptr;
        const bool terrain_point_pending=!gCubeSnapshot && terrain_bridge.nativeTerrainPointLightsPending();
        const bool terrain_spot_pending=!gCubeSnapshot && terrain_bridge.nativeTerrainSpotLightsPending();
        if(terrain_point_pending || terrain_spot_pending)
        {
            std::array<float,16> projection_gl{};
            const glm::mat4 projection=get_current_projection();
            std::memcpy(projection_gl.data(),glm::value_ptr(projection),sizeof(projection_gl));
            terrain_point_lights.inverseProjection=
                firedodo_native::terrainLightingInverseProjection(projection_gl);
            terrain_spot_lights.inverseProjection=terrain_point_lights.inverseProjection;

            const S32 terrain_light_limit=llclamp(
                gSavedSettings.getS32("RenderLocalLightCount"),0,
                static_cast<S32>(firedodo_native::TerrainPointLightSnapshot::maxLights));
            S32 visited=0;
            for(light_set_t::const_iterator iter=mNearbyLights.begin();
                iter!=mNearbyLights.end() && visited<terrain_light_limit;++iter,++visited)
            {
                LLDrawable* drawable=iter->drawable;
                LLVOVolume* volume=drawable?drawable->getVOVolume():nullptr;
                if(!volume || volume->isLightSpotlight() ||
                   (volume->isAttachment() && !sRenderAttachedLights)) continue;
                const F32 radius=volume->getLightRadius()*1.5f;
                const LLColor3 color=volume->getLightLinearColor()*light_scale;
                if(radius<=.001f || color.magVecSquared()<.001f) continue;
                const LLVector3 agent=drawable->getPositionAgent();
                const glm::vec3 eye=mul_mat4_vec3(mat,
                    glm::vec3(agent.mV[0],agent.mV[1],agent.mV[2]));
                firedodo_native::TerrainPointLight light;
                light.positionEye={{eye.x,eye.y,eye.z}};
                light.radius=radius;
                light.colorLinear={{color.mV[0],color.mV[1],color.mV[2]}};
                light.falloff=volume->getLightFalloff(DEFERRED_LIGHT_FALLOFF);
                terrain_point_lights.lights.push_back(light);
            }
            if(terrain_point_lights.valid()) terrain_point_lights_ptr=&terrain_point_lights;

            if(terrain_spot_pending)
            {
                const bool collect_all=
                    terrain_bridge.nativeTerrainSkyPresentationIncludesAlphaBlend();
                std::uint64_t projector_bytes=0;
                std::size_t projector_readbacks=0, reused_projectors=0;
                std::size_t asset_limit_rejections=0, byte_limit_rejections=0;
                std::vector<GLuint> rejected_projectors;
                if(collect_all)
                {
                    terrain_spot_lights.lights.reserve(
                        firedodo_native::TerrainSpotLightSnapshot::maxBatchLights);
                    terrain_spot_lights.bindings.reserve(
                        firedodo_native::TerrainSpotLightSnapshot::maxBatchLights);
                    terrain_spot_lights.projectors.reserve(
                        firedodo_native::TerrainSpotLightSnapshot::maxProjectors);
                    rejected_projectors.reserve(static_cast<std::size_t>(terrain_light_limit));
                }
                const auto classify_spot=[&](const auto& nearby)->int
                {
                    LLDrawable* drawable=nearby.drawable;
                    LLVOVolume* volume=drawable?drawable->getVOVolume():nullptr;
                    if(!volume || !volume->isLightSpotlight() ||
                       (volume->isAttachment() && !sRenderAttachedLights)) return -2;
                    if(RenderShadowDetail>1)
                        for(S32 shadow_index=0;shadow_index<2;++shadow_index)
                            if(mShadowSpotLight[shadow_index]==drawable)
                                return shadow_index==0?2:3;
                    return -1;
                };
                const auto admit_spot=[&](const auto& nearby,int projector_shadow_channel)->bool
                {
                    if(collect_all && terrain_spot_lights.lights.size()>=
                        firedodo_native::TerrainSpotLightSnapshot::maxBatchLights) return false;
                    LLDrawable* drawable=nearby.drawable;
                    LLVOVolume* volume=drawable?drawable->getVOVolume():nullptr;
                    if(!volume) return false;
                    const F32 projector_shadow_fade=projector_shadow_channel>=2?
                        1.f-mSpotLightFade[projector_shadow_channel-2]:-1.f;
                    const F32 radius=volume->getLightRadius()*1.5f;
                    const LLColor3 color=volume->getLightLinearColor()*light_scale;
                    const LLVector3 params=volume->getSpotLightParams();
                    const F32 fov=params.mV[0];
                    const LLVector3 scale=volume->getScale();
                    if(radius<=.001f || color.magVecSquared()<.001f ||
                       !std::isfinite(fov) || fov<=.001f || fov>=3.13f ||
                       scale.mV[VX]<=.001f || scale.mV[VY]<=.001f) return false;

                    const LLVector3 agent=drawable->getPositionAgent();
                    if(collect_all)
                    {
                        // Match GL's actual local-light admission before reading
                        // any projector pixels from an off-screen candidate.
                        LLVector4a center, extent;
                        center.load3(agent.mV); extent.splat(radius);
                        if(camera->AABBInFrustumNoFarClip(center,extent)==0) return false;
                    }
                    const glm::vec3 eye=mul_mat4_vec3(mat,
                        glm::vec3(agent.mV[0],agent.mV[1],agent.mV[2]));
                    const LLQuaternion rotation=volume->getRenderRotation();
                    LLVector3 at_axis(0.f,0.f,-scale.mV[VZ]*.5f);
                    at_axis*=rotation;
                    const LLVector3 near_plane=agent+at_axis;
                    at_axis.normVec();
                    const F32 distance=(scale.mV[VY]*.5f)/tanf(fov*.5f);
                    const F32 near_clip=distance;
                    const F32 far_clip=radius+distance-scale.mV[VZ];
                    if(!std::isfinite(distance) || near_clip<=.001f || far_clip<=near_clip) return false;
                    const LLVector3 origin=near_plane-at_axis*distance;
                    const LLMatrix4 light_matrix(rotation,LLVector4(origin,1.f));
                    const glm::mat4 light_to_agent(glm::make_mat4(
                        reinterpret_cast<const F32*>(light_matrix.mMatrix)));
                    const glm::mat4 light_to_eye=mat*light_to_agent;
                    glm::mat4 eye_to_light=glm::inverse(light_to_eye);
                    const glm::mat4 bias(.5f,0.f,0.f,0.f,
                        0.f,.5f,0.f,0.f, 0.f,0.f,.5f,0.f, .5f,.5f,.5f,1.f);
                    eye_to_light=bias*glm::perspective(fov,
                        scale.mV[VX]/scale.mV[VY],near_clip,far_clip)*eye_to_light;
                    glm::vec3 p1=mul_mat4_vec3(light_to_eye,glm::vec3(0,0,-(near_clip+.01f)));
                    glm::vec3 p2=mul_mat4_vec3(light_to_eye,glm::vec3(0,0,-(near_clip+1.f)));
                    const glm::vec3 projector_normal=glm::normalize(p2-p1);
                    firedodo_native::TerrainSpotLight light;
                    light.positionEye={{eye.x,eye.y,eye.z}};
                    light.radius=radius;
                    light.colorLinear={{color.mV[0],color.mV[1],color.mV[2]}};
                    light.falloff=volume->getLightFalloff(DEFERRED_LIGHT_FALLOFF);
                    // GLM column-major bytes are the row-major transpose needed
                    // by HLSL's mul(row, matrix) convention.
                    std::memcpy(light.projection.data(),glm::value_ptr(eye_to_light),
                        sizeof(light.projection));
                    light.projectorNormalEye={{projector_normal.x,projector_normal.y,
                        projector_normal.z}};
                    const auto projector_origin=mul_mat4_vec3(light_to_eye,glm::vec3(0,0,0));
                    light.projectorOriginEye={{projector_origin.x,projector_origin.y,projector_origin.z}};
                    light.ambiance=params.mV[2];
                    // Validate every scalar, transform and shadow fade before
                    // asset readback. The admitted texture sets the final LOD.
                    light.projectorParameters={{params.mV[1],far_clip-near_clip,0.f,
                        projector_shadow_fade}};
                    if(!light.valid()) return false;

                    LLViewerTexture* projector=volume->getLightTexture();
                    if(!projector || !projector->getTexName()) return false;
                    const GLuint projector_name=projector->getTexName();
                    std::size_t projector_asset=terrain_spot_lights.projectors.size();
                    if(collect_all)
                    {
                        for(std::size_t i=0;i<terrain_spot_lights.projectors.size();++i)
                            if(terrain_spot_lights.projectors[i].resource==projector_name)
                            {
                                projector_asset=i;
                                break;
                            }
                        if(projector_asset==terrain_spot_lights.projectors.size())
                        {
                            if(std::find(rejected_projectors.begin(),rejected_projectors.end(),
                                projector_name)!=rejected_projectors.end()) return false;
                            if(projector_asset>=firedodo_native::TerrainSpotLightSnapshot::maxProjectors)
                            {
                                ++asset_limit_rejections;
                                return false;
                            }
                            if(projector_bytes>=firedodo_native::TerrainSpotLightSnapshot::maxProjectorBytes)
                            {
                                ++byte_limit_rejections;
                                return false;
                            }
                        }
                    }
                    const bool new_projector=!collect_all ||
                        projector_asset==terrain_spot_lights.projectors.size();
                    firedodo_native::SkyTextureSnapshot projector_snapshot;
                    std::uint64_t captured_bytes=0;
                    if(new_projector)
                    {
#if !LL_WINDOWS
                        struct ProjectorTextureApi
                        {
                            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                        } projector_api;
                        std::string projector_diagnostic;
                        firedodo_native::SkyTextureCheck projector_check;
                        ++projector_readbacks;
                        try
                        {
                            projector_check=firedodo_native::captureSkyTexture2D(projector_api,
                                projector_name,0,gGLManager.mHasAnisotropic,
                                firedodo_native::SkyTextureRole::Environment,
                                projector_name,projector_snapshot,&projector_diagnostic,nullptr,
                                collect_all?
                                    firedodo_native::TerrainSpotLightSnapshot::maxProjectorBytes-projector_bytes:
                                    firedodo_native::SkyTextureSnapshot::maxBytes);
                        }
                        catch(const std::exception&)
                        {
                            projector_check=firedodo_native::SkyTextureCheck::Limit;
                        }
                        if(projector_check!=firedodo_native::SkyTextureCheck::Ready)
                        {
                            if(collect_all) rejected_projectors.push_back(projector_name);
                            if(projector_check==firedodo_native::SkyTextureCheck::Limit)
                                ++byte_limit_rejections;
                            LL_WARNS("Firedodo") << "NativeTerrainSpotLightsCapture rejected texture="
                                << projector_name << " " << projector_diagnostic << LL_ENDL;
                            return false;
                        }
                        for(const auto& mip:projector_snapshot.mips)
                            captured_bytes+=mip.bytes.size();
#else
                        if(collect_all) rejected_projectors.push_back(projector_name);
                        ++byte_limit_rejections;
                        return false;
#endif
                    }
                    const auto& projector_source=new_projector?projector_snapshot:
                        terrain_spot_lights.projectors[projector_asset];
                    light.projectorParameters[2]=logf(
                        static_cast<F32>(projector_source.mips.front().width))/logf(2.f);
                    if(!light.valid()) return false;
                    if(collect_all)
                    {
                        if(new_projector)
                        {
                            terrain_spot_lights.projectors.push_back(std::move(projector_snapshot));
                            projector_bytes+=captured_bytes;
                        }
                        else ++reused_projectors;
                        firedodo_native::TerrainSpotLightBinding binding;
                        binding.projectorAsset=static_cast<std::uint32_t>(projector_asset);
                        binding.shadowChannel=projector_shadow_channel;
                        terrain_spot_lights.lights.push_back(light);
                        terrain_spot_lights.bindings.push_back(binding);
                        return true;
                    }
                    firedodo_native::TerrainSpotLightSnapshot candidate;
                    candidate.inverseProjection=terrain_spot_lights.inverseProjection;
                    candidate.lights.push_back(light);
                    candidate.projector=std::move(projector_snapshot);
                    candidate.shadowChannel=projector_shadow_channel;
                    if(!candidate.valid()) return false;
                    terrain_spot_lights=std::move(candidate);
                    return true;
                };
                if(collect_all)
                {
                    const auto collection=firedodo_native::collectNativeSpotLights(
                        mNearbyLights.begin(),mNearbyLights.end(),
                        static_cast<std::size_t>(terrain_light_limit),classify_spot,admit_spot);
                    const bool ready=terrain_spot_lights.valid();
                    if(ready) terrain_spot_lights_ptr=&terrain_spot_lights;
                    LL_INFOS("Firedodo") << "NativeTerrainSpotLightsCapture frame="
                        << LLFrameTimer::getFrameCount() << " aggregate=1"
                        << " nearbyLimit=" << terrain_light_limit
                        << " visitedPrefix=" << collection.visitedPrefix
                        << " attemptedShadowed=" << collection.attemptedShadowed
                        << " attemptedOrdinary=" << collection.attemptedOrdinary
                        << " rejected=" << collection.rejected
                        << " admitted=" << collection.admitted
                        << " admittedShadowed=" << collection.admittedShadowed
                        << " admittedOrdinary=" << collection.admittedOrdinary
                        << " projectorAssets=" << terrain_spot_lights.projectors.size()
                        << " projectorBytes=" << projector_bytes
                        << " projectorReadbacks=" << projector_readbacks
                        << " reusedProjectors=" << reused_projectors
                        << " assetLimitRejections=" << asset_limit_rejections
                        << " byteLimitRejections=" << byte_limit_rejections
                        << " shadowSlots=" << terrain_spot_lights.usesShadowSlot(0)
                        << ',' << terrain_spot_lights.usesShadowSlot(1)
                        << " reason=" << (ready?"ready-owned-projector-batch":
                            "no-valid-owned-projector-batch-in-prefix") << LL_ENDL;
                }
                else
                {
                    // Standalone slices retain their original one-light order
                    // and packet boundary; only the full scene collects a batch.
                    const auto selection=firedodo_native::selectNativeSpotLight(
                        mNearbyLights.begin(),mNearbyLights.end(),
                        static_cast<std::size_t>(terrain_light_limit),false,
                        classify_spot,admit_spot);
                    if(selection.selected) terrain_spot_lights_ptr=&terrain_spot_lights;
                    LL_INFOS("Firedodo") << "NativeTerrainSpotLightsCapture frame="
                        << LLFrameTimer::getFrameCount() << " aggregate=0 preferShadowed=0"
                        << " nearbyLimit=" << terrain_light_limit
                        << " visitedPrefix=" << selection.visitedPrefix
                        << " attemptedShadowed=" << selection.attemptedShadowed
                        << " attemptedOrdinary=" << selection.attemptedOrdinary
                        << " rejected=" << selection.rejected
                        << " selected=" << selection.selected << " selectedOrdinal="
                        << (selection.selected?static_cast<S64>(selection.selectedOrdinal):S64(-1))
                        << " shadowChannel=" << selection.channel
                        << " shadowFade=" << (selection.selected?
                            terrain_spot_lights.lights.front().projectorParameters[3]:-1.f)
                        << " reason=" << (selection.selected?
                            (selection.channel>=2?"ready-shadowed":"ready-unshadowed"):
                            "no-valid-owned-spotlight-in-prefix") << LL_ENDL;
                }
            }
        }
        if(!gCubeSnapshot) terrain_bridge.runNativeTerrainTreeSceneDiagnostic();
        // Combined water lighting needs the actual current main-view soften
        // waterPlane/inv_proj, installed below after camera transforms. Keep
        // standalone diagnostics at their existing boundary.
        const bool defer_native_water_lighting=terrain_bridge.nativeTerrainSkyPresentationIncludesAlphaBlend();
        if(!gCubeSnapshot && !defer_native_water_lighting)
            terrain_bridge.runNativeTerrainLightMapDiagnostic(
                terrain_light_map_ready?deferred_light_target:nullptr,terrain_point_lights_ptr,
                terrain_spot_lights_ptr);

        screen_target->bindTarget();
        // clear color buffer here - zeroing alpha (glow) is important or it will accumulate against sky
#if !LL_WINDOWS
        glClearColor(0, 0, 0, 0);
#endif
        screen_target->clear(GL_COLOR_BUFFER_BIT);

        if (RenderDeferredAtmospheric)
        {  // apply sunlight contribution
            LLGLSLShader &soften_shader = gDeferredSoftenProgram;

            LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("renderDeferredLighting - atmospherics");
            LL_PROFILE_GPU_ZONE("atmospherics");
            bindDeferredShader(soften_shader);

            static LLCachedControl<F32> ssao_scale(gSavedSettings, "RenderSSAOIrradianceScale", 0.5f);
            static LLCachedControl<F32> ssao_max(gSavedSettings, "RenderSSAOIrradianceMax", 0.25f);
            static LLStaticHashedString ssao_scale_str("ssao_irradiance_scale");
            static LLStaticHashedString ssao_max_str("ssao_irradiance_max");

            soften_shader.uniform1f(ssao_scale_str, ssao_scale);
            soften_shader.uniform1f(ssao_max_str, ssao_max);

            LLEnvironment &environment = LLEnvironment::instance();

            soften_shader.uniform1i(LLShaderMgr::SUN_UP_FACTOR, environment.getIsSunUp() ? 1 : 0);
            soften_shader.uniform3fv(LLShaderMgr::LIGHTNORM, 1, environment.getClampedLightNorm().mV);

            // <FS:Firedodo> Update real-time eye-space water plane and matrices for current camera frame
            F32 water_height = environment.getWaterHeight();
            if (LLViewerCamera::getInstance()->cameraUnderWater())
            {
                LLViewerRegion* region = LLWorld::getInstance()->getRegionFromPosAgent(LLViewerCamera::getInstance()->getOrigin());
                if (region)
                {
                    water_height = region->getWaterHeight();
                }
            }
            glm::mat4 inv_mdv = glm::inverse(mat);
            glm::mat4 invtrans = glm::transpose(inv_mdv);
            invtrans[0][3] = invtrans[1][3] = invtrans[2][3] = 0.f;

            glm::vec3 enorm = glm::normalize(mul_mat4_vec3(invtrans, glm::vec3(0.f, 0.f, 1.f)));
            glm::vec3 ep = mul_mat4_vec3(mat, glm::vec3(0.f, 0.f, water_height));
            LLVector4 currentWaterPlane(enorm.x, enorm.y, enorm.z, -glm::dot(ep, enorm));
            LLDrawPoolAlpha::sWaterPlane = currentWaterPlane;

            soften_shader.uniform4fv(LLShaderMgr::WATER_WATERPLANE, 1, currentWaterPlane.mV);

            static LLStaticHashedString sInvModelview("inv_modelview");
            soften_shader.uniformMatrix4fv(sInvModelview, 1, GL_FALSE, glm::value_ptr(inv_mdv));

            static LLStaticHashedString sCameraUnderwater("camera_underwater");
            soften_shader.uniform1i(sCameraUnderwater, LLViewerCamera::getInstance()->cameraUnderWater() ? 1 : 0);
            // </FS:Firedodo>

            static LLStaticHashedString sVolumetricRays("volumetric_rays");
            static LLStaticHashedString sVolumetricDensity("volumetric_density");
            soften_shader.uniform1i(sVolumetricRays, RenderVolumetricRays ? 1 : 0);

            LLSettingsSky::ptr_t current_sky = environment.getCurrentSky();
            F32 current_haze_mod = 1.0f;
            if (current_sky)
            {
                F32 haze = current_sky->getHazeDensity() * current_sky->getDensityMultiplier();
                current_haze_mod = llclamp(0.45f + 0.55f * haze, 0.20f, 2.5f);
            }
            else
            {
                current_haze_mod = llclamp(0.5f + 0.5f * gSky.getFogRatio(), 0.20f, 2.5f);
            }
            soften_shader.uniform1f(sVolumetricDensity, RenderVolumetricDensity * current_haze_mod);

            static LLStaticHashedString sUseSSGI("use_ssgi");
            static LLStaticHashedString sSSGIIntensity("ssgi_intensity");
            static LLStaticHashedString sSSGIRadius("ssgi_radius");
            static LLStaticHashedString sSSGIEmissiveBounce("ssgi_emissive_bounce");
            soften_shader.uniform1i(sUseSSGI, RenderUseSSGI ? 1 : 0);
            soften_shader.uniform1f(sSSGIIntensity, RenderSSGIBounceIntensity);
            soften_shader.uniform1f(sSSGIRadius, RenderSSGIRadius);
            soften_shader.uniform1f(sSSGIEmissiveBounce, RenderSSGIEmissiveBounce);

            static LLStaticHashedString sUseSSS("use_sss");
            static LLStaticHashedString sSSSSkinIntensity("sss_skin_intensity");
            static LLStaticHashedString sSSSFoliageIntensity("sss_foliage_intensity");
            soften_shader.uniform1i(sUseSSS, RenderUseSSS ? 1 : 0);
            soften_shader.uniform1f(sSSSSkinIntensity, RenderSSSSkinIntensity);
            soften_shader.uniform1f(sSSSFoliageIntensity, RenderSSSFoliageIntensity);

            static LLStaticHashedString sSpecularOcclusion("use_specular_occlusion");
            soften_shader.uniform1i(sSpecularOcclusion, RenderSpecularOcclusion ? 1 : 0);

            static LLStaticHashedString sWaterCaustics("use_water_caustics");
            static LLStaticHashedString sWaterCausticsIntensity("water_caustics_intensity");
            static LLStaticHashedString sTime("time");
            soften_shader.uniform1i(sWaterCaustics, RenderWaterCaustics ? 1 : 0);
            soften_shader.uniform1f(sWaterCausticsIntensity, RenderWaterCausticsIntensity);
            soften_shader.uniform1f(sTime, (F32)gFrameTimeSeconds);

            // <FS:Firedodo> Dynamic Cloud Shadows
            static LLStaticHashedString sUseCloudShadows("use_cloud_shadows");
            static LLStaticHashedString sCloudShadowStrength("cloud_shadow_strength");
            static LLStaticHashedString sCloudScale("cloud_scale");
            static LLStaticHashedString sCloudScroll("cloud_scroll");
            static LLStaticHashedString sCloudDensity("cloud_density");

            soften_shader.uniform1i(sUseCloudShadows, RenderCloudShadows ? 1 : 0);
            if (RenderCloudShadows && current_sky)
            {
                F32 raw_shadow = current_sky->getCloudShadow();
                soften_shader.uniform1f(sCloudShadowStrength, raw_shadow * RenderCloudShadowStrength);
                soften_shader.uniform1f(sCloudScale, current_sky->getCloudScale());
                LLVector2 scroll = current_sky->getCloudScrollRate();
                LLVector2 accumulated_scroll = scroll * (F32)gFrameTimeSeconds * 0.025f;
                soften_shader.uniform2fv(sCloudScroll, 1, accumulated_scroll.mV);
                LLColor3 pos_density = current_sky->getCloudPosDensity1();
                LLVector3 density(pos_density.mV[0], pos_density.mV[1], pos_density.mV[2]);
                soften_shader.uniform3fv(sCloudDensity, 1, density.mV);
            }
            else
            {
                soften_shader.uniform1f(sCloudShadowStrength, 0.0f);
                soften_shader.uniform1f(sCloudScale, 1.0f);
                LLVector2 zero_scroll(0.f, 0.f);
                soften_shader.uniform2fv(sCloudScroll, 1, zero_scroll.mV);
                LLVector3 default_density(1.f, 1.f, 1.f);
                soften_shader.uniform3fv(sCloudDensity, 1, default_density.mV);
            }
            // </FS:Firedodo>

            {
                LLGLDepthTest depth(GL_FALSE);
                LLGLDisable   blend(GL_BLEND);

                // full screen blit
                mScreenTriangleVB->setBuffer();
                mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
            }

#if !LL_WINDOWS
            if(defaultProbeSourceView())
                captureDefaultProbeSoften(soften_shader,*screen_target,mRT->deferredScreen);
                captureLocalPbrProbeSoften(soften_shader,*screen_target);
#endif
            if(!gCubeSnapshot && !mHeroProbeManager.isRenderingPlanarMirror())
            {
                terrain_bridge.captureNativeDeferredSkyColorPolicy(LLFrameTimer::getFrameCount(),
                    soften_shader.mProgramObject,screen_target->getWidth(),screen_target->getHeight());
            }
            unbindDeferredShader(gDeferredSoftenProgram);
        }

        if(!gCubeSnapshot && defer_native_water_lighting)
            terrain_bridge.runNativeTerrainLightMapDiagnostic(
                terrain_light_map_ready?deferred_light_target:nullptr,terrain_point_lights_ptr,
                terrain_spot_lights_ptr);

        static LLCachedControl<S32> local_light_count(gSavedSettings, "RenderLocalLightCount", 256);
        static LLCachedControl<S32> probe_level(gSavedSettings, "RenderReflectionProbeLevel", 0);

#if !LL_WINDOWS
        firedodo_probe_default_post_capture::observeLocalLights();
#endif
        if (local_light_count > 0 && (!gCubeSnapshot || probe_level > 0 || mHeroProbeManager.isRenderingPlanarMirror()))
        {
            gGL.setSceneBlendType(LLRender::BT_ADD);
            std::list<LLVector4>        fullscreen_lights;
            LLDrawable::drawable_list_t spot_lights;
            LLDrawable::drawable_list_t fullscreen_spot_lights;
            LLSettingsSky::ptr_t        psky        = LLEnvironment::instance().getCurrentSky();

            if (!gCubeSnapshot)
            {
                for (U32 i = 0; i < 2; i++)
                {
                    mTargetShadowSpotLight[i] = NULL;
                }
            }

            std::list<LLVector4> light_colors;

            LLVertexBuffer::unbind();

            {
                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("renderDeferredLighting - local lights");
                LL_PROFILE_GPU_ZONE("local lights");
                bindDeferredShader(gDeferredLightProgram);

                if (mCubeVB.isNull())
                {
                    mCubeVB = ll_create_cube_vb(LLVertexBuffer::MAP_VERTEX);
                }

                mCubeVB->setBuffer();

                LLGLDepthTest depth(GL_TRUE, GL_FALSE);
                // mNearbyLights already includes distance calculation and excludes muted avatars.
                // It is calculated from mLights
                // mNearbyLights also provides fade value to gracefully fade-out out of range lights
                S32 count = 0;
                for (light_set_t::iterator iter = mNearbyLights.begin(); iter != mNearbyLights.end(); ++iter)
                {
                    count++;
                    if (count > local_light_count)
                    { //stop collecting lights once we hit the limit
                        break;
                    }

                    LLDrawable * drawablep = iter->drawable;
                    LLVOVolume * volume = drawablep->getVOVolume();
                    if (!volume)
                    {
                        continue;
                    }

                    if (volume->isAttachment())
                    {
                        if (!sRenderAttachedLights)
                        {
                            continue;
                        }
                    }

                    LLVector4a center;
                    center.load3(drawablep->getPositionAgent().mV);
                    const F32 *c = center.getF32ptr();
                    F32        s = volume->getLightRadius() * 1.5f;

                    // <FS:Beq> relocated above colour calc for early exit on small lights
                    if (s <= 0.001f)
                    {
                        continue;
                    }
                    // </FS:Beq>
                    // send light color to shader in linear space
                    LLColor3 col = volume->getLightLinearColor() * light_scale;

                    if (col.magVecSquared() < 0.001f)
                    {
                        continue;
                    }
                    // <FS:Beq> relocated above colour calc for early exit on small lights
                    // if (s <= 0.001f)
                    // {
                    //     continue;
                    // }
                    // </FS:Beq>
                    LLVector4a sa;
                    sa.splat(s);
                    if (camera->AABBInFrustumNoFarClip(center, sa) == 0)
                    {
                        continue;
                    }

                    sVisibleLightCount++;

                    if (camera->getOrigin().mV[0] > c[0] + s + 0.2f || camera->getOrigin().mV[0] < c[0] - s - 0.2f ||
                        camera->getOrigin().mV[1] > c[1] + s + 0.2f || camera->getOrigin().mV[1] < c[1] - s - 0.2f ||
                        camera->getOrigin().mV[2] > c[2] + s + 0.2f || camera->getOrigin().mV[2] < c[2] - s - 0.2f)
                    {  // draw box if camera is outside box
                        if (volume->isLightSpotlight())
                        {
                            drawablep->getVOVolume()->updateSpotLightPriority();
                            spot_lights.push_back(drawablep);
                            continue;
                        }

                        gDeferredLightProgram.uniform3fv(LLShaderMgr::LIGHT_CENTER, 1, c);
                        gDeferredLightProgram.uniform1f(LLShaderMgr::LIGHT_SIZE, s);
                        gDeferredLightProgram.uniform3fv(LLShaderMgr::DIFFUSE_COLOR, 1, col.mV);
                        gDeferredLightProgram.uniform1f(LLShaderMgr::LIGHT_FALLOFF, volume->getLightFalloff(DEFERRED_LIGHT_FALLOFF));
                        gDeferredLightProgram.uniform1i(LLShaderMgr::CLASSIC_MODE, (psky->canAutoAdjust()) ? 1 : 0);

                        gGL.syncMatrices();

                        mCubeVB->drawRange(LLRender::TRIANGLE_FAN, 0, 7, 8, get_box_fan_indices(camera, center));
#if !LL_WINDOWS
                        firedodo_probe_default_post_capture::localLightBoxDraw(false,gDeferredLightProgram,*mCubeVB);
#endif
                    }
                    else
                    {
                        if (volume->isLightSpotlight())
                        {
                            drawablep->getVOVolume()->updateSpotLightPriority();
                            fullscreen_spot_lights.push_back(drawablep);
                            continue;
                        }

                        glm::vec3 tc(center);
                        tc = mul_mat4_vec3(mat, tc);

                        fullscreen_lights.push_back(LLVector4(tc.x, tc.y, tc.z, s));
                        light_colors.push_back(LLVector4(col.mV[0], col.mV[1], col.mV[2], volume->getLightFalloff(DEFERRED_LIGHT_FALLOFF)));
                    }
                }

                // Bookmark comment to allow searching for mSpecialRenderMode == 3 (avatar edit mode),
                // prev site of appended deferred character light, removed by SL-13522 09/20

                unbindDeferredShader(gDeferredLightProgram);
            }

            if (!spot_lights.empty())
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("renderDeferredLighting - projectors");
                LL_PROFILE_GPU_ZONE("projectors");
                LLGLDepthTest depth(GL_TRUE, GL_FALSE);
                bindDeferredShader(gDeferredSpotLightProgram);

                mCubeVB->setBuffer();

                gDeferredSpotLightProgram.enableTexture(LLShaderMgr::DEFERRED_PROJECTION);

                for (LLDrawable::drawable_list_t::iterator iter = spot_lights.begin(); iter != spot_lights.end(); ++iter)
                {
                    LLDrawable *drawablep = *iter;

                    LLVOVolume *volume = drawablep->getVOVolume();

                    LLVector4a center;
                    center.load3(drawablep->getPositionAgent().mV);
                    const F32* c = center.getF32ptr();
                    F32        s = volume->getLightRadius() * 1.5f;

                    sVisibleLightCount++;

                    setupSpotLight(gDeferredSpotLightProgram, drawablep);

                    // send light color to shader in linear space
                    LLColor3 col = volume->getLightLinearColor() * light_scale;

                    gDeferredSpotLightProgram.uniform3fv(LLShaderMgr::LIGHT_CENTER, 1, c);
                    gDeferredSpotLightProgram.uniform1f(LLShaderMgr::LIGHT_SIZE, s);
                    gDeferredSpotLightProgram.uniform3fv(LLShaderMgr::DIFFUSE_COLOR, 1, col.mV);
                    gDeferredSpotLightProgram.uniform1f(LLShaderMgr::LIGHT_FALLOFF, volume->getLightFalloff(DEFERRED_LIGHT_FALLOFF));
                    gDeferredSpotLightProgram.uniform1i(LLShaderMgr::CLASSIC_MODE, (psky->canAutoAdjust()) ? 1 : 0);

                    gGL.syncMatrices();

                    mCubeVB->drawRange(LLRender::TRIANGLE_FAN, 0, 7, 8, get_box_fan_indices(camera, center));
#if !LL_WINDOWS
                    firedodo_probe_default_post_capture::localLightBoxDraw(true,gDeferredSpotLightProgram,*mCubeVB);
#endif
                }
                gDeferredSpotLightProgram.disableTexture(LLShaderMgr::DEFERRED_PROJECTION);
                unbindDeferredShader(gDeferredSpotLightProgram);
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("renderDeferredLighting - fullscreen lights");
                LLGLDepthTest depth(GL_FALSE);
                LL_PROFILE_GPU_ZONE("fullscreen lights");

                U32 count = 0;

                const U32 max_count = LL_DEFERRED_MULTI_LIGHT_COUNT;
                LLVector4 light[max_count];
                LLVector4 col[max_count];

                F32 far_z = 0.f;

                while (!fullscreen_lights.empty())
                {
                    light[count] = fullscreen_lights.front();
                    fullscreen_lights.pop_front();
                    col[count] = light_colors.front();
                    light_colors.pop_front();

                    far_z = llmin(light[count].mV[2] - light[count].mV[3], far_z);
                    count++;
                    if (count == max_count || fullscreen_lights.empty())
                    {
                        U32 idx = count - 1;
                        bindDeferredShader(gDeferredMultiLightProgram[idx]);
                        gDeferredMultiLightProgram[idx].uniform1i(LLShaderMgr::MULTI_LIGHT_COUNT, count);
                        gDeferredMultiLightProgram[idx].uniform4fv(LLShaderMgr::MULTI_LIGHT, count, (GLfloat*)light);
                        gDeferredMultiLightProgram[idx].uniform4fv(LLShaderMgr::MULTI_LIGHT_COL, count, (GLfloat*)col);
                        gDeferredMultiLightProgram[idx].uniform1f(LLShaderMgr::MULTI_LIGHT_FAR_Z, far_z);
                        gDeferredMultiLightProgram[idx].uniform1i(LLShaderMgr::CLASSIC_MODE, (psky->canAutoAdjust()) ? 1 : 0);
                        far_z = 0.f;
                        count = 0;
                        mScreenTriangleVB->setBuffer();
                        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
#if !LL_WINDOWS
                        firedodo_probe_default_post_capture::localLightDraw("fullscreen-point-batch");
#endif
                        unbindDeferredShader(gDeferredMultiLightProgram[idx]);
                    }
                }

                bindDeferredShader(gDeferredMultiSpotLightProgram);

                gDeferredMultiSpotLightProgram.enableTexture(LLShaderMgr::DEFERRED_PROJECTION);

                mScreenTriangleVB->setBuffer();

                for (LLDrawable::drawable_list_t::iterator iter = fullscreen_spot_lights.begin(); iter != fullscreen_spot_lights.end(); ++iter)
                {
                    LLDrawable* drawablep = *iter;
                    LLVOVolume* volume = drawablep->getVOVolume();
                    LLVector3   center = drawablep->getPositionAgent();
                    F32         light_size_final = volume->getLightRadius() * 1.5f;
                    F32         light_falloff_final = volume->getLightFalloff(DEFERRED_LIGHT_FALLOFF);

                    sVisibleLightCount++;

                    glm::vec3 tc(center);
                    tc = mul_mat4_vec3(mat, tc);

                    setupSpotLight(gDeferredMultiSpotLightProgram, drawablep);

                    // send light color to shader in linear space
                    LLColor3 col = volume->getLightLinearColor() * light_scale;

                    gDeferredMultiSpotLightProgram.uniform3fv(LLShaderMgr::LIGHT_CENTER, 1, glm::value_ptr(tc));
                    gDeferredMultiSpotLightProgram.uniform1f(LLShaderMgr::LIGHT_SIZE, light_size_final);
                    gDeferredMultiSpotLightProgram.uniform3fv(LLShaderMgr::DIFFUSE_COLOR, 1, col.mV);
                    gDeferredMultiSpotLightProgram.uniform1f(LLShaderMgr::LIGHT_FALLOFF, light_falloff_final);
                    gDeferredMultiSpotLightProgram.uniform1i(LLShaderMgr::CLASSIC_MODE, (psky->canAutoAdjust()) ? 1 : 0);

                    mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
#if !LL_WINDOWS
                    firedodo_probe_default_post_capture::localLightDraw("fullscreen-spot");
#endif
                }

                gDeferredMultiSpotLightProgram.disableTexture(LLShaderMgr::DEFERRED_PROJECTION);
                unbindDeferredShader(gDeferredMultiSpotLightProgram);
            }
            }
        }

        gGL.setColorMask(true, true);
    }

    {  // render non-deferred geometry (alpha, fullbright, glow)
        LLGLDisable blend(GL_BLEND);

        pushRenderTypeMask();
        andRenderTypeMask(LLPipeline::RENDER_TYPE_ALPHA,
                          LLPipeline::RENDER_TYPE_ALPHA_PRE_WATER,
                          LLPipeline::RENDER_TYPE_ALPHA_POST_WATER,
                          LLPipeline::RENDER_TYPE_FULLBRIGHT,
                          LLPipeline::RENDER_TYPE_VOLUME,
                          LLPipeline::RENDER_TYPE_GLOW,
                          LLPipeline::RENDER_TYPE_BUMP,
                          LLPipeline::RENDER_TYPE_GLTF_PBR,
                          LLPipeline::RENDER_TYPE_PASS_SIMPLE,
                          LLPipeline::RENDER_TYPE_PASS_ALPHA,
                          LLPipeline::RENDER_TYPE_PASS_ALPHA_MASK,
                          LLPipeline::RENDER_TYPE_PASS_BUMP,
                          LLPipeline::RENDER_TYPE_PASS_POST_BUMP,
                          LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT,
                          LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_ALPHA_MASK,
                          LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_SHINY,
                          LLPipeline::RENDER_TYPE_PASS_GLOW,
                          LLPipeline::RENDER_TYPE_PASS_GLTF_GLOW,
                          LLPipeline::RENDER_TYPE_PASS_GRASS,
                          LLPipeline::RENDER_TYPE_PASS_SHINY,
                          LLPipeline::RENDER_TYPE_PASS_INVISIBLE,
                          LLPipeline::RENDER_TYPE_PASS_INVISI_SHINY,
                          LLPipeline::RENDER_TYPE_AVATAR,
                          LLPipeline::RENDER_TYPE_CONTROL_AV,
                          LLPipeline::RENDER_TYPE_ALPHA_MASK,
                          LLPipeline::RENDER_TYPE_FULLBRIGHT_ALPHA_MASK,
                          LLPipeline::RENDER_TYPE_TERRAIN,
                          LLPipeline::RENDER_TYPE_WATER,
                          LLPipeline::RENDER_TYPE_WATEREXCLUSION,
                          END_RENDER_TYPES);

        renderGeomPostDeferred(*LLViewerCamera::getInstance());
        popRenderTypeMask();
    }

    screen_target->flush();

    if (!gCubeSnapshot)
    {
        // this is the end of the 3D scene render, grab a copy of the modelview and projection
        // matrix for use in off-by-one-frame effects in the next frame
        for (U32 i = 0; i < 16; i++)
        {
            gGLLastModelView[i] = gGLModelView[i];
            gGLLastProjection[i] = gGLProjection[i];
        }
    }
    gGL.setColorMask(true, true);
}

void LLPipeline::doAtmospherics()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;

    if (sImpostorRender)
    { // do not attempt atmospherics on impostors
        return;
    }

#if !LL_WINDOWS
    firedodo_probe_default_post_capture::beginAtmosphere(RenderDeferredAtmospheric);
#endif
    if (RenderDeferredAtmospheric)
    {
        {
            // copy depth buffer for use in haze shader (use water displacement map as temp storage)
            LLGLDepthTest depth(GL_TRUE, GL_TRUE, GL_ALWAYS);

            LLRenderTarget& src = gPipeline.mRT->screen;
            LLRenderTarget& depth_src = gPipeline.mRT->deferredScreen;
            LLRenderTarget& dst = gPipeline.mWaterDis;

            mRT->screen.flush();
            dst.bindTarget();
            gCopyDepthProgram.bind();

            S32 diff_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DIFFUSE_MAP);
            S32 depth_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DEFERRED_DEPTH);

            gGL.getTexUnit(diff_map)->bind(&src);
            gGL.getTexUnit(depth_map)->bind(&depth_src, true);

            gGL.setColorMask(false, false);
            gPipeline.mScreenTriangleVB->setBuffer();
            gPipeline.mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

#if !LL_WINDOWS
            firedodo_probe_default_post_capture::copy(true,gCopyDepthProgram,src,depth_src,dst);
#endif
            dst.flush();
            mRT->screen.bindTarget();
        }

        LLGLEnable blend(GL_BLEND);
        gGL.blendFunc(LLRender::BF_ONE, LLRender::BF_SOURCE_ALPHA, LLRender::BF_ZERO, LLRender::BF_SOURCE_ALPHA);
        gGL.setColorMask(true, true);

        // apply haze
        LLGLSLShader& haze_shader = gHazeProgram;

        LL_PROFILE_GPU_ZONE("haze");
        bindDeferredShader(haze_shader, nullptr, &mWaterDis);

        LLEnvironment& environment = LLEnvironment::instance();
        haze_shader.uniform1i(LLShaderMgr::SUN_UP_FACTOR, environment.getIsSunUp() ? 1 : 0);
        haze_shader.uniform3fv(LLShaderMgr::LIGHTNORM, 1, environment.getClampedLightNorm().mV);

        haze_shader.uniform4fv(LLShaderMgr::WATER_WATERPLANE, 1, LLDrawPoolAlpha::sWaterPlane.mV);

        LLGLDepthTest depth(GL_FALSE);

        // full screen blit
        mScreenTriangleVB->setBuffer();
        mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

#if !LL_WINDOWS
        firedodo_probe_default_post_capture::atmosphere(mWaterDis);
#endif
        unbindDeferredShader(haze_shader);

        gGL.setSceneBlendType(LLRender::BT_ALPHA);
    }
}

void LLPipeline::doWaterHaze()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
#if !LL_WINDOWS
    const bool nativeMainView=!gCubeSnapshot && !sRenderingHUDs && !sReflectionRender && !sShadowRender && !sImpostorRender;
    const bool nativeRequested=nativeMainView && FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesWater();
    firedodo_water_haze_capture::FrameScope nativeCapture(
        nativeRequested,
        static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount()),
        {mRT->screen.getWidth(),mRT->screen.getHeight()},reinterpret_cast<std::uintptr_t>(this),
        RenderDeferredAtmospheric,sUnderWaterRender?-1:1,
        nativeRequested?mWaterDis.getDepth():0,nativeRequested?mWaterExclusionMask.getTexture(0):0);
    firedodo_water_haze_capture::SourceFrameScope nativeSourceCapture(
        {mRT->screen.getWidth(),mRT->screen.getHeight()},reinterpret_cast<std::uintptr_t>(this),
        RenderDeferredAtmospheric,sUnderWaterRender?-1:1,mWaterDis.getDepth(),mWaterExclusionMask.getTexture(0),
        {mWaterExclusionMask.getWidth(),mWaterExclusionMask.getHeight()});
#endif
    if (sImpostorRender)
    { // do not attempt water haze on impostors
        return;
    }

    if (RenderDeferredAtmospheric)
    {
        // copy depth buffer for use in haze shader (use water displacement map as temp storage)
        {
            LLGLDepthTest depth(GL_TRUE, GL_TRUE, GL_ALWAYS);

            LLRenderTarget& src = gPipeline.mRT->screen;
            LLRenderTarget& depth_src = gPipeline.mRT->deferredScreen;
            LLRenderTarget& dst = gPipeline.mWaterDis;

            mRT->screen.flush();
            dst.bindTarget();
            gCopyDepthProgram.bind();

            S32 diff_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DIFFUSE_MAP);
            S32 depth_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DEFERRED_DEPTH);

            gGL.getTexUnit(diff_map)->bind(&src);
            gGL.getTexUnit(depth_map)->bind(&depth_src, true);

            gGL.setColorMask(false, false);
            gPipeline.mScreenTriangleVB->setBuffer();
            gPipeline.mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

#if !LL_WINDOWS
            firedodo_probe_default_post_capture::copy(false,gCopyDepthProgram,src,depth_src,dst);
#endif
            dst.flush();
            mRT->screen.bindTarget();
        }

        LLGLEnable blend(GL_BLEND);
        gGL.blendFunc(LLRender::BF_ONE, LLRender::BF_SOURCE_ALPHA, LLRender::BF_ZERO, LLRender::BF_SOURCE_ALPHA);

        gGL.setColorMask(true, true);

        // apply haze
        LLGLSLShader& haze_shader = gHazeWaterProgram;

        LL_PROFILE_GPU_ZONE("haze");
        bindDeferredShader(haze_shader, nullptr, &mWaterDis);

        haze_shader.uniform4fv(LLShaderMgr::WATER_WATERPLANE, 1, LLDrawPoolAlpha::sWaterPlane.mV);

        static LLStaticHashedString above_water_str("above_water");
        haze_shader.uniform1i(above_water_str, sUnderWaterRender ? -1 : 1);

        haze_shader.bindTexture(LLShaderMgr::WATER_EXCLUSIONTEX, &mWaterExclusionMask);

        if (LLPipeline::sUnderWaterRender)
        {
            LLGLDepthTest depth(GL_FALSE);

            // full screen blit
            mScreenTriangleVB->setBuffer();
            mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
#if !LL_WINDOWS
            firedodo_water_haze_capture::afterArrays(*mScreenTriangleVB,0,3);
#endif
        }
        else
        {
            //render water patches like LLDrawPoolWater does
            LLGLDepthTest depth(GL_TRUE, GL_FALSE);
            LLGLDisable   cull(GL_CULL_FACE);

            gGLLastMatrix = NULL;
            gGL.loadMatrix(gGLModelView);

            if (mWaterPool)
            {
                mWaterPool->pushFaceGeometry();
            }
        }

        unbindDeferredShader(haze_shader);


        gGL.setSceneBlendType(LLRender::BT_ALPHA);
    }
}

void LLPipeline::doWaterExclusionMask()
{
    if (LLPipeline::sRenderingHUDs)
    {
        return;
    }
#if LL_WINDOWS
    extern bool firedodoIsNativeRtt3DPreviewActive() noexcept;
    extern bool firedodoGetNativeUiCustomViewport(S32 (&box)[4]) noexcept;
    extern void firedodoSetNativeUiCustomViewport(bool active, S32 x, S32 y, S32 width, S32 height) noexcept;
    S32 previewViewport[4]{};
    const bool restorePreviewViewport = sImpostorRender && firedodoIsNativeD3D12ZeroGlModeActive() &&
        firedodoIsNativeRtt3DPreviewActive() && firedodoGetNativeUiCustomViewport(previewViewport);
#endif
    mWaterExclusionMask.bindTarget();
#if !LL_WINDOWS
    glClearColor(1, 1, 1, 1);
#endif
    mWaterExclusionMask.clear();
    mWaterExclusionPool->render();

    mWaterExclusionMask.flush();
#if LL_WINDOWS
    // Rebinding the shared RTT restores its full extent. The morph hint uses
    // the camera's smaller viewport and later copies only that rectangle.
    if (restorePreviewViewport)
    {
        firedodoSetNativeUiCustomViewport(true, previewViewport[0], previewViewport[1],
            previewViewport[2], previewViewport[3]);
    }
#endif
#if !LL_WINDOWS
    glClearColor(0, 0, 0, 0);
#endif
}

void LLPipeline::setupSpotLight(LLGLSLShader& shader, LLDrawable* drawablep)
{
    //construct frustum
    LLVOVolume* volume = drawablep->getVOVolume();
    LLVector3 params = volume->getSpotLightParams();

    F32 fov = params.mV[0];
    F32 focus = params.mV[1];

    LLVector3 pos = drawablep->getPositionAgent();
    LLQuaternion quat = volume->getRenderRotation();
    LLVector3 scale = volume->getScale();

    //get near clip plane
    LLVector3 at_axis(0,0,-scale.mV[2]*0.5f);
    at_axis *= quat;

    LLVector3 np = pos+at_axis;
    at_axis.normVec();

    //get origin that has given fov for plane np, at_axis, and given scale
    F32 dist = (scale.mV[1]*0.5f)/tanf(fov*0.5f);

    LLVector3 origin = np - at_axis*dist;

    //matrix from volume space to agent space
    LLMatrix4 light_mat(quat, LLVector4(origin,1.f));

    glm::mat4 light_to_agent(glm::make_mat4((F32*) light_mat.mMatrix));
    glm::mat4 light_to_screen = get_current_modelview() * light_to_agent;

    glm::mat4 screen_to_light = glm::inverse(light_to_screen);

    F32 s = volume->getLightRadius()*1.5f;
    F32 near_clip = dist;
    F32 width = scale.mV[VX];
    F32 height = scale.mV[VY];
    F32 far_clip = s+dist-scale.mV[VZ];

    F32 fovy = fov; // radians
    F32 aspect = width/height;

    glm::mat4 trans(0.5f, 0.0f, 0.0f, 0.0f,
                        0.0f, 0.5f, 0.0f, 0.0f,
                        0.0f, 0.0f, 0.5f, 0.0f,
                        0.5f, 0.5f, 0.5f, 1.0f);

    glm::vec3 p1(0, 0, -(near_clip+0.01f));
    glm::vec3 p2(0, 0, -(near_clip+1.f));

    glm::vec3 screen_origin(0, 0, 0);

    p1 = mul_mat4_vec3(light_to_screen, p1);
    p2 = mul_mat4_vec3(light_to_screen, p2);
    screen_origin = mul_mat4_vec3(light_to_screen, screen_origin);

    glm::vec3 n = p2-p1;
    n = glm::normalize(n);

    F32 proj_range = far_clip - near_clip;
    glm::mat4 light_proj = glm::perspective(fovy, aspect, near_clip, far_clip);
    screen_to_light = trans * light_proj * screen_to_light;
    shader.uniformMatrix4fv(LLShaderMgr::PROJECTOR_MATRIX, 1, false, glm::value_ptr(screen_to_light));
    shader.uniform1f(LLShaderMgr::PROJECTOR_NEAR, near_clip);
    shader.uniform3fv(LLShaderMgr::PROJECTOR_P, 1, glm::value_ptr(p1));
    shader.uniform3fv(LLShaderMgr::PROJECTOR_N, 1, glm::value_ptr(n));
    shader.uniform3fv(LLShaderMgr::PROJECTOR_ORIGIN, 1, glm::value_ptr(screen_origin));
    shader.uniform1f(LLShaderMgr::PROJECTOR_RANGE, proj_range);
    shader.uniform1f(LLShaderMgr::PROJECTOR_AMBIANCE, params.mV[2]);
    S32 s_idx = -1;

    for (U32 i = 0; i < 2; i++)
    {
        if (mShadowSpotLight[i] == drawablep)
        {
            s_idx = i;
        }
    }

    shader.uniform1i(LLShaderMgr::PROJECTOR_SHADOW_INDEX, s_idx);

    if (s_idx >= 0)
    {
        shader.uniform1f(LLShaderMgr::PROJECTOR_SHADOW_FADE, 1.f-mSpotLightFade[s_idx]);
    }
    else
    {
        shader.uniform1f(LLShaderMgr::PROJECTOR_SHADOW_FADE, 1.f);
    }

    // make sure we're not already targeting the same spot light with both shadow maps
    llassert(mTargetShadowSpotLight[0] != mTargetShadowSpotLight[1] || mTargetShadowSpotLight[0].isNull());

    if (!gCubeSnapshot)
    {
        LLDrawable* potential = drawablep;
        //determine if this light is higher priority than one of the existing spot shadows
        F32 m_pri = volume->getSpotLightPriority();

        for (U32 i = 0; i < 2; i++)
        {
            F32 pri = 0.f;

            if (mTargetShadowSpotLight[i].notNull())
            {
                pri = mTargetShadowSpotLight[i]->getVOVolume()->getSpotLightPriority();
            }

            if (m_pri > pri)
            {
                LLDrawable* temp = mTargetShadowSpotLight[i];
                mTargetShadowSpotLight[i] = potential;
                potential = temp;
                m_pri = pri;
            }
        }
    }

    // make sure we didn't end up targeting the same spot light with both shadow maps
    llassert(mTargetShadowSpotLight[0] != mTargetShadowSpotLight[1] || mTargetShadowSpotLight[0].isNull());

    LLViewerTexture* img = volume->getLightTexture();

    if (img == NULL)
    {
        img = LLViewerFetchedTexture::sWhiteImagep;
    }

    S32 channel = shader.enableTexture(LLShaderMgr::DEFERRED_PROJECTION);

    if (channel > -1)
    {
        if (img)
        {
            gGL.getTexUnit(channel)->bind(img);

            F32 lod_range = logf((F32)img->getWidth())/logf(2.f);

            shader.uniform1f(LLShaderMgr::PROJECTOR_FOCUS, focus);
            shader.uniform1f(LLShaderMgr::PROJECTOR_LOD, lod_range);
            shader.uniform1f(LLShaderMgr::PROJECTOR_AMBIENT_LOD, llclamp((proj_range-focus)/proj_range*lod_range, 0.f, 1.f));
        }
    }

}

void LLPipeline::unbindDeferredShader(LLGLSLShader &shader)
{
    LLRenderTarget* deferred_target       = &mRT->deferredScreen;
    LLRenderTarget* deferred_light_target = &mRT->deferredLight;

    stop_glerror();
    shader.disableTexture(LLShaderMgr::NORMAL_MAP, deferred_target->getUsage());
    shader.disableTexture(LLShaderMgr::DEFERRED_DIFFUSE, deferred_target->getUsage());
    shader.disableTexture(LLShaderMgr::DEFERRED_SPECULAR, deferred_target->getUsage());
    shader.disableTexture(LLShaderMgr::DEFERRED_EMISSIVE, deferred_target->getUsage());
    shader.disableTexture(LLShaderMgr::DEFERRED_BRDF_LUT);
    //shader.disableTexture(LLShaderMgr::DEFERRED_DEPTH, deferred_depth_target->getUsage());
    shader.disableTexture(LLShaderMgr::DEFERRED_DEPTH, deferred_target->getUsage());
    shader.disableTexture(LLShaderMgr::DEFERRED_LIGHT, deferred_light_target->getUsage());
    shader.disableTexture(LLShaderMgr::DIFFUSE_MAP);
    shader.disableTexture(LLShaderMgr::DEFERRED_BLOOM);

    const bool zeroGlOrUi = firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive();
    for (U32 i = 0; i < 4; i++)
    {
        S32 shadowChannel = shader.disableTexture(LLShaderMgr::DEFERRED_SHADOW0+i);
#if !LL_WINDOWS
        if (shadowChannel > -1 && !zeroGlOrUi)
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        }
#else
        (void)shadowChannel;
#endif
    }

    for (U32 i = 4; i < 6; i++)
    {
        S32 shadowChannel = shader.disableTexture(LLShaderMgr::DEFERRED_SHADOW0+i);
#if !LL_WINDOWS
        if (shadowChannel > -1 && !zeroGlOrUi)
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        }
#else
        (void)shadowChannel;
#endif
    }
    (void)zeroGlOrUi;

    shader.disableTexture(LLShaderMgr::DEFERRED_NOISE);
    shader.disableTexture(LLShaderMgr::DEFERRED_LIGHTFUNC);

    if (!LLPipeline::sReflectionProbesEnabled)
    {
        S32 channel = shader.disableTexture(LLShaderMgr::ENVIRONMENT_MAP, LLTexUnit::TT_CUBE_MAP);
        if (channel > -1)
        {
            LLCubeMap* cube_map = gSky.mVOSkyp ? gSky.mVOSkyp->getCubeMap() : NULL;
            if (cube_map)
            {
                cube_map->disable();
            }
        }
    }

    unbindReflectionProbes(shader);

    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(0)->activate();
    shader.unbind();
}

void LLPipeline::setEnvMat(LLGLSLShader& shader)
{
    F32* m = gGLModelView;

    F32 mat[] = { m[0], m[1], m[2],
                    m[4], m[5], m[6],
                    m[8], m[9], m[10] };

    shader.uniformMatrix3fv(LLShaderMgr::DEFERRED_ENV_MAT, 1, true, mat);
}

void LLPipeline::bindReflectionProbes(LLGLSLShader& shader)
{
    if (!sReflectionProbesEnabled)
    {
        return;
    }

    S32 channel = shader.enableTexture(LLShaderMgr::REFLECTION_PROBES, LLTexUnit::TT_CUBE_MAP_ARRAY);
    bool bound = false;
    if (channel > -1 && mReflectionMapManager.mTexture.notNull())
    {
        mReflectionMapManager.mTexture->bind(channel);
        bound = true;
    }

    channel = shader.enableTexture(LLShaderMgr::IRRADIANCE_PROBES, LLTexUnit::TT_CUBE_MAP_ARRAY);
    if (channel > -1 && mReflectionMapManager.mIrradianceMaps.notNull())
    {
        mReflectionMapManager.mIrradianceMaps->bind(channel);
        bound = true;
    }

    if (RenderMirrors)
    {
        channel = shader.enableTexture(LLShaderMgr::PLANAR_MIRROR, LLTexUnit::TT_TEXTURE);
        if (channel > -1)
        {
            if (mHeroProbeManager.hasPlanarMirror())
            {
                mHeroProbeManager.bindPlanarMirror(channel);
            }
            else
            {
                gGL.getTexUnit(channel)->bindFast(LLViewerFetchedTexture::sWhiteImagep);
            }
        }
        shader.uniform1i(LLShaderMgr::HAS_PLANAR_MIRROR, mHeroProbeManager.hasPlanarMirror() ? 1 : 0);

        channel = shader.enableTexture(LLShaderMgr::HERO_PROBE, LLTexUnit::TT_CUBE_MAP_ARRAY);
        if (channel > -1 && mHeroProbeManager.mTexture.notNull())
        {
            mHeroProbeManager.mTexture->bind(channel);
            bound = true;
        }
    }
    else
    {
        shader.uniform1i(LLShaderMgr::HAS_PLANAR_MIRROR, 0);
    }


    if (bound)
    {
        mReflectionMapManager.setUniforms();

        setEnvMat(shader);
    }

    // reflection probe shaders generally sample the scene map as well for SSR
    channel = shader.enableTexture(LLShaderMgr::SCENE_MAP);
    if (channel > -1)
    {
        // SSR/SSGI can be disabled while sceneMap is still an active uniform.
        // Match the deferred shader's white fallback instead of reading a
        // released target (getTexture(0) on an empty attachment vector).
        firedodo_bridge::bindOptionalRenderTarget(*gGL.getTexUnit(channel), mSceneMap,
                                                  LLViewerFetchedTexture::sWhiteImagep);
    }


    shader.uniform1f(LLShaderMgr::DEFERRED_SSR_ITR_COUNT, (GLfloat)RenderScreenSpaceReflectionIterations);
    shader.uniform1f(LLShaderMgr::DEFERRED_SSR_DIST_BIAS, RenderScreenSpaceReflectionDistanceBias);
    shader.uniform1f(LLShaderMgr::DEFERRED_SSR_RAY_STEP, RenderScreenSpaceReflectionRayStep);
    shader.uniform1f(LLShaderMgr::DEFERRED_SSR_GLOSSY_SAMPLES, (GLfloat)RenderScreenSpaceReflectionGlossySamples);
    shader.uniform1f(LLShaderMgr::DEFERRED_SSR_REJECT_BIAS, RenderScreenSpaceReflectionDepthRejectBias);
    mPoissonOffset++;

    if (mPoissonOffset > 128 - RenderScreenSpaceReflectionGlossySamples)
        mPoissonOffset = 0;

    shader.uniform1f(LLShaderMgr::DEFERRED_SSR_NOISE_SINE, (GLfloat)mPoissonOffset);
    shader.uniform1f(LLShaderMgr::DEFERRED_SSR_ADAPTIVE_STEP_MULT, RenderScreenSpaceReflectionAdaptiveStepMultiplier);

    channel = shader.enableTexture(LLShaderMgr::SCENE_DEPTH);
    if (channel > -1)
    {
        // White supplies depth 1 (far plane) when scene depth is unavailable.
        firedodo_bridge::bindOptionalRenderTarget(*gGL.getTexUnit(channel), mSceneMap,
                                                  LLViewerFetchedTexture::sWhiteImagep, true);
    }


}

void LLPipeline::unbindReflectionProbes(LLGLSLShader& shader)
{
    shader.disableTexture(LLShaderMgr::PLANAR_MIRROR, LLTexUnit::TT_TEXTURE);
    S32 channel = shader.disableTexture(LLShaderMgr::REFLECTION_PROBES, LLTexUnit::TT_CUBE_MAP);
    if (channel > -1 && mReflectionMapManager.mTexture.notNull())
    {
        mReflectionMapManager.mTexture->unbind();
        if (channel == 0)
        {
            gGL.getTexUnit(channel)->enable(LLTexUnit::TT_TEXTURE);
        }
    }
}


inline float sgn(float a)
{
    if (a > 0.0F) return (1.0F);
    if (a < 0.0F) return (-1.0F);
    return (0.0F);
}

glm::mat4 look(const LLVector3 pos, const LLVector3 dir, const LLVector3 up)
{
    LLVector3 dirN;
    LLVector3 upN;
    LLVector3 lftN;

    lftN = dir % up;
    lftN.normVec();

    upN = lftN % dir;
    upN.normVec();

    dirN = dir;
    dirN.normVec();

    F32 ret[16];
    ret[ 0] = lftN[0];
    ret[ 1] = upN[0];
    ret[ 2] = -dirN[0];
    ret[ 3] = 0.f;

    ret[ 4] = lftN[1];
    ret[ 5] = upN[1];
    ret[ 6] = -dirN[1];
    ret[ 7] = 0.f;

    ret[ 8] = lftN[2];
    ret[ 9] = upN[2];
    ret[10] = -dirN[2];
    ret[11] = 0.f;

    ret[12] = -(lftN*pos);
    ret[13] = -(upN*pos);
    ret[14] = dirN*pos;
    ret[15] = 1.f;

    return glm::make_mat4(ret);
}

static LLTrace::BlockTimerStatHandle FTM_SHADOW_RENDER("Render Shadows");
static LLTrace::BlockTimerStatHandle FTM_SHADOW_ALPHA("Alpha Shadow");
static LLTrace::BlockTimerStatHandle FTM_SHADOW_SIMPLE("Simple Shadow");
static LLTrace::BlockTimerStatHandle FTM_SHADOW_GEOM("Shadow Geom");

static LLTrace::BlockTimerStatHandle FTM_SHADOW_ALPHA_MASKED("Alpha Masked");
static LLTrace::BlockTimerStatHandle FTM_SHADOW_ALPHA_BLEND("Alpha Blend");
static LLTrace::BlockTimerStatHandle FTM_SHADOW_ALPHA_TREE("Alpha Tree");
static LLTrace::BlockTimerStatHandle FTM_SHADOW_ALPHA_GRASS("Alpha Grass");
static LLTrace::BlockTimerStatHandle FTM_SHADOW_FULLBRIGHT_ALPHA_MASKED("Fullbright Alpha Masked");

void LLPipeline::renderShadow(const glm::mat4& view, const glm::mat4& proj, LLCamera& shadow_cam, LLCullResult& result, bool depth_clamp)
{
    if (auto* proof = firedodo_legacy_main_dispatch::active) ++proof->legacyShadowViews;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE; //LL_RECORD_BLOCK_TIME(FTM_SHADOW_RENDER);
    LL_PROFILE_GPU_ZONE("renderShadow");

    // Measure CPU wall time without adding GPU queries or synchronization.
    LLTimer shadow_timer;
    const S32 shadow_camera = static_cast<S32>(LLViewerCamera::sCurCameraID);
    const S32 shadow_map = shadow_camera - static_cast<S32>(LLViewerCamera::CAMERA_SUN_SHADOW0);

    LLPipeline::sShadowRender = true;

    // disable occlusion culling during shadow render
    U32 saved_occlusion = sUseOcclusion;
    sUseOcclusion = 0;

    // List of render pass types that use the prim volume as the shadow,
    // ignoring textures.
    static const U32 types[] = {
        LLRenderPass::PASS_SIMPLE,
        LLRenderPass::PASS_FULLBRIGHT,
        LLRenderPass::PASS_SHINY,
        LLRenderPass::PASS_BUMP,
        LLRenderPass::PASS_FULLBRIGHT_SHINY,
        LLRenderPass::PASS_MATERIAL,
        LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,
        LLRenderPass::PASS_SPECMAP,
        LLRenderPass::PASS_SPECMAP_EMISSIVE,
        LLRenderPass::PASS_NORMMAP,
        LLRenderPass::PASS_NORMMAP_EMISSIVE,
        LLRenderPass::PASS_NORMSPEC,
        LLRenderPass::PASS_NORMSPEC_EMISSIVE
    };

    LLGLEnable cull(GL_CULL_FACE);

    //enable depth clamping if available
    LLGLEnable clamp_depth(depth_clamp ? GL_DEPTH_CLAMP : 0);

    LLGLDepthTest depth_test(GL_TRUE, GL_TRUE, GL_LESS);

    const F32 cull_start = shadow_timer.getElapsedTimeF32().value();
    updateCull(shadow_cam, result);
    const F32 cull_end = shadow_timer.getElapsedTimeF32().value();

    stateSort(shadow_cam, result);
    const F32 sort_end = shadow_timer.getElapsedTimeF32().value();

    //generate shadow map
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.pushMatrix();
    gGL.loadMatrix(glm::value_ptr(proj));
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.pushMatrix();
    gGL.loadMatrix(glm::value_ptr(view));

    stop_glerror();
    gGLLastMatrix = NULL;

    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

    stop_glerror();

    struct CompareVertexBuffer
    {
        bool operator()(const LLDrawInfo* const& lhs, const LLDrawInfo* const& rhs)
        {
            return lhs->mVertexBuffer > rhs->mVertexBuffer;
        }
    };


    LLVertexBuffer::unbind();
    const F32 setup_end = shadow_timer.getElapsedTimeF32().value();
    for (int j = 0; j < 2; ++j) // 0 -- static, 1 -- rigged
    {
        bool rigged = j == 1;
        gDeferredShadowProgram.bind(rigged);

        gGL.diffuseColor4f(1, 1, 1, 1);

        S32 shadow_detail = RenderShadowDetail;

        // if not using VSM, disable color writes
        if (shadow_detail <= 2)
        {
            gGL.setColorMask(false, false);
        }

        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("shadow simple"); //LL_RECORD_BLOCK_TIME(FTM_SHADOW_SIMPLE);
        LL_PROFILE_GPU_ZONE("shadow simple");
        gGL.getTexUnit(0)->disable();

        for (U32 type : types)
        {
            renderObjects(type, false, false, rigged);
        }

        renderGLTFObjects(LLRenderPass::PASS_GLTF_PBR, false, rigged);

        gGL.getTexUnit(0)->enable(LLTexUnit::TT_TEXTURE);
    }

    if (LLPipeline::sUseOcclusion > 1)
    { // do occlusion culling against non-masked only to take advantage of hierarchical Z
        doOcclusion(shadow_cam);
    }
    const F32 opaque_end = shadow_timer.getElapsedTimeF32().value();


    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("shadow geom");
        renderGeomShadow(shadow_cam);
    }
    const F32 geom_end = shadow_timer.getElapsedTimeF32().value();

    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("shadow alpha");
        LL_PROFILE_GPU_ZONE("shadow alpha");
        const S32 sun_up = LLEnvironment::instance().getIsSunUp() ? 1 : 0;
        U32 target_width = LLRenderTarget::sCurResX;

        for (int i = 0; i < 2; ++i)
        {
            bool rigged = i == 1;

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("shadow alpha masked");
                LL_PROFILE_GPU_ZONE("shadow alpha masked");
                gDeferredShadowAlphaMaskProgram.bind(rigged);
                LLGLSLShader::sCurBoundShaderPtr->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up);
                LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::DEFERRED_SHADOW_TARGET_WIDTH, (float)target_width);
                renderMaskedObjects(LLRenderPass::PASS_ALPHA_MASK, true, true, rigged);
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("shadow alpha blend");
                LL_PROFILE_GPU_ZONE("shadow alpha blend");
                renderAlphaObjects(rigged);
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("shadow fullbright alpha masked");
                LL_PROFILE_GPU_ZONE("shadow alpha masked");
                gDeferredShadowFullbrightAlphaMaskProgram.bind(rigged);
                LLGLSLShader::sCurBoundShaderPtr->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up);
                LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::DEFERRED_SHADOW_TARGET_WIDTH, (float)target_width);
                renderFullbrightMaskedObjects(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK, true, true, rigged);
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("shadow alpha grass");
                LL_PROFILE_GPU_ZONE("shadow alpha grass");
                gDeferredTreeShadowProgram.bind(rigged);
                LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(ALPHA_BLEND_CUTOFF);

                if (i == 0)
                {
                    renderObjects(LLRenderPass::PASS_GRASS, true);
                }

                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_PIPELINE("shadow alpha material");
                    LL_PROFILE_GPU_ZONE("shadow alpha material");
                    renderMaskedObjects(LLRenderPass::PASS_NORMSPEC_MASK, true, false, rigged);
                    renderMaskedObjects(LLRenderPass::PASS_MATERIAL_ALPHA_MASK, true, false, rigged);
                    renderMaskedObjects(LLRenderPass::PASS_SPECMAP_MASK, true, false, rigged);
                    renderMaskedObjects(LLRenderPass::PASS_NORMMAP_MASK, true, false, rigged);
                }
            }
        }

        for (int i = 0; i < 2; ++i)
        {
            bool rigged = i == 1;
            gDeferredShadowGLTFAlphaMaskProgram.bind(rigged);
            LLGLSLShader::sCurBoundShaderPtr->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up);
            LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::DEFERRED_SHADOW_TARGET_WIDTH, (float)target_width);

            gGL.loadMatrix(gGLModelView);
            gGLLastMatrix = NULL;

            U32 type = LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK;

            if (rigged)
            {
                mAlphaMaskPool->pushRiggedGLTFBatches(type + 1);
            }
            else
            {
                mAlphaMaskPool->pushGLTFBatches(type);
            }

            gGL.loadMatrix(gGLModelView);
            gGLLastMatrix = NULL;
        }
    }

    const F32 alpha_end = shadow_timer.getElapsedTimeF32().value();

    gDeferredShadowCubeProgram.bind();
    gGLLastMatrix = NULL;
    gGL.loadMatrix(gGLModelView);

    gGL.setColorMask(true, true);

    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.popMatrix();
    gGLLastMatrix = NULL;

    // reset occlusion culling flag
    sUseOcclusion = saved_occlusion;
    LLPipeline::sShadowRender = false;

    const F32 total_time = shadow_timer.getElapsedTimeF32().value();
    if (!gCubeSnapshot && !gSnapshot && shadow_map >= 0 && shadow_map < 6 && total_time > 0.008f)
    {
        // Give each sun cascade/projector its own reporting interval.
        static std::array<LLTimer, 6> report_timers;
        static std::array<bool, 6> reported{};
        if (!reported[shadow_map] || report_timers[shadow_map].getElapsedTimeF32().value() >= 2.f)
        {
            report_timers[shadow_map].reset();
            reported[shadow_map] = true;
            LL_WARNS("Firedodo") << "ShadowRenderSlow frame=" << LLFrameTimer::getFrameCount()
                << " camera=" << shadow_camera
                << " map=" << shadow_map
                << " cullMs=" << (cull_end - cull_start) * 1000.f
                << " sortMs=" << (sort_end - cull_end) * 1000.f
                << " setupMs=" << (cull_start + setup_end - sort_end) * 1000.f
                << " opaqueMs=" << (opaque_end - setup_end) * 1000.f
                << " geomMs=" << (geom_end - opaque_end) * 1000.f
                << " alphaMs=" << (alpha_end - geom_end) * 1000.f
                << " finishMs=" << (total_time - alpha_end) * 1000.f
                << " totalMs=" << total_time * 1000.f
                << " cpuWallTime=1 gpuWaitAdded=0" << LL_ENDL;
        }
    }
}

bool LLPipeline::getVisiblePointCloud(LLCamera& camera, LLVector3& min, LLVector3& max, std::vector<LLVector3>& fp, LLVector3 light_dir)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    //get point cloud of intersection of frust and min, max

    if (getVisibleExtents(camera, min, max))
    {
        return false;
    }

    //get set of planes on bounding box
    LLPlane bp[] = {
        LLPlane(min, LLVector3(-1,0,0)),
        LLPlane(min, LLVector3(0,-1,0)),
        LLPlane(min, LLVector3(0,0,-1)),
        LLPlane(max, LLVector3(1,0,0)),
        LLPlane(max, LLVector3(0,1,0)),
        LLPlane(max, LLVector3(0,0,1))};

    //potential points
    std::vector<LLVector3> pp;

    //add corners of AABB
    pp.push_back(LLVector3(min.mV[0], min.mV[1], min.mV[2]));
    pp.push_back(LLVector3(max.mV[0], min.mV[1], min.mV[2]));
    pp.push_back(LLVector3(min.mV[0], max.mV[1], min.mV[2]));
    pp.push_back(LLVector3(max.mV[0], max.mV[1], min.mV[2]));
    pp.push_back(LLVector3(min.mV[0], min.mV[1], max.mV[2]));
    pp.push_back(LLVector3(max.mV[0], min.mV[1], max.mV[2]));
    pp.push_back(LLVector3(min.mV[0], max.mV[1], max.mV[2]));
    pp.push_back(LLVector3(max.mV[0], max.mV[1], max.mV[2]));

    //add corners of camera frustum
    for (U32 i = 0; i < LLCamera::AGENT_FRUSTRUM_NUM; i++)
    {
        pp.push_back(camera.mAgentFrustum[i]);
    }


    //bounding box line segments
    U32 bs[] =
            {
        0,1,
        1,3,
        3,2,
        2,0,

        4,5,
        5,7,
        7,6,
        6,4,

        0,4,
        1,5,
        3,7,
        2,6
    };

    for (U32 i = 0; i < 12; i++)
    { //for each line segment in bounding box
        for (U32 j = 0; j < LLCamera::AGENT_PLANE_NO_USER_CLIP_NUM; j++)
        { //for each plane in camera frustum
            const LLPlane& cp = camera.getAgentPlane(j);
            const LLVector3& v1 = pp[bs[i*2+0]];
            const LLVector3& v2 = pp[bs[i*2+1]];
            LLVector3 n;
            cp.getVector3(n);

            LLVector3 line = v1-v2;

            F32 d1 = line*n;
            F32 d2 = -cp.dist(v2);

            F32 t = d2/d1;

            if (t > 0.f && t < 1.f)
            {
                LLVector3 intersect = v2+line*t;
                pp.push_back(intersect);
            }
        }
    }

    //camera frustum line segments
    const U32 fs[] =
    {
        0,1,
        1,2,
        2,3,
        3,0,

        4,5,
        5,6,
        6,7,
        7,4,

        0,4,
        1,5,
        2,6,
        3,7
    };

    for (U32 i = 0; i < 12; i++)
    {
        for (U32 j = 0; j < 6; ++j)
        {
            const LLVector3& v1 = pp[fs[i*2+0]+8];
            const LLVector3& v2 = pp[fs[i*2+1]+8];
            const LLPlane& cp = bp[j];
            LLVector3 n;
            cp.getVector3(n);

            LLVector3 line = v1-v2;

            F32 d1 = line*n;
            F32 d2 = -cp.dist(v2);

            F32 t = d2/d1;

            if (t > 0.f && t < 1.f)
            {
                LLVector3 intersect = v2+line*t;
                pp.push_back(intersect);
            }
        }
    }

    LLVector3 ext[] = { min-LLVector3(0.05f,0.05f,0.05f),
        max+LLVector3(0.05f,0.05f,0.05f) };

    for (U32 i = 0; i < pp.size(); ++i)
    {
        bool found = true;

        const F32* p = pp[i].mV;

        for (U32 j = 0; j < 3; ++j)
        {
            if (p[j] < ext[0].mV[j] ||
                p[j] > ext[1].mV[j])
            {
                found = false;
                break;
            }
        }

        for (U32 j = 0; j < LLCamera::AGENT_PLANE_NO_USER_CLIP_NUM; ++j)
        {
            const LLPlane& cp = camera.getAgentPlane(j);
            F32 dist = cp.dist(pp[i]);
            if (dist > 0.05f) //point is above some plane, not contained
            {
                found = false;
                break;
            }
        }

        if (found)
        {
            fp.push_back(pp[i]);
        }
    }

    if (fp.empty())
    {
        return false;
    }

    return true;
}

void LLPipeline::renderHighlight(const LLViewerObject* obj, F32 fade)
{
    if (obj && obj->getVolume())
    {
        for (LLViewerObject::child_list_t::const_iterator iter = obj->getChildren().begin(); iter != obj->getChildren().end(); ++iter)
        {
            renderHighlight(*iter, fade);
        }

        LLDrawable* drawable = obj->mDrawable;
        if (drawable)
        {
            for (S32 i = 0; i < drawable->getNumFaces(); ++i)
            {
                LLFace* face = drawable->getFace(i);
                if (face)
                {
                    face->renderSelected(LLViewerTexture::sNullImagep, LLColor4(1,1,1,fade));
                }
            }
        }
    }
}


LLRenderTarget* LLPipeline::getSunShadowTarget(U32 i)
{
    llassert(i < 4);
    if (mHeroProbeManager.isRenderingPlanarMirror())
    {
        return &mMainRT.shadow[i];
    }
    return &mRT->shadow[i];
}

LLRenderTarget* LLPipeline::getSpotShadowTarget(U32 i)
{
    llassert(i < 2);
    return &mSpotShadow[i];
}

static LLTrace::BlockTimerStatHandle FTM_GEN_SUN_SHADOW("Gen Sun Shadow");
static LLTrace::BlockTimerStatHandle FTM_GEN_SUN_SHADOW_SPOT_RENDER("Spot Shadow Render");

// helper class for disabling occlusion culling for the current stack frame
class LLDisableOcclusionCulling
{
public:
    S32 mUseOcclusion;

    LLDisableOcclusionCulling()
    {
        mUseOcclusion = LLPipeline::sUseOcclusion;
        LLPipeline::sUseOcclusion = 0;
    }

    ~LLDisableOcclusionCulling()
    {
        LLPipeline::sUseOcclusion = mUseOcclusion;
    }
};

void LLPipeline::generateSunShadow(LLCamera& camera)
{
    auto* const dispatchProof = firedodo_legacy_main_dispatch::active;
    if (dispatchProof) ++dispatchProof->legacySunEntries;
    // Shadow culling precedes renderGeomDeferred, where the presentation
    // request is consumed. Arm only this independent capture while the full
    // request is still set, so light-visible off-camera casters are retained.
#if !LL_WINDOWS
    static LLCachedControl<bool> native_directional_water_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce", false);
    static LLCachedControl<bool> native_directional_water_alias_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainVegetationWaterDLSSPresentOnce", false);
    static LLCachedControl<bool> native_impostor_source_once(gSavedSettings,
        "RenderExperimentalD3D12NativeImpostorCaptureOnce",false);
    static LLCachedControl<bool> native_impostor_self_scene_once(gSavedSettings,
        "RenderExperimentalD3D12NativeImpostorSelfScenePresentOnce",false);
    static LLCachedControl<bool> native_impostor_self_depth_scene_once(gSavedSettings,
        "RenderExperimentalD3D12NativeImpostorSelfDepthScenePresentOnce",false);
    firedodo_directional_shadow_capture::FrameScope native_directional_capture(
        (native_directional_water_once || native_directional_water_alias_once ||
         native_impostor_source_once || native_impostor_self_scene_once || native_impostor_self_depth_scene_once ||
         FiredodoRenderBridge::getInstance().nativeImpostorWorldPreparationNeedsSource() ||
         FiredodoRenderBridge::getInstance().nativeImpostorContinuousNeedsSource()) &&
        !gCubeSnapshot && !sReflectionRender && !sImpostorRender && !sRenderingHUDs &&
        LLViewerCamera::sCurCameraID==LLViewerCamera::CAMERA_WORLD,
        static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount()));
    if(native_directional_capture.armed())
    {
        firedodo_native::ProjectorShadowParameters parameters;
        parameters.extent={mRT->deferredScreen.getWidth(),mRT->deferredScreen.getHeight()};
        native_directional_capture.configureProjectors(std::move(parameters));
    }
#endif
    if (!sRenderDeferred || RenderShadowDetail <= 0)
    {
        return;
    }

    if (!gCubeSnapshot && !sReflectionRender && !sImpostorRender && !sRenderingHUDs &&
        LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD)
    {
        if (dispatchProof) ++dispatchProof->markerOnlyCalls;
        (void)firedodoRecordNativeD3D12ShadowPass(
            (LLEnvironment::instance().getIsSunUp() ? mSunDir : mMoonDir).mV,
            camera.getOrigin().mV,
            camera.getNear(),
            camera.getFar());
        return;
    }

    if (dispatchProof) ++dispatchProof->legacySunBodies;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE; //LL_RECORD_BLOCK_TIME(FTM_GEN_SUN_SHADOW);
    LL_PROFILE_GPU_ZONE("generateSunShadow");

    LLDisableOcclusionCulling no_occlusion;

    bool skip_avatar_update = false;
    if (!isAgentAvatarValid() || gAgentCamera.getCameraAnimating() || gAgentCamera.getCameraMode() != CAMERA_MODE_MOUSELOOK || !LLVOAvatar::sVisibleInFirstPerson)
    {
        skip_avatar_update = true;
    }

    if (!skip_avatar_update)
    {
        gAgentAvatarp->updateAttachmentVisibility(CAMERA_MODE_THIRD_PERSON);
    }

    glm::mat4 last_modelview = get_last_modelview();
    glm::mat4 last_projection = get_last_projection();

    pushRenderTypeMask();
    andRenderTypeMask(LLPipeline::RENDER_TYPE_SIMPLE,
                    LLPipeline::RENDER_TYPE_ALPHA,
                    LLPipeline::RENDER_TYPE_ALPHA_PRE_WATER,
                    LLPipeline::RENDER_TYPE_ALPHA_POST_WATER,
                    LLPipeline::RENDER_TYPE_GRASS,
                    LLPipeline::RENDER_TYPE_GLTF_PBR,
                    LLPipeline::RENDER_TYPE_FULLBRIGHT,
                    LLPipeline::RENDER_TYPE_BUMP,
                    LLPipeline::RENDER_TYPE_VOLUME,
                    LLPipeline::RENDER_TYPE_AVATAR,
                    LLPipeline::RENDER_TYPE_CONTROL_AV,
                    LLPipeline::RENDER_TYPE_TREE,
                    LLPipeline::RENDER_TYPE_TERRAIN,
                    LLPipeline::RENDER_TYPE_WATER,
                    LLPipeline::RENDER_TYPE_VOIDWATER,
                    LLPipeline::RENDER_TYPE_PASS_ALPHA,
                    LLPipeline::RENDER_TYPE_PASS_ALPHA_MASK,
                    LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_ALPHA_MASK,
                    LLPipeline::RENDER_TYPE_PASS_GRASS,
                    LLPipeline::RENDER_TYPE_PASS_SIMPLE,
                    LLPipeline::RENDER_TYPE_PASS_BUMP,
                    LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT,
                    LLPipeline::RENDER_TYPE_PASS_SHINY,
                    LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_SHINY,
                    LLPipeline::RENDER_TYPE_PASS_MATERIAL,
                    LLPipeline::RENDER_TYPE_PASS_MATERIAL_ALPHA,
                    LLPipeline::RENDER_TYPE_PASS_MATERIAL_ALPHA_MASK,
                    LLPipeline::RENDER_TYPE_PASS_MATERIAL_ALPHA_EMISSIVE,
                    LLPipeline::RENDER_TYPE_PASS_SPECMAP,
                    LLPipeline::RENDER_TYPE_PASS_SPECMAP_BLEND,
                    LLPipeline::RENDER_TYPE_PASS_SPECMAP_MASK,
                    LLPipeline::RENDER_TYPE_PASS_SPECMAP_EMISSIVE,
                    LLPipeline::RENDER_TYPE_PASS_NORMMAP,
                    LLPipeline::RENDER_TYPE_PASS_NORMMAP_BLEND,
                    LLPipeline::RENDER_TYPE_PASS_NORMMAP_MASK,
                    LLPipeline::RENDER_TYPE_PASS_NORMMAP_EMISSIVE,
                    LLPipeline::RENDER_TYPE_PASS_NORMSPEC,
                    LLPipeline::RENDER_TYPE_PASS_NORMSPEC_BLEND,
                    LLPipeline::RENDER_TYPE_PASS_NORMSPEC_MASK,
                    LLPipeline::RENDER_TYPE_PASS_NORMSPEC_EMISSIVE,
                    LLPipeline::RENDER_TYPE_PASS_ALPHA_MASK_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_ALPHA_MASK_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_SIMPLE_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_BUMP_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_SHINY_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_SHINY_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_MATERIAL_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_MATERIAL_ALPHA_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_MATERIAL_ALPHA_MASK_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_MATERIAL_ALPHA_EMISSIVE_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_SPECMAP_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_SPECMAP_BLEND_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_SPECMAP_MASK_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_SPECMAP_EMISSIVE_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_NORMMAP_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_NORMMAP_BLEND_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_NORMMAP_MASK_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_NORMMAP_EMISSIVE_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_NORMSPEC_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_NORMSPEC_BLEND_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_NORMSPEC_MASK_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_NORMSPEC_EMISSIVE_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_GLTF_PBR,
                    LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_RIGGED,
                    LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK,
                    LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK_RIGGED,
                    END_RENDER_TYPES);

    gGL.setColorMask(false, false);

    LLEnvironment& environment = LLEnvironment::instance();

    //get sun view matrix

    //store current projection/modelview matrix
    glm::mat4 saved_proj = get_current_projection();
    glm::mat4 saved_view = get_current_modelview();
    glm::mat4 inv_view = glm::inverse(saved_view);

    glm::mat4 view[6];
    glm::mat4 proj[6];

    LLVector3 caster_dir(environment.getIsSunUp() ? mSunDir : mMoonDir);

    //put together a universal "near clip" plane for shadow frusta
    LLPlane shadow_near_clip;
    {
        LLVector3 p = camera.getOrigin(); // gAgent.getPositionAgent();
        p += caster_dir * RenderFarClip*2.f;
        shadow_near_clip.setVec(p, caster_dir);
    }

    LLVector3 lightDir = -caster_dir;
    lightDir.normVec();

    //create light space camera matrix
    LLVector3 at = lightDir;

    // Anchor light-space orientation to world up unconditionally so camera rotation
    // never rotates the shadow map texel grid or causes shadow swimming.
    LLVector3 up;
    up = LLVector3(0.f, 0.f, 1.f);
    if (fabsf(up * lightDir) > 0.9f)
    {
        up = LLVector3(0.f, 1.f, 0.f);
    }

    up.normVec();
    at.normVec();


    LLCamera main_camera = camera;

    F32 near_clip = 0.f;
    {
        //get visible point cloud
        std::vector<LLVector3> fp;

        main_camera.calcAgentFrustumPlanes(main_camera.mAgentFrustum);

        LLVector3 min,max;
        getVisiblePointCloud(main_camera,min,max,fp);

        if (fp.empty())
        {
            if (!hasRenderDebugMask(RENDER_DEBUG_SHADOW_FRUSTA) && !gCubeSnapshot)
            {
                mShadowCamera[0] = main_camera;
                mShadowExtents[0][0] = min;
                mShadowExtents[0][1] = max;

                mShadowFrustPoints[0].clear();
                mShadowFrustPoints[1].clear();
                mShadowFrustPoints[2].clear();
                mShadowFrustPoints[3].clear();
            }
            popRenderTypeMask();

            if (!skip_avatar_update)
            {
                gAgentAvatarp->updateAttachmentVisibility(gAgentCamera.getCameraMode());
            }

            return;
        }

        // Stabilize cascade split planes against avatar animation, octree culling,
        // and camera rotation so cascade boundaries never jump while turning or moving.
        near_clip = 0.25f;
        F32 far_clip = llclamp(camera.getFar(), 16.0f, 128.0f);

        F32 range = far_clip-near_clip;

        LLVector3 split_exp = RenderShadowSplitExponent;

        // <FS:Firedodo> RTX Shadow Distance Quality & Cascade Distribution
        if (RenderRTXReplaceShadows && RenderRTXShadowClarity >= 0.5f && RenderRTXShadowClarity <= 4.0f)
        {
            split_exp.mV[0] = RenderRTXShadowClarity;
            split_exp.mV[1] = RenderRTXShadowClarity;
        }
        // </FS:Firedodo>

        F32 da = 1.f - fabsf(lightDir.mV[2]);

        da = powf(da, split_exp.mV[2]);

        F32 sxp = split_exp.mV[1] + (split_exp.mV[0]-split_exp.mV[1])*da;

        for (U32 i = 0; i < 4; ++i)
        {
            F32 x = (F32)(i+1)/4.f;
            x = powf(x, sxp);
            mSunClipPlanes.mV[i] = near_clip+range*x;
        }

        mSunClipPlanes.mV[0] *= 1.25f; //bump back first split for transition padding
        if (RenderRTXReplaceShadows)
        {
            mSunClipPlanes.mV[0] = llmin(mSunClipPlanes.mV[0], 6.5f);
        }
    }

    if (gCubeSnapshot)
    { // stretch clip planes for reflection probe renders to reduce number of shadow passes
        mSunClipPlanes.mV[1] = mSunClipPlanes.mV[2];
        mSunClipPlanes.mV[2] = mSunClipPlanes.mV[3];
        mSunClipPlanes.mV[3] *= 1.5f;
    }


    // convenience array of 4 near clip plane distances
    F32 dist[] = { near_clip, mSunClipPlanes.mV[0], mSunClipPlanes.mV[1], mSunClipPlanes.mV[2], mSunClipPlanes.mV[3] };

#if !LL_WINDOWS
    if(native_directional_capture.armed())
    {
        firedodo_native::DirectionalShadowParameters parameters;
        parameters.enabled=mSunDiffuse!=LLColor4::black;
        parameters.sunUp=environment.getIsSunUp();
        parameters.replaceShadows=RenderRTXReplaceShadows;
        parameters.penumbra=RenderRTXShadowPenumbra;
        parameters.offset=RenderShadowOffset;
        parameters.bias=RenderShadowBias+RenderShadowBiasError*
            fabsf(LLViewerCamera::getInstance()->getOrigin().mV[2])/3000.f;
        std::copy_n(mSunClipPlanes.mV,4,parameters.clip.begin());
        for(unsigned cascade=0;cascade<4;++cascade)
        {
            parameters.cascadeExtent[cascade]={mRT->shadow[cascade].getWidth(),mRT->shadow[cascade].getHeight()};
            parameters.eyeToShadow[cascade]={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
        }
        // Receiver reconstruction follows the existing native lighting row
        // convention; caster and eye-to-shadow matrices use column vectors.
        glm::mat4 native_projection=saved_proj;
        for(unsigned column=0;column<4;++column)
            native_projection[column][2]=.5f*(saved_proj[column][2]+saved_proj[column][3]);
        const glm::mat4 inverse_projection=glm::inverse(native_projection);
        std::memcpy(parameters.inverseProjection.data(),glm::value_ptr(inverse_projection),sizeof(float)*16);
        const glm::vec4 sun=saved_view*glm::vec4(mSunDir),moon=saved_view*glm::vec4(mMoonDir);
        parameters.sunDirection={{sun.x,sun.y,sun.z}}; parameters.moonDirection={{moon.x,moon.y,moon.z}};
        firedodo_native::ProjectorShadowParameters projectors;
        projectors.enabled=RenderShadowDetail>1;
        projectors.extent={mRT->deferredScreen.getWidth(),mRT->deferredScreen.getHeight()};
        projectors.clip=parameters.clip; projectors.inverseProjection=parameters.inverseProjection;
        projectors.bias=RenderSpotShadowBias; projectors.offset=RenderSpotShadowOffset;
        projectors.replaceShadows=RenderRTXReplaceShadows; projectors.penumbra=RenderRTXShadowPenumbra;
        for(unsigned slot=0;slot<2;++slot)
            projectors.cascadeExtent[slot]={mSpotShadow[slot].getWidth(),mSpotShadow[slot].getHeight()};
        native_directional_capture.configureProjectors(std::move(projectors));
        native_directional_capture.configure(std::move(parameters));
    }
#endif

    // Keep every cascade on the current camera and scene revision. Reusing
    // alternate pairs during streaming mixed old depth maps with new split
    // distances and caused flicker whenever geometry rebuild cost fluctuated.

    static F32 sStableCascadeSpan[4] = { 0.f, 0.f, 0.f, 0.f };
    static glm::mat4 sCachedShadowWorldMatrix[4];
    static LLVector3 sCachedShadowOrigin[4];
    static LLVector3 sCachedShadowAtAxis[4];
    static LLVector3 sCachedShadowLightDir[4];
    static F32 sCachedShadowSplitNear[4] = { 0.f, 0.f, 0.f, 0.f };
    static F32 sCachedShadowSplitFar[4] = { 0.f, 0.f, 0.f, 0.f };
    static U32 sCachedShadowFBO[4] = { 0u, 0u, 0u, 0u };
    static bool sCachedShadowValid[4] = { false, false, false, false };

    if (gTeleportDisplay)
    {
        for (unsigned cascade = 0; cascade < 4; ++cascade)
        {
            sStableCascadeSpan[cascade] = 0.f;
            sCachedShadowValid[cascade] = false;
        }
    }

    if (mSunDiffuse == LLColor4::black)
    { //sun diffuse is totally black shadows don't matter
        skipRenderingShadows();
        for (unsigned cascade = 0; cascade < 4; ++cascade)
        {
            sStableCascadeSpan[cascade] = 0.f;
            sCachedShadowValid[cascade] = false;
#if !LL_WINDOWS
            native_directional_capture.clearCascade(cascade);
#endif
        }
    }
    else
    {
        const bool d3d12_shadow_amortize =
            FiredodoRenderBridge::getInstance().isD3D12SwapChainActive()
            && !gCubeSnapshot
            && !gSnapshot
            && !gTeleportDisplay
            && !CameraOffset
#if !LL_WINDOWS
            && !native_directional_capture.armed()
#endif
            && !hasRenderDebugMask(RENDER_DEBUG_SHADOW_FRUSTA);
        const U32 shadow_frame_index = LLFrameTimer::getFrameCount();
        // Cascade 0 (near avatar cascade) updates EVERY frame so avatar shadows
        // never lag or flicker. Distant cascades (1, 2, 3) update round-robin
        // (1 distant cascade per frame) with world-space matrix reprojection.
        const S32 active_far_cascade = 1 + static_cast<S32>(shadow_frame_index % 3u);

        for (S32 j = 0; j < (gCubeSnapshot ? 2 : 4); j++)
        {
            const U32 shadow_fbo = mRT->shadow[j].getFBO();
            const F32 max_origin_delta_sq = (j == 1) ? 9.0f : ((j == 2) ? 36.0f : 100.0f);
            const F32 min_at_axis_dot = 0.85f;
            const bool cascade_coherent =
                (j > 0)
                && sCachedShadowValid[j]
                && shadow_fbo != 0u
                && shadow_fbo == sCachedShadowFBO[j]
                && (camera.getOrigin() - sCachedShadowOrigin[j]).lengthSquared() <= max_origin_delta_sq
                && (camera.getAtAxis() * sCachedShadowAtAxis[j]) >= min_at_axis_dot
                && (lightDir * sCachedShadowLightDir[j]) >= 0.999f
                && fabsf(dist[j] - sCachedShadowSplitNear[j]) <= 0.1f
                && fabsf(dist[j + 1] - sCachedShadowSplitFar[j]) <= 0.25f;
            const bool active_cascade_this_frame = (j == 0) || (j == active_far_cascade);

            if (d3d12_shadow_amortize && !active_cascade_this_frame && cascade_coherent)
            {
                view[j] = mShadowModelview[j];
                proj[j] = mShadowProjection[j];
                mSunShadowMatrix[j] = sCachedShadowWorldMatrix[j] * inv_view;
                continue;
            }

            if (!hasRenderDebugMask(RENDER_DEBUG_SHADOW_FRUSTA) && !gCubeSnapshot)
            {
                mShadowFrustPoints[j].clear();
            }

            LLViewerCamera::sCurCameraID = (LLViewerCamera::eCameraID)(LLViewerCamera::CAMERA_SUN_SHADOW0+j);

            //restore render matrices
            set_current_modelview(saved_view);
            set_current_projection(saved_proj);

            LLVector3 eye = camera.getOrigin();
            llassert(eye.isFinite());

            //camera used for shadow cull/render
            LLCamera shadow_cam;

            //create world space camera frustum for this split
            shadow_cam = camera;
            shadow_cam.setFar(16.f);

            LLViewerCamera::updateFrustumPlanes(shadow_cam, false, false, true);

            LLVector3* frust = shadow_cam.mAgentFrustum;

            LLVector3 pn = shadow_cam.getAtAxis();

            LLVector3 min, max;

            //construct 8 corners of split frustum section
            for (U32 i = 0; i < 4; i++)
            {
                LLVector3 delta = frust[i+4]-eye;
                delta += (frust[i+4]-frust[(i+2)%4+4])*0.05f;
                delta.normVec();
                F32 dp = delta*pn;
                frust[i] = eye + (delta*dist[j]*0.75f)/dp;
                frust[i+4] = eye + (delta*dist[j+1]*1.25f)/dp;
            }

            shadow_cam.calcAgentFrustumPlanes(frust);
            shadow_cam.mFrustumCornerDist = 0.f;

            if (!gPipeline.hasRenderDebugMask(LLPipeline::RENDER_DEBUG_SHADOW_FRUSTA) && !gCubeSnapshot)
            {
                mShadowCamera[j] = shadow_cam;
            }

            std::vector<LLVector3> fp;

            if (!gPipeline.getVisiblePointCloud(shadow_cam, min, max, fp, lightDir)
                || j > RenderShadowSplits)
            {
                //no possible shadow receivers
                if (!gPipeline.hasRenderDebugMask(LLPipeline::RENDER_DEBUG_SHADOW_FRUSTA) && !gCubeSnapshot)
                {
                    mShadowExtents[j][0] = LLVector3();
                    mShadowExtents[j][1] = LLVector3();
                    mShadowCamera[j+4] = shadow_cam;
                }

                mRT->shadow[j].bindTarget();
                {
                    LLGLDepthTest depth(GL_TRUE);
                    mRT->shadow[j].clear();
                }
                mRT->shadow[j].flush();

                mShadowError.mV[j] = 0.f;
                mShadowFOV.mV[j] = 0.f;
                mSunShadowMatrix[j] = glm::mat4(0.0f);
                mSunShadowMatrix[j][3] = glm::vec4(0.5f, 0.5f, 0.0f, 1.0f);
                if (!gCubeSnapshot || mRT->shadow[j].getFBO() == sCachedShadowFBO[j])
                {
                    sCachedShadowValid[j] = false;
                }

#if !LL_WINDOWS
                native_directional_capture.clearCascade(static_cast<unsigned>(j));
#endif

                continue;
            }

            if (!gPipeline.hasRenderDebugMask(LLPipeline::RENDER_DEBUG_SHADOW_FRUSTA) && !gCubeSnapshot)
            {
                mShadowExtents[j][0] = min;
                mShadowExtents[j][1] = max;
                mShadowFrustPoints[j] = fp;
            }


            //find a good origin for shadow projection
            LLVector3 origin;

            //get a temporary view projection
            view[j] = look(camera.getOrigin(), lightDir, -up);

            if (!fp.empty())
            {
                const glm::vec3 p0 = mul_mat4_vec3(view[j], glm::vec3(fp[0]));
                min = LLVector3(p0);
                max = LLVector3(p0);
                for (U32 i = 1; i < fp.size(); ++i)
                {
                    const glm::vec3 p = mul_mat4_vec3(view[j], glm::vec3(fp[i]));
                    update_min_max(min, max, LLVector3(p));
                }
            }
            else
            {
                min.clearVec();
                max.clearVec();
            }

            LLVector3 center = (min+max)*0.5f;

            // Always use stable orthographic projection with frustum-slice minimal bounding
            // sphere and world-light texel snapping so avatar animation and camera rotation
            // never shift or rescale shadow map cascades.
            mShadowError.mV[j] = -1.f;
            mShadowFOV.mV[j] = -1.f;
            origin.clearVec();

            const F32 res_x = (F32)mRT->shadow[j].getWidth();
            const F32 res_y = (F32)mRT->shadow[j].getHeight();

            // Compute minimal bounding sphere of the 8 frustum slice corners frust[0..7].
            // Both center distance along the view axis and sphere radius depend purely on
            // camera FOV, aspect ratio, and dist[j..j+1], making them 100% invariant to
            // avatar animation, octree culling, and camera rotation.
            const LLVector3 near_c = (frust[0] + frust[1] + frust[2] + frust[3]) * 0.25f;
            const LLVector3 far_c  = (frust[4] + frust[5] + frust[6] + frust[7]) * 0.25f;
            const LLVector3 axis_v = far_c - near_c;
            const F32 axis_len_sq  = axis_v.magVecSquared();
            const F32 r_near_sq    = (frust[0] - near_c).magVecSquared();
            const F32 r_far_sq     = (frust[4] - far_c).magVecSquared();
            const F32 sphere_t     = (axis_len_sq > 1e-4f)
                ? llclamp(0.5f + (r_far_sq - r_near_sq) / (2.0f * axis_len_sq), 0.0f, 1.0f)
                : 0.5f;
            const LLVector3 frust_sphere_center = near_c + axis_v * sphere_t;

            F32 frust_radius = 0.f;
            for (U32 k = 0; k < 8; ++k)
            {
                frust_radius = llmax(frust_radius, (frust[k] - frust_sphere_center).magVec());
            }
            if (j > 0 && !gCubeSnapshot)
            {
                // Pad distant cascades by 15% so 2-frame round-robin amortization
                // remains covered during normal avatar/camera movement.
                frust_radius *= 1.15f;
            }

            const F32 quantized_span = std::ceil((frust_radius * 2.0f + 0.5f) * 2.0f) * 0.5f;
            if (!gCubeSnapshot)
            {
                sStableCascadeSpan[j] = quantized_span;
            }
            const F32 span = (!gCubeSnapshot && sStableCascadeSpan[j] > 0.f)
                ? sStableCascadeSpan[j]
                : quantized_span;
            const F32 world_texel_x = span / res_x;
            const F32 world_texel_y = span / res_y;
            if (world_texel_x > 0.0001f && world_texel_y > 0.0001f)
            {
                const glm::vec3 sphere_ls = mul_mat4_vec3(view[j], glm::vec3(frust_sphere_center));
                const F32 cam_tx = view[j][3][0];
                const F32 cam_ty = view[j][3][1];
                const F32 cam_tz = view[j][3][2];
                const F32 world_center_x = sphere_ls.x - cam_tx;
                const F32 world_center_y = sphere_ls.y - cam_ty;
                const F32 world_center_z = sphere_ls.z - cam_tz;
                const F32 world_min_x =
                    std::floor((world_center_x - span * 0.5f) / world_texel_x) * world_texel_x;
                const F32 world_min_y =
                    std::floor((world_center_y - span * 0.5f) / world_texel_y) * world_texel_y;
                min.mV[0] = world_min_x + cam_tx;
                max.mV[0] = min.mV[0] + span;
                min.mV[1] = world_min_y + cam_ty;
                max.mV[1] = min.mV[1] + span;

                const F32 base_z_half = llmax(frust_radius + 64.0f, 96.0f);
                const F32 wpf_min_z = min.mV[2] - cam_tz;
                const F32 wpf_max_z = max.mV[2] - cam_tz;
                const F32 world_min_z = llmin(
                    std::floor((world_center_z - base_z_half) / 16.0f) * 16.0f,
                    std::floor((wpf_min_z - 8.0f) / 16.0f) * 16.0f);
                const F32 world_max_z = llmax(
                    std::ceil((world_center_z + base_z_half) / 16.0f) * 16.0f,
                    std::ceil((wpf_max_z + 8.0f) / 16.0f) * 16.0f);
                min.mV[2] = world_min_z + cam_tz;
                max.mV[2] = world_max_z + cam_tz;
            }

            proj[j] = glm::ortho(min.mV[0], max.mV[0],
                                min.mV[1], max.mV[1],
                                -max.mV[2], -min.mV[2]);

            //shadow_cam.setFar(128.f);
            shadow_cam.setOriginAndLookAt(eye, up, center);

            shadow_cam.setOrigin(0,0,0);

            set_current_modelview(view[j]);
            set_current_projection(proj[j]);

            LLViewerCamera::updateFrustumPlanes(shadow_cam, false, false, true);

            //shadow_cam.ignoreAgentFrustumPlane(LLCamera::AGENT_PLANE_NEAR);
            shadow_cam.getAgentPlane(LLCamera::AGENT_PLANE_NEAR).set(shadow_near_clip);

            //translate and scale to from [-1, 1] to [0, 1]
            glm::mat4 trans(0.5f, 0.0f, 0.0f, 0.0f,
                            0.0f, 0.5f, 0.0f, 0.0f,
                            0.0f, 0.0f, 0.5f, 0.0f,
                            0.5f, 0.5f, 0.5f, 1.0f);

            set_current_modelview(view[j]);
            set_current_projection(proj[j]);

            set_last_modelview(mShadowModelview[j]);
            set_last_projection(mShadowProjection[j]);

            glm::mat4 shadowMatrix = trans * proj[j] * view[j];
            if (!gCubeSnapshot)
            {
                mShadowModelview[j] = view[j];
                mShadowProjection[j] = proj[j];
                sCachedShadowWorldMatrix[j] = shadowMatrix;
                sCachedShadowOrigin[j] = camera.getOrigin();
                sCachedShadowAtAxis[j] = camera.getAtAxis();
                sCachedShadowLightDir[j] = lightDir;
                sCachedShadowSplitNear[j] = dist[j];
                sCachedShadowSplitFar[j] = dist[j + 1];
                sCachedShadowFBO[j] = mRT->shadow[j].getFBO();
                sCachedShadowValid[j] = (sCachedShadowFBO[j] != 0u);
            }
            else if (mRT->shadow[j].getFBO() == sCachedShadowFBO[j])
            {
                sCachedShadowValid[j] = false;
            }
            mSunShadowMatrix[j] = shadowMatrix * inv_view;

            stop_glerror();

            mRT->shadow[j].bindTarget();
            mRT->shadow[j].getViewport(gGLViewport);
            mRT->shadow[j].clear();

            {
                static LLCullResult result[4];
#if !LL_WINDOWS
                std::array<float,16> shadow_gl{};
                std::memcpy(shadow_gl.data(),glm::value_ptr(mSunShadowMatrix[j]),sizeof(float)*16);
                firedodo_directional_shadow_capture::CascadeScope native_cascade(static_cast<unsigned>(j),
                    firedodo_native::treeMatrixFromOpenGL(shadow_gl));
#endif
                renderShadow(view[j], proj[j], shadow_cam, result[j], true);
            }

            mRT->shadow[j].flush();

            if (!gPipeline.hasRenderDebugMask(LLPipeline::RENDER_DEBUG_SHADOW_FRUSTA) && !gCubeSnapshot)
            {
                mShadowCamera[j+4] = shadow_cam;
            }
        }
    }

    //hack to disable projector shadows
    bool gen_shadow = RenderShadowDetail > 1;

    if (gen_shadow)
    {
        if (!gCubeSnapshot) //skip updating spot shadow maps during cubemap updates
        {
            LLTrace::CountStatHandle<>* velocity_stat = LLViewerCamera::getVelocityStat();
            F32 fade_amt = gFrameIntervalSeconds.value()
                * (F32)llmax(LLTrace::get_frame_recording().getLastRecording().getSum(*velocity_stat) / LLTrace::get_frame_recording().getLastRecording().getDuration().value(), 1.0);

            // should never happen
            llassert(mTargetShadowSpotLight[0] != mTargetShadowSpotLight[1] || mTargetShadowSpotLight[0].isNull());

            //update shadow targets
            for (U32 i = 0; i < 2; i++)
            { //for each current shadow
                LLViewerCamera::sCurCameraID = (LLViewerCamera::eCameraID)(LLViewerCamera::CAMERA_SPOT_SHADOW0 + i);

                if (mShadowSpotLight[i].notNull() &&
                    (mShadowSpotLight[i] == mTargetShadowSpotLight[0] ||
                        mShadowSpotLight[i] == mTargetShadowSpotLight[1]))
                { //keep this spotlight
                    mSpotLightFade[i] = llmin(mSpotLightFade[i] + fade_amt, 1.f);
                }
                else
                { //fade out this light
                    mSpotLightFade[i] = llmax(mSpotLightFade[i] - fade_amt, 0.f);

                    if (mSpotLightFade[i] == 0.f || mShadowSpotLight[i].isNull())
                    { //faded out, grab one of the pending spots (whichever one isn't already taken)
                        if (mTargetShadowSpotLight[0] != mShadowSpotLight[(i + 1) % 2])
                        {
                            mShadowSpotLight[i] = mTargetShadowSpotLight[0];
                        }
                        else
                        {
                            mShadowSpotLight[i] = mTargetShadowSpotLight[1];
                        }
                    }
                }
            }
        }

        // this should never happen
        llassert(mShadowSpotLight[0] != mShadowSpotLight[1] || mShadowSpotLight[0].isNull());

        static LLDrawable* sCachedSpotShadowDrawable[2] = { nullptr, nullptr };
        static U32 sCachedSpotShadowFBO[2] = { 0u, 0u };
        static LLVector3 sCachedSpotShadowOrigin[2];
        static LLVector3 sCachedSpotShadowAtAxis[2];
        static F32 sCachedSpotShadowFOV[2] = { 0.f, 0.f };
        static F32 sCachedSpotShadowFarClip[2] = { 0.f, 0.f };
        static F32 sCachedSpotShadowAspect[2] = { 0.f, 0.f };
        static glm::mat4 sCachedSpotShadowWorldMatrix[2];
        static bool sCachedSpotShadowValid[2] = { false, false };
        const bool d3d12_spot_shadow_amortize =
            FiredodoRenderBridge::getInstance().isD3D12SwapChainActive()
            && !gCubeSnapshot
            && !gSnapshot
            && !gTeleportDisplay
            && !CameraOffset
#if !LL_WINDOWS
            && !native_directional_capture.armed()
#endif
            && !hasRenderDebugMask(RENDER_DEBUG_SHADOW_FRUSTA);

        for (S32 i = 0; i < 2; i++)
        {
            set_current_modelview(saved_view);
            set_current_projection(saved_proj);

            if (mShadowSpotLight[i].isNull())
            {
                sCachedSpotShadowValid[i] = false;
                continue;
            }

            LLVOVolume* volume = mShadowSpotLight[i]->getVOVolume();

            if (!volume)
            {
                mShadowSpotLight[i] = NULL;
                sCachedSpotShadowValid[i] = false;
                continue;
            }

            LLDrawable* drawable = mShadowSpotLight[i];

            LLVector3 params = volume->getSpotLightParams();
            F32 fov = params.mV[0];

            //get agent->light space matrix (modelview)
            LLVector3 center = drawable->getPositionAgent();
            LLQuaternion quat = volume->getRenderRotation();

            //get near clip plane
            LLVector3 scale = volume->getScale();
            LLVector3 at_axis(0, 0, -scale.mV[2] * 0.5f);
            at_axis *= quat;

            LLVector3 np = center + at_axis;
            at_axis.normVec();

            //get origin that has given fov for plane np, at_axis, and given scale
            F32 dist = (scale.mV[1] * 0.5f) / tanf(fov * 0.5f);

            LLVector3 origin = np - at_axis * dist;

            LLMatrix4 mat(quat, LLVector4(origin, 1.f));

            view[i + 4] = glm::make_mat4((F32*)mat.mMatrix);

            view[i + 4] = glm::inverse(view[i + 4]);

            //get perspective matrix
            F32 near_clip = dist + 0.01f;
            F32 width = scale.mV[VX];
            F32 height = scale.mV[VY];
            F32 far_clip = dist + volume->getLightRadius() * 1.5f;

            F32 fovy = fov; // radians
            F32 aspect = width / height;

            proj[i + 4] = glm::perspective(fovy, aspect, near_clip, far_clip);

            //translate and scale to from [-1, 1] to [0, 1]
            glm::mat4 trans(0.5f, 0.0f, 0.0f, 0.0f,
                            0.0f, 0.5f, 0.0f, 0.0f,
                            0.0f, 0.0f, 0.5f, 0.0f,
                            0.5f, 0.5f, 0.5f, 1.0f);

            const U32 spot_fbo = mSpotShadow[i].getFBO();
            const bool spot_coherent =
                sCachedSpotShadowValid[i]
                && spot_fbo != 0u
                && spot_fbo == sCachedSpotShadowFBO[i]
                && drawable == sCachedSpotShadowDrawable[i]
                && (origin - sCachedSpotShadowOrigin[i]).lengthSquared() <= 0.01f
                && (at_axis * sCachedSpotShadowAtAxis[i]) >= 0.9996f
                && fabsf(fov - sCachedSpotShadowFOV[i]) <= 1e-4f
                && fabsf(far_clip - sCachedSpotShadowFarClip[i]) <= 1e-2f
                && fabsf(aspect - sCachedSpotShadowAspect[i]) <= 1e-4f;
            const bool refresh_spot_this_frame =
                ((LLFrameTimer::getFrameCount() + static_cast<U32>(i * 2)) % 4u) == 0u;

            if (!gCubeSnapshot && (!d3d12_spot_shadow_amortize || refresh_spot_this_frame || !spot_coherent)) //skip updating spot shadow maps during cubemap updates
            {
                set_current_modelview(view[i + 4]);
                set_current_projection(proj[i + 4]);

                sCachedSpotShadowWorldMatrix[i] = trans * proj[i + 4] * view[i + 4];
                mSunShadowMatrix[i + 4] = sCachedSpotShadowWorldMatrix[i] * inv_view;

                set_last_modelview(mShadowModelview[i + 4]);
                set_last_projection(mShadowProjection[i + 4]);

                mShadowModelview[i + 4] = view[i + 4];
                mShadowProjection[i + 4] = proj[i + 4];
                sCachedSpotShadowDrawable[i] = drawable;
                sCachedSpotShadowFBO[i] = spot_fbo;
                sCachedSpotShadowOrigin[i] = origin;
                sCachedSpotShadowAtAxis[i] = at_axis;
                sCachedSpotShadowFOV[i] = fov;
                sCachedSpotShadowFarClip[i] = far_clip;
                sCachedSpotShadowAspect[i] = aspect;
                sCachedSpotShadowValid[i] = (spot_fbo != 0u);

                LLCamera shadow_cam = camera;
                shadow_cam.setFar(far_clip);
                shadow_cam.setOrigin(origin);

                LLViewerCamera::updateFrustumPlanes(shadow_cam, false, false, true);

                //

                mSpotShadow[i].bindTarget();
                mSpotShadow[i].getViewport(gGLViewport);
                mSpotShadow[i].clear();

                static LLCullResult result[2];

                LLViewerCamera::sCurCameraID = (LLViewerCamera::eCameraID)(LLViewerCamera::CAMERA_SPOT_SHADOW0 + i);

                RenderSpotLight = drawable;

                {
#if !LL_WINDOWS
                    std::array<float,16> shadow_gl{};
                    std::memcpy(shadow_gl.data(),glm::value_ptr(mSunShadowMatrix[i+4]),sizeof(float)*16);
                    firedodo_directional_shadow_capture::CascadeScope native_projector(static_cast<unsigned>(i+4),
                        firedodo_native::treeMatrixFromOpenGL(shadow_gl));
#endif
                    renderShadow(view[i + 4], proj[i + 4], shadow_cam, result[i], false);
                }

                RenderSpotLight = nullptr;

                mSpotShadow[i].flush();
            }
            else if (sCachedSpotShadowValid[i])
            {
                view[i + 4] = mShadowModelview[i + 4];
                proj[i + 4] = mShadowProjection[i + 4];
                set_current_modelview(view[i + 4]);
                set_current_projection(proj[i + 4]);
                mSunShadowMatrix[i + 4] = sCachedSpotShadowWorldMatrix[i] * inv_view;
            }
            else
            {
                set_current_modelview(view[i + 4]);
                set_current_projection(proj[i + 4]);
                mSunShadowMatrix[i + 4] = trans * proj[i + 4] * view[i + 4] * inv_view;
            }
        }
    }
    else
    { //no spotlight shadows
        mShadowSpotLight[0] = mShadowSpotLight[1] = NULL;
    }


    if (!CameraOffset)
    {
        set_current_modelview(saved_view);
        set_current_projection(saved_proj);
    }
    else
    {
        set_current_modelview(view[1]);
        set_current_projection(proj[1]);
        gGL.loadMatrix(glm::value_ptr(view[1]));
        gGL.matrixMode(LLRender::MM_PROJECTION);
        gGL.loadMatrix(glm::value_ptr(proj[1]));
        gGL.matrixMode(LLRender::MM_MODELVIEW);
    }
    gGL.setColorMask(true, true);

    set_last_modelview(last_modelview);
    set_last_projection(last_projection);

    popRenderTypeMask();

    if (!skip_avatar_update)
    {
        gAgentAvatarp->updateAttachmentVisibility(gAgentCamera.getCameraMode());
    }
}

void LLPipeline::renderGroups(LLRenderPass* pass, U32 type, bool texture)
{
    for (LLCullResult::sg_iterator i = sCull->beginVisibleGroups(); i != sCull->endVisibleGroups(); ++i)
    {
        LLSpatialGroup* group = *i;
        if (!group->isDead() &&
            (!sUseOcclusion || !group->isOcclusionState(LLSpatialGroup::OCCLUDED)) &&
            gPipeline.hasRenderType(group->getSpatialPartition()->mDrawableType) &&
            group->mDrawMap.find(type) != group->mDrawMap.end())
        {
            pass->renderGroup(group,type,texture);
        }
    }
}

void LLPipeline::renderRiggedGroups(LLRenderPass* pass, U32 type, bool texture)
{
    for (LLCullResult::sg_iterator i = sCull->beginVisibleGroups(); i != sCull->endVisibleGroups(); ++i)
    {
        LLSpatialGroup* group = *i;
        if (!group->isDead() &&
            (!sUseOcclusion || !group->isOcclusionState(LLSpatialGroup::OCCLUDED)) &&
            gPipeline.hasRenderType(group->getSpatialPartition()->mDrawableType) &&
            group->mDrawMap.find(type) != group->mDrawMap.end())
        {
            pass->renderRiggedGroup(group, type, texture);
        }
    }
}

void LLPipeline::profileAvatar(LLVOAvatar* avatar, bool profile_attachments)
{
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (gGLManager.mGLVersion < 3.25f || firedodoIsNativeD3D12ZeroGlModeActive())
    { // profiling requires GL 3.3 or later
        return;
    }

    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;

    // don't continue to profile an avatar that is known to be too slow
    llassert(!avatar->isTooSlow());

    LLGLSLShader* cur_shader = LLGLSLShader::sCurBoundShaderPtr;

    mRT->deferredScreen.bindTarget();
    mRT->deferredScreen.clear();

    if (!profile_attachments)
    {
        // profile entire avatar all at once and readback asynchronously
        avatar->placeProfileQuery();

        LLTimer cpu_timer;

        generateImpostor(avatar, false, true);

        avatar->mCPURenderTime = (F32)cpu_timer.getElapsedTimeF32() * 1000.f;

        avatar->readProfileQuery(5); // allow up to 5 frames of latency
    }
    else
    {
        // profile attachments one at a time
        LLVOAvatar::attachment_map_t::iterator iter;
        LLVOAvatar::attachment_map_t::iterator begin = avatar->mAttachmentPoints.begin();
        LLVOAvatar::attachment_map_t::iterator end = avatar->mAttachmentPoints.end();

        for (iter = begin;
            iter != end;
            ++iter)
        {
            LLViewerJointAttachment* attachment = iter->second;
            for (LLViewerJointAttachment::attachedobjs_vec_t::iterator attachment_iter = attachment->mAttachedObjects.begin();
                attachment_iter != attachment->mAttachedObjects.end();
                ++attachment_iter)
            {
                LLViewerObject* attached_object = attachment_iter->get();
                if (attached_object)
                {
                    // use gDebugProgram to do the GPU queries
                    gDebugProgram.clearStats();
                    gDebugProgram.placeProfileQuery(true);

                    generateImpostor(avatar, false, true, attached_object);
                    gDebugProgram.readProfileQuery(true, true);

                    attached_object->mGPURenderTime = gDebugProgram.mTimeElapsed / 1000000.f;
                }
            }
        }
    }

    mRT->deferredScreen.flush();

    if (cur_shader)
    {
        cur_shader->bind();
    }
}

#if !LL_WINDOWS
// Certify absence of other batch routes instead of treating a supported
// system-body subset as a complete generated avatar.
template<class Pools>
static bool firedodoImpostorCullIsolated(LLCullResult& result,LLVOAvatar& avatar,
    const Pools& pools)
{
    firedodo_impostor_viewer_detail::SimpleAttachmentSetProof attachment;
    auto& sourceBridge=FiredodoRenderBridge::getInstance();
    if(!firedodo_impostor_viewer_detail::buildImpostorSourceAttachmentProof(avatar,sourceBridge,attachment) || result.beginAlphaGroups()!=result.endAlphaGroups() ||
       result.beginRiggedAlphaGroups()!=result.endRiggedAlphaGroups() ||
       result.hasOcclusionGroups()) return false;
    for(auto it=result.beginVisibleGroups();it!=result.endVisibleGroups();++it)
        if(!attachment.group(*it)) return false;
    for(auto it=result.beginDrawableGroups();it!=result.endDrawableGroups();++it)
        if(!attachment.group(*it)) return false;
    std::array<LLSpatialBridge*,2> bridges{};
    std::size_t bridgeCount=0;
    for(auto it=result.beginVisibleBridge();it!=result.endVisibleBridge();++it) {
        if(!attachment.ownsBridge(*it) || bridgeCount>=attachment.roots.count ||
           std::find(bridges.begin(),bridges.begin()+bridgeCount,*it)!=bridges.begin()+bridgeCount) return false;
        bridges[bridgeCount++]=*it;
    }
    if(bridgeCount!=attachment.roots.count) return false;
    std::size_t visible=0,visibleAttachment=0;
    std::array<LLDrawable*,2> attachmentDrawables{};
    for(auto it=result.beginVisibleList();it!=result.endVisibleList();++it)
    {
        if(*it==avatar.mDrawable.get()) ++visible;
        else if(attachment.ownsDrawable(*it)) {
            if(visibleAttachment>=attachment.roots.count ||
               std::find(attachmentDrawables.begin(),attachmentDrawables.begin()+visibleAttachment,*it)!=
                   attachmentDrawables.begin()+visibleAttachment) return false;
            attachmentDrawables[visibleAttachment++]=*it;
        }
        else return false;
    }
    if(visible!=1) return false;
    std::vector<LLDrawInfo*> simple;
    for(U32 pass=0;pass<LLRenderPass::NUM_RENDER_TYPES;++pass)
        for(auto it=result.beginRenderMap(pass);it!=result.endRenderMap(pass);++it) {
            const auto* owned=attachment.find(*it);
            if(!owned || pass!=(owned->alphaMask?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE) ||
               std::find(simple.begin(),simple.end(),*it)!=simple.end()) return false;
            simple.push_back(*it);
        }
    if(simple.size()!=attachment.draws.size()) return false;
    // GLTF scene-manager dispatch does not depend on the normal cull maps.
    for(const auto& object:LL::GLTFSceneManager::instance().mObjects)
        if(object && !object->isDead() && object->mGLTFAsset) return false;
    bool targetPool=false;
    for(auto* pool:pools)
    {
        if(!pool || !pool->isFacePool()) continue;
        auto* faces=dynamic_cast<LLFacePool*>(pool);
        if(!faces) return false;
        if(pool->getType()!=LLDrawPool::POOL_AVATAR)
        {
            if(!faces->mDrawFace.empty()) return false;
            continue;
        }
        if(faces->mDrawFace.empty()) continue;
        if(pool->getSkipRenderFlag()) return false;
        for(const auto* face:faces->mDrawFace)
            if(!face || face->getViewerObject()!=&avatar) return false;
        targetPool=true;
    }
    return targetPool;
}

static bool firedodoImpostorClearProof(U32 width,U32 height)
{
    if(firedodoIsNativeD3D12ZeroGlModeActive() || !glGetBooleani_v || !glIsEnabledi) return false;
    double clearDepth=0; GLfloat clear[4]={}; GLboolean depthWrite=GL_FALSE;
    glGetDoublev(GL_DEPTH_CLEAR_VALUE,&clearDepth); glGetFloatv(GL_COLOR_CLEAR_VALUE,clear);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&depthWrite);
    for(unsigned plane=0;plane<3;++plane)
    {
        GLboolean mask[4]={}; glGetBooleani_v(GL_COLOR_WRITEMASK,plane,mask);
        for(auto value:mask) if(value!=GL_TRUE) return false;
    }
    if(glIsEnabledi(GL_SCISSOR_TEST,0))
    {
        GLint box[4]={}; glGetIntegerv(GL_SCISSOR_BOX,box);
        if(box[0]>0 || box[1]>0 || box[2]<0 || box[3]<0 ||
            std::int64_t(box[0])+box[2]<width || std::int64_t(box[1])+box[3]<height) return false;
    }
    return glGetError()==GL_NO_ERROR && clearDepth==1.0 && depthWrite==GL_TRUE &&
        clear[0]==0.f && clear[1]==0.f && clear[2]==0.f && clear[3]==0.f;
}

static bool firedodoImpostorMaskProof(U32 width,U32 height)
{
    if(firedodoIsNativeD3D12ZeroGlModeActive() || gDebugProgram.mProgramObject >= 0x40000000u ||
       !glGetBooleani_v || !glIsEnabledi) return false;
    GLint program=0,function=0,front=0,face=0,polygon[2]={};
    GLboolean write=GL_TRUE,mask[4]={}; double range[2]={};
    glGetIntegerv(GL_CURRENT_PROGRAM,&program); glGetIntegerv(GL_DEPTH_FUNC,&function);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&write); glGetBooleani_v(GL_COLOR_WRITEMASK,0,mask);
    glGetDoublev(GL_DEPTH_RANGE,range); glGetIntegerv(GL_FRONT_FACE,&front); glGetIntegerv(GL_CULL_FACE_MODE,&face);
    glGetIntegerv(GL_POLYGON_MODE,polygon);
    GLint profile=0; glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
    if(profile&GL_CONTEXT_CORE_PROFILE_BIT) polygon[1]=polygon[0];
    if(!glIsEnabled(GL_DEPTH_TEST) || glIsEnabledi(GL_BLEND,0) || glIsEnabled(GL_STENCIL_TEST) ||
       glIsEnabled(GL_COLOR_LOGIC_OP) || glIsEnabled(GL_POLYGON_OFFSET_FILL) ||
       glIsEnabled(GL_DEPTH_CLAMP) || glIsEnabled(GL_RASTERIZER_DISCARD)) return false;
    if(glClipControl)
    {
        GLint origin=0,mode=0; glGetIntegerv(GL_CLIP_ORIGIN,&origin); glGetIntegerv(GL_CLIP_DEPTH_MODE,&mode);
        if(origin!=GL_LOWER_LEFT || mode!=GL_NEGATIVE_ONE_TO_ONE) return false;
    }
    if(glIsEnabledi(GL_SCISSOR_TEST,0))
    {
        GLint box[4]={}; glGetIntegerv(GL_SCISSOR_BOX,box);
        if(box[0]>0 || box[1]>0 || box[2]<0 || box[3]<0 ||
           std::int64_t(box[0])+box[2]<width || std::int64_t(box[1])+box[3]<height) return false;
    }
    const GLint transform=glGetUniformLocation(gDebugProgram.mProgramObject,"modelview_projection_matrix");
    const GLint color=glGetUniformLocation(gDebugProgram.mProgramObject,"color");
    if(transform<0 || color<0) return false;
    std::array<float,16> matrix{}; std::array<float,4> rgba{};
    glGetUniformfv(gDebugProgram.mProgramObject,transform,matrix.data());
    glGetUniformfv(gDebugProgram.mProgramObject,color,rgba.data());
    for(unsigned i=0;i<16;++i) if(matrix[i]!=(i%5==0?1.f:0.f)) return false;
    if(rgba[3]!=1.f) return false;
    if(glIsEnabled(GL_CULL_FACE) && !((face==GL_BACK && front==GL_CCW) || (face==GL_FRONT && front==GL_CW))) return false;
    for(unsigned plane=0;plane<8;++plane) if(glIsEnabled(GL_CLIP_DISTANCE0+plane)) return false;
    return glGetError()==GL_NO_ERROR && static_cast<GLuint>(program)==gDebugProgram.mProgramObject &&
        function==GL_GREATER && write==GL_FALSE && !mask[0] && !mask[1] && !mask[2] && mask[3] &&
        range[0]==0 && range[1]==1 && polygon[0]==GL_FILL && polygon[1]==GL_FILL;
}
#endif

static thread_local FiredodoMorphFullbrightPreviewProof* sMorphFullbrightPreviewProof = nullptr;
static thread_local FiredodoMorphFullbrightPreviewProof* sMorphFullbrightMaskPreviewProof = nullptr;
static thread_local FiredodoMorphFullbrightRiggedMaskPreviewProof* sMorphFullbrightRiggedMaskPreviewProof = nullptr;

FiredodoMorphFullbrightPreviewProof* firedodoExchangeMorphFullbrightPreviewProofForTest(
    FiredodoMorphFullbrightPreviewProof* proof) noexcept
{
    auto* previous = sMorphFullbrightPreviewProof;
    sMorphFullbrightPreviewProof = proof;
    return previous;
}

FiredodoMorphFullbrightPreviewProof* firedodoExchangeMorphFullbrightMaskPreviewProofForTest(
    FiredodoMorphFullbrightPreviewProof* proof) noexcept
{
    auto* previous = sMorphFullbrightMaskPreviewProof;
    sMorphFullbrightMaskPreviewProof = proof;
    return previous;
}

FiredodoMorphFullbrightRiggedMaskPreviewProof* firedodoExchangeMorphFullbrightRiggedMaskPreviewProofForTest(
    FiredodoMorphFullbrightRiggedMaskPreviewProof* proof) noexcept
{
    auto* previous = sMorphFullbrightRiggedMaskPreviewProof;
    sMorphFullbrightRiggedMaskPreviewProof = proof;
    return previous;
}

void LLPipeline::generateImpostor(LLVOAvatar* avatar, bool preview_avatar, bool for_profile, LLViewerObject* specific_attachment)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_PIPELINE;
    LL_PROFILE_GPU_ZONE("generateImpostor");
    LLGLState::checkStates();

    firedodo_native::beginImpostorContactDepthGeneration(!preview_avatar && !for_profile && !specific_attachment);
    static LLCullResult result;
    result.clear();
    grabReferences(result);

    // Revoke even a failed ordinary regeneration before drawable/source checks.
    // This CPU observation is independent of the later main-scene capture arm.
    if(avatar && !avatar->isDead() && !preview_avatar && !for_profile && !specific_attachment)
        FiredodoRenderBridge::getInstance().noteNativeImpostorGeneration(avatar->getID(),avatar);
    if (!avatar || avatar->isDead() || !avatar->mDrawable)
    {
        LL_WARNS_ONCE("AvatarRenderPipeline") << "Avatar is " << (avatar ? "not drawable" : "null") << LL_ENDL;
        return;
    }
    LL_DEBUGS_ONCE("AvatarRenderPipeline") << "Avatar " << avatar->getID() << " is drawable" << LL_ENDL;

    assertInitialized();

    // previews can't be muted or impostered
    bool visually_muted = !for_profile && !preview_avatar && avatar->isVisuallyMuted();
    LL_DEBUGS_ONCE("AvatarRenderPipeline") << "Avatar " << avatar->getID()
                              << " is " << ( visually_muted ? "" : "not ") << "visually muted"
                              << LL_ENDL;
    bool too_complex = !for_profile && !preview_avatar && avatar->isTooComplex();
    LL_DEBUGS_ONCE("AvatarRenderPipeline") << "Avatar " << avatar->getID()
                              << " is " << ( too_complex ? "" : "not ") << "too complex"
                              << LL_ENDL;
    // <FS> FIRE-34340-2 RLV silhouettes need full avatar geometry, not jelly-doll-only
    bool rlv_silhouette = !for_profile && !preview_avatar && avatar->isRlvSilhouette();
    // </FS>

    pushRenderTypeMask();

    if (visually_muted || too_complex)
    {
        // only show jelly doll geometry
        andRenderTypeMask(LLPipeline::RENDER_TYPE_AVATAR,
                            LLPipeline::RENDER_TYPE_CONTROL_AV,
                            END_RENDER_TYPES);
    }
    else
    {
        //hide world geometry
        clearRenderTypeMask(
            RENDER_TYPE_SKY,
            RENDER_TYPE_WL_SKY,
            RENDER_TYPE_TERRAIN,
            RENDER_TYPE_GRASS,
            RENDER_TYPE_CONTROL_AV, // Animesh
            RENDER_TYPE_TREE,
            RENDER_TYPE_VOIDWATER,
            RENDER_TYPE_WATER,
            RENDER_TYPE_ALPHA_PRE_WATER,
            RENDER_TYPE_PASS_GRASS,
            RENDER_TYPE_HUD,
            RENDER_TYPE_PARTICLES,
            RENDER_TYPE_CLOUDS,
            RENDER_TYPE_HUD_PARTICLES,
            END_RENDER_TYPES
         );
    }

    if (specific_attachment && specific_attachment->isHUDAttachment())
    { //enable HUD rendering
        setRenderTypeMask(RENDER_TYPE_HUD, END_RENDER_TYPES);
    }

    S32 occlusion = sUseOcclusion;
    sUseOcclusion = 0;

    sReflectionRender = ! sRenderDeferred;

    sShadowRender = true;
    sImpostorRender = true;

    LLViewerCamera* viewer_camera = LLViewerCamera::getInstance();

#if LL_WINDOWS
    extern bool firedodoIsNativeRtt3DPreviewActive() noexcept;
    extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
    const bool nativePreviewVisibility = preview_avatar && for_profile && !specific_attachment &&
        firedodoIsNativeD3D12ZeroGlModeActive() && firedodoIsNativeRtt3DPreviewActive();
    const bool morphFullbrightScope = nativePreviewVisibility && firedodoIsNativeD3D12FullCutoverActive() &&
        firedodoIsNativeD3D12UiPassScopeActive() &&
        LLRenderTarget::getCurrentBoundTarget() == &mPreviewScreen && sRenderDeferred && !gSnapshot &&
        !gCubeSnapshot && !sRenderingHUDs && !gUseWireframe && !LLDrawPoolAlpha::sShowDebugAlpha &&
        !LLDrawPoolAlpha::sShowDebugAlphaRigged && !mHeroProbeManager.isRenderingPlanarMirror();
    static const bool testLegacyMorphVisibility = profileWorldCullRequested() && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_MORPH_VISIBILITY");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    const bool useExplicitPreviewResult = nativePreviewVisibility && !testLegacyMorphVisibility;
    const bool observePreviewVisibility = nativePreviewVisibility && profileWorldCullRequested();
#else
    constexpr bool morphFullbrightScope = false;
    constexpr bool useExplicitPreviewResult = false;
    constexpr bool observePreviewVisibility = false;
#endif
    WorldCullVisits previewVisits;
    {
        const ScopedWorldCullVisits observe(observePreviewVisibility ? &previewVisits : nullptr);
        const auto markPreviewVisible = [&](LLDrawable* drawable) {
            if (useExplicitPreviewResult)
            {
                markVisible(drawable, *viewer_camera, result);
            }
            else
            {
                markVisible(drawable, *viewer_camera);
            }
        };
        markPreviewVisible(avatar->mDrawable);

        if (preview_avatar)
        {
            // Only show rigged attachments for preview
            // For the sake of performance and so that static
            // objects won't obstruct previewing changes
            LLVOAvatar::attachment_map_t::iterator iter;
            for (iter = avatar->mAttachmentPoints.begin();
                iter != avatar->mAttachmentPoints.end();
                ++iter)
            {
                LLViewerJointAttachment *attachment = iter->second;
                for (LLViewerJointAttachment::attachedobjs_vec_t::iterator attachment_iter = attachment->mAttachedObjects.begin();
                    attachment_iter != attachment->mAttachedObjects.end();
                    ++attachment_iter)
                {
                    LLViewerObject* attached_object = attachment_iter->get();
                    // <FS:Ansariel> FIRE-31966: Some mesh bodies/objects don't show in shape editor previews -> show everything but animesh
                    //if (attached_object)
                    //{
                    //    if (attached_object->isRiggedMesh())
                    //    {
                    //        markVisible(attached_object->mDrawable->getSpatialBridge(), *viewer_camera);
                    //    }
                    //    else
                    //    {
                    //        // sometimes object is a linkset and rigged mesh is a child
                    //        LLViewerObject::const_child_list_t& child_list = attached_object->getChildren();
                    //        for (LLViewerObject::child_list_t::const_iterator iter = child_list.begin();
                    //            iter != child_list.end(); iter++)
                    //        {
                    //            LLViewerObject* child = *iter;
                    //            if (child->isRiggedMesh())
                    //            {
                    //                markVisible(attached_object->mDrawable->getSpatialBridge(), *viewer_camera);
                    //                break;
                    //            }
                    //        }
                    //    }
                    //}
                    if (attached_object && !attached_object->getControlAvatar())
                    {
                        markPreviewVisible(attached_object->mDrawable->getSpatialBridge());
                    }
                    // </FS:Ansariel>
                }
            }
        }
        else
        {
            if (specific_attachment)
            {
                markVisible(specific_attachment->mDrawable->getSpatialBridge(), *viewer_camera);
            }
            else
            {
                LLVOAvatar::attachment_map_t::iterator iter;
                LLVOAvatar::attachment_map_t::iterator begin = avatar->mAttachmentPoints.begin();
                LLVOAvatar::attachment_map_t::iterator end = avatar->mAttachmentPoints.end();

                for (iter = begin;
                    iter != end;
                    ++iter)
                {
                    LLViewerJointAttachment* attachment = iter->second;
                    for (LLViewerJointAttachment::attachedobjs_vec_t::iterator attachment_iter = attachment->mAttachedObjects.begin();
                        attachment_iter != attachment->mAttachedObjects.end();
                        ++attachment_iter)
                    {
                        LLViewerObject* attached_object = attachment_iter->get();
                        if (attached_object)
                        {
                            markVisible(attached_object->mDrawable->getSpatialBridge(), *viewer_camera);
                        }
                    }
                }
            }
        }
    }

    if (observePreviewVisibility)
    {
        U64 digest = kWorldCullDigestOffset;
        const auto visibleDrawables = appendWorldCullDrawables(digest, 1u, result.beginVisibleList(), result.endVisibleList());
        const auto avatars = std::count(result.beginVisibleList(), result.endVisibleList(), avatar->mDrawable.get());
        const auto visibleBridges = countWorldCullEntries(result.beginVisibleBridge(), result.endVisibleBridge());
        LLSpatialBridge* singleBridge = visibleBridges == 1u ? *result.beginVisibleBridge() : nullptr;
        U32 singleAttachmentId = 0u;
        for (auto bridge = result.beginVisibleBridge(); bridge != result.endVisibleBridge(); ++bridge)
        {
            LLDrawable* root = *bridge ? (*bridge)->mDrawable : nullptr;
            appendWorldCullDigestValue(digest, 2u);
            appendWorldCullDrawable(digest, root);
            if (singleBridge && root && root->getVObj())
            {
                singleAttachmentId = root->getVObj()->getLocalID();
            }
        }
        const auto drawableGroups = appendWorldCullGroups(digest, 3u, result.beginDrawableGroups(), result.endDrawableGroups());
        const auto visibleGroups = appendWorldCullGroups(digest, 4u, result.beginVisibleGroups(), result.endVisibleGroups());
        const auto fromAttachment = [singleBridge](LLSpatialGroup* group) {
            return singleBridge && group && !group->isDead() &&
                group->getSpatialPartition() == singleBridge->asPartition();
        };
        const auto attachmentGroups = std::count_if(result.beginDrawableGroups(), result.endDrawableGroups(), fromAttachment) +
            std::count_if(result.beginVisibleGroups(), result.endVisibleGroups(), fromAttachment);
        LL_INFOS("Firedodo") << "D3D12MorphVisibility v=1 fields=viewerFrame,explicitDrawVisits,legacyDrawVisits,"
            "explicitNestedVisits,legacyNestedVisits,visibleDrawables,avatars,visibleBridges,drawableGroups,visibleGroups,"
            "attachmentLocalId,attachmentGroups,orderedDigest rows="
            << LLFrameTimer::getFrameCount() << ',' << previewVisits.explicitDrawVisits << ',' << previewVisits.legacyDrawVisits
            << ',' << previewVisits.explicitVisits << ',' << previewVisits.legacyVisits << ',' << visibleDrawables
            << ',' << avatars << ',' << visibleBridges << ',' << drawableGroups << ',' << visibleGroups
            << ',' << singleAttachmentId << ',' << attachmentGroups << ',' << digest << LL_ENDL;
    }

    FiredodoMorphFullbrightPreviewInputs morphFullbright;
    if (morphFullbrightScope)
    {
        const auto ownsMorphPass = [&](U32 pass, FiredodoMorphFullbrightPreviewProof* proof) {
            const bool forceLegacy = proof && proof->forceLegacy;
            if (proof)
            {
                *proof = {};
                proof->forceLegacy = forceLegacy;
                proof->viewerFrame = LLFrameTimer::getFrameCount();
            }
            return !forceLegacy && result.getRenderMapSize(pass) == 0u;
        };
        morphFullbright.proof = sMorphFullbrightPreviewProof;
        morphFullbright.maskProof = sMorphFullbrightMaskPreviewProof;
        morphFullbright.owns = ownsMorphPass(LLRenderPass::PASS_FULLBRIGHT, morphFullbright.proof);
        morphFullbright.ownsMask = ownsMorphPass(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK, morphFullbright.maskProof);
        auto* riggedProof = sMorphFullbrightRiggedMaskPreviewProof;
        morphFullbright.riggedMaskProof = riggedProof;
        if (riggedProof)
        {
            const bool forceLegacy = riggedProof->route.forceLegacy;
            const auto* watchedTexture = riggedProof->watchedTexture;
            const auto* watchedAvatar = riggedProof->watchedAvatar;
            *riggedProof = {};
            riggedProof->route.forceLegacy = forceLegacy;
            riggedProof->watchedTexture = watchedTexture;
            riggedProof->watchedAvatar = watchedAvatar;
        }
        morphFullbright.ownsRiggedMask = ownsMorphPass(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED,
            riggedProof ? &riggedProof->route : nullptr);
    }
    auto* const morphInputs = morphFullbrightScope ? &morphFullbright : nullptr;
    stateSort(*LLViewerCamera::getInstance(), result, nullptr, nullptr, morphInputs);

    LLCamera camera = *viewer_camera;
    LLVector2 tdim;
    U32 resY = 0;
    U32 resX = 0;
    bool nativeSelfSourceFit = false;
    F32 nativeSelfSourceNear = 1.f;

    if (!preview_avatar)
    {
        const LLVector4a* ext = avatar->mDrawable->getSpatialExtents();
        LLVector3 pos(avatar->getRenderPosition()+avatar->getImpostorOffset());

        camera.lookAt(viewer_camera->getOrigin(), pos, viewer_camera->getUpAxis());

        LLVector4a half_height;
        half_height.setSub(ext[1], ext[0]);
        half_height.mul(0.5f);

        LLVector4a left;
        left.load3(camera.getLeftAxis().mV);
        left.mul(left);
        llassert(left.dot3(left).getF32() > F_APPROXIMATELY_ZERO);
        left.normalize3fast();

        LLVector4a up;
        up.load3(camera.getUpAxis().mV);
        up.mul(up);
        llassert(up.dot3(up).getF32() > F_APPROXIMATELY_ZERO);
        up.normalize3fast();

        tdim.mV[0] = fabsf(half_height.dot3(left).getF32());
        tdim.mV[1] = fabsf(half_height.dot3(up).getF32());

        F32 ogl_mat[16];
        camera.getOpenGLTransform(ogl_mat);
        glm::mat4 mat = glm::make_mat4((GLfloat*) OGL_TO_CFR_ROTATION) * glm::make_mat4(ogl_mat);
        F32 distance = (pos-camera.getOrigin()).length();
        auto& nativeBridge = FiredodoRenderBridge::getInstance();
        if (!for_profile && !specific_attachment && nativeBridge.nativeImpostorSelfSceneSourceActive(avatar->getID(),avatar))
        {
            // Joint translations plus the stock fixed padding can omit tall
            // morphed system hair. Cached avatar bounds can also omit a newly
            // attached or oversized prim. Fit the actual source camera to the
            // explicit union of body, posed hair and both certified roots.
            LLVector3 minimum(ext[0].getF32ptr()), maximum(ext[1].getF32ptr());
            LLVector3 hairMinimum, hairMaximum;
            U32 hairVertices = 0;
            const char* hairDiagnostic = nullptr;
            const bool hairBounded = avatar->getNativeImpostorHairBounds(LLMatrix4(glm::value_ptr(mat)),
                hairMinimum,hairMaximum,hairVertices,&hairDiagnostic);
            if (hairBounded)
            {
                for (unsigned axis=0;axis<3;++axis)
                {
                    minimum.mV[axis] = llmin(minimum.mV[axis],hairMinimum.mV[axis]);
                    maximum.mV[axis] = llmax(maximum.mV[axis],hairMaximum.mV[axis]);
                }
            }
            FiredodoImpostorSimpleAttachmentRoots sourceRoots;
            firedodo_impostor_viewer_detail::SimpleAttachmentSetProof sourceAttachments;
            std::array<firedodo_native::ImpostorSourceBounds,2> attachmentBounds{};
            const char* attachmentDiagnostic=nullptr;
            const bool attachmentsBounded=[&]() {
                const auto reject=[&](const char* reason) { attachmentDiagnostic=reason; return false; };
                try {
                if(!nativeBridge.nativeImpostorSelfSceneSourceAttachments(avatar->getID(),avatar,sourceRoots))
                    return reject("self-scene-source-attachment-stamp-unavailable");
                if(!firedodo_impostor_viewer_detail::buildImpostorSourceAttachmentProof(*avatar,nativeBridge,sourceAttachments) || !sourceAttachments.owner(*avatar) ||
                   !sameFiredodoImpostorSimpleAttachmentRoots(sourceAttachments.roots,sourceRoots))
                    return reject("self-scene-source-attachment-owner-or-face-proof");
                for(std::size_t at=0;at<sourceRoots.count;++at) {
                    const auto& proof=sourceAttachments.proofs[at];
                    auto* bridge=proof.bridge;
                    if(proof.root!=sourceRoots.roots[at] || proof.id!=sourceRoots.ids[at] ||
                       !proof.drawable || !bridge || bridge->isDead() || bridge->mDrawable!=proof.drawable ||
                       !bridge->mOctree || !bridge->mOctree->getListener(0) || !proof.drawable->getXform())
                        return reject("self-scene-source-attachment-bridge-unavailable");
                    const auto& world=proof.drawable->getXform()->getWorldMatrix();
                    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
                        if(!std::isfinite(world.mMatrix[row][column]))
                            return reject("self-scene-source-attachment-world-matrix-invalid");
                    // This standard CPU update applies the root's current
                    // world transform to its rebound local octree bounds. Its
                    // result is in the same agent coordinates as avatar/hair;
                    // it does not use the avatar's cached radius or span cap.
                    bridge->updateSpatialExtents();
                    const auto* current=bridge->getSpatialExtents();
                    if(!current) return reject("self-scene-source-attachment-world-bounds-unavailable");
                    for(unsigned axis=0;axis<3;++axis) {
                        attachmentBounds[at].minimum[axis]=current[0].getF32ptr()[axis];
                        attachmentBounds[at].maximum[axis]=current[1].getF32ptr()[axis];
                    }
                    if(!attachmentBounds[at].valid())
                        return reject("self-scene-source-attachment-world-bounds-invalid");
                    for(const auto& draw:proof.draws) if(!proof.matches(draw))
                        return reject("self-scene-source-attachment-face-proof-changed");
                }
                FiredodoImpostorSimpleAttachmentRoots current;
                if(!sourceAttachments.owner(*avatar) ||
                   !nativeBridge.nativeImpostorSelfSceneSourceAttachments(avatar->getID(),avatar,current) ||
                   !sameFiredodoImpostorSimpleAttachmentRoots(current,sourceRoots))
                    return reject("self-scene-source-attachment-stamp-changed-during-bounds");
                return true;
                } catch(...) {
                    return reject("self-scene-source-attachment-bounds-observation-exception");
                }
            }();
            const firedodo_native::ImpostorSourceBounds bodyAndHair{
                {{minimum.mV[0],minimum.mV[1],minimum.mV[2]}},
                {{maximum.mV[0],maximum.mV[1],maximum.mV[2]}}};
            firedodo_native::ImpostorSourceBounds sourceBounds;
            const bool worldBounded=hairBounded && attachmentsBounded &&
                firedodo_native::mergeImpostorSourceBounds(bodyAndHair,attachmentBounds.data(),sourceRoots.count,sourceBounds);
            std::array<std::array<float,3>,8> eyeCorners{};
            float minimumEyeDepth = std::numeric_limits<float>::infinity();
            float maximumEyeDepth = -std::numeric_limits<float>::infinity();
            for (unsigned corner=0;worldBounded && corner<8;++corner)
            {
                const glm::vec4 eye = mat * glm::vec4(
                    corner&1?sourceBounds.maximum[0]:sourceBounds.minimum[0],
                    corner&2?sourceBounds.maximum[1]:sourceBounds.minimum[1],
                    corner&4?sourceBounds.maximum[2]:sourceBounds.minimum[2],1.f);
                eyeCorners[corner] = {{eye.x,eye.y,eye.z}};
                minimumEyeDepth = llmin(minimumEyeDepth,-eye.z);
                maximumEyeDepth = llmax(maximumEyeDepth,-eye.z);
            }
            // A near-plane at one metre can cut a close self avatar even when
            // every bound is in front of the eye. Put it between eye and bounds.
            const float fittedNear = std::isfinite(minimumEyeDepth) && minimumEyeDepth>0.f?
                llmin(1.f,minimumEyeDepth*.5f):1.f;
            firedodo_native::ImpostorSourceFrustumFit fit;
            const bool bounded = worldBounded && firedodo_native::fitImpostorSourceFrustum(eyeCorners,distance,
                {{tdim.mV[0],tdim.mV[1]}},512,512,fittedNear,256.f,fit);
            if (bounded)
            {
                tdim.mV[0] = fit.halfDimensions[0]; tdim.mV[1] = fit.halfDimensions[1];
                nativeSelfSourceFit = true;
                nativeSelfSourceNear = fittedNear;
                LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorSourceBounds PASS frame=" << LLFrameTimer::getFrameCount()
                    << " hairVertices=" << hairVertices << " attachmentRoots=" << sourceRoots.count
                    << " attachmentBounds=" << attachmentsBounded << " oldNdcMax=" << fit.oldNdcMax[0] << "," << fit.oldNdcMax[1]
                    << " fittedNdcMax=" << fit.newNdcMax[0] << "," << fit.newNdcMax[1]
                    << " sourceNear=" << fittedNear << " minimumEyeDepth=" << minimumEyeDepth
                    << " maximumEyeDepth=" << maximumEyeDepth
                    << " extent=512x512 guardTexels=1 scope=explicit-self-source" << LL_ENDL;
            }
            else
            {
                const char* reason = !hairBounded?(hairDiagnostic?hairDiagnostic:"self-scene-source-hair-bounds-unavailable"):
                    !attachmentsBounded?(attachmentDiagnostic?attachmentDiagnostic:"self-scene-source-attachment-bounds-unavailable"):
                    !worldBounded?"self-scene-source-world-bounds-invalid":
                    minimumEyeDepth<=0.f?"self-scene-source-bounds-cross-camera":
                    maximumEyeDepth>=256.f?"self-scene-source-bounds-beyond-far-plane":
                    "self-scene-source-perspective-bounds-invalid";
                LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorSourceBounds FAIL frame=" << LLFrameTimer::getFrameCount()
                    << " hairBounded=" << hairBounded << " hairVertices=" << hairVertices
                    << " attachmentRoots=" << sourceRoots.count << " attachmentBounds=" << attachmentsBounded
                    << " centerDistance=" << distance << " minimumEyeDepth=" << minimumEyeDepth
                    << " maximumEyeDepth=" << maximumEyeDepth << " sourceNear=" << fittedNear
                    << " inheritedHalf=" << tdim.mV[0] << "," << tdim.mV[1] << " reason=" << reason << LL_ENDL;
                nativeBridge.cancelNativeImpostorSelfSceneRequest(reason);
                nativeBridge.disarmNativeImpostorCapture();
                // No source target or projection/modelview stack has been
                // allocated/pushed yet. Restore the outer source scope and
                // leave the ordinary viewer free to keep its normal route.
                avatar->mNeedsImpostorUpdate=true;
                sUseOcclusion=occlusion;
                sReflectionRender=false;
                sImpostorRender=false;
                sShadowRender=false;
                popRenderTypeMask();
                LLVertexBuffer::unbind();
                LLGLState::checkStates();
                return;
            }
        }

        gGL.matrixMode(LLRender::MM_PROJECTION);
        gGL.pushMatrix();

        F32 fov = atanf(tdim.mV[1]/distance)*2.f*RAD_TO_DEG;
        F32 aspect = tdim.mV[0]/tdim.mV[1];
        glm::mat4 persp = glm::perspective(glm::radians(fov), aspect, nativeSelfSourceNear, 256.f);
        set_current_projection(persp);
        gGL.loadMatrix(glm::value_ptr(persp));

        gGL.matrixMode(LLRender::MM_MODELVIEW);
        gGL.pushMatrix();

        gGL.loadMatrix(glm::value_ptr(mat));
        set_current_modelview(mat);

#if !LL_WINDOWS
        if (!firedodoIsNativeD3D12ZeroGlModeActive() && !firedodoIsNativeD3D12UiPassScopeActive())
        {
            glClearColor(0.0f,0.0f,0.0f,0.0f);
        }
#endif
        gGL.setColorMask(true, true);

        // get the number of pixels per angle
        F32 pa = gViewerWindow->getWindowHeightRaw() / (RAD_TO_DEG * viewer_camera->getView());

        //get resolution based on angle width and height of impostor (double desired resolution to prevent aliasing)
        resY = llmin(nhpo2((U32) (fov*pa)), (U32) 512);
        resX = llmin(nhpo2((U32) (atanf(tdim.mV[0]/distance)*2.f*RAD_TO_DEG*pa)), (U32) 512);
        // The explicit self diagnostic uses the existing maximum atlas extent
        // so the angular fit's one-texel border has an exact resolution.
        if (nativeSelfSourceFit) resX = resY = 512;

        if (!for_profile)
        {
            if (!avatar->mImpostor.isComplete())
            {
                avatar->mImpostor.allocate(resX, resY, GL_RGBA, true);

                if (LLPipeline::sRenderDeferred)
                {
                    addDeferredAttachments(avatar->mImpostor, true);
                }

                gGL.getTexUnit(0)->bind(&avatar->mImpostor);
                gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_POINT);
                gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
            }
            else if (resX != avatar->mImpostor.getWidth() || resY != avatar->mImpostor.getHeight())
            {
                avatar->mImpostor.resize(resX, resY);
            }

            avatar->mImpostor.bindTarget();
        }
    }

#if !LL_WINDOWS
    bool nativeImpostorMaskComplete=false;
#endif
    F32 old_alpha = LLDrawPoolAvatar::sMinimumAlpha;

    if (visually_muted || too_complex)
    { //disable alpha masking for muted avatars (get whole skin silhouette)
        LLDrawPoolAvatar::sMinimumAlpha = 0.f;
    }

    if (preview_avatar || for_profile)
    {
        // previews and profiles don't care about imposters
        renderGeomDeferred(camera);
        renderGeomPostDeferred(camera, nullptr, nullptr, nullptr, morphInputs);
    }
    else
    {
        avatar->mImpostor.clear();
#if !LL_WINDOWS
        if(!specific_attachment)
        {
            auto& bridge=FiredodoRenderBridge::getInstance();
            if(auto* capture=bridge.nativeImpostorCaptureContext())
            {
                firedodo_native::ImpostorIdentity identity;
                firedodo_native::ImpostorCacheReuseStamp stamp;
                if(bridge.nativeImpostorTicket(avatar->getID(),avatar,identity,stamp) &&
                   bridge.beginNativeImpostorSourceCapture(avatar->getID(),avatar))
                {
                    bool cullIsolated=firedodoImpostorCullIsolated(result,*avatar,mPools);
                    if(!cullIsolated && bridge.nativeImpostorContinuousSourceActive(avatar->getID(),avatar))
                    {
                        FiredodoImpostorMeshAttachmentSet attachments;
                        firedodo_impostor_viewer_detail::MeshAttachmentSetProof mesh;
                        bool customGltfEmpty=true;
                        for(const auto& object:LL::GLTFSceneManager::instance().mObjects)
                            if(object && !object->isDead() && object->mGLTFAsset) customGltfEmpty=false;
                        cullIsolated=firedodoImpostorMeshAttachmentsPolicy(*avatar,attachments) &&
                            mesh.build(*avatar,attachments,result) &&
                            mesh.isolated(result,*avatar,mPools,customGltfEmpty);
                        if(!cullIsolated && avatar->mImpostor.getNumTextures()==4) {
                            FiredodoImpostorMaterialAttachmentSet materialAttachments;
                            firedodo_impostor_viewer_detail::MaterialAttachmentSetProof material;
                            cullIsolated=firedodoImpostorMaterialAttachmentsPolicy(*avatar,materialAttachments) &&
                                material.build(*avatar,materialAttachments,result) &&
                                material.isolated(result,*avatar,mPools,customGltfEmpty);
                        }
                    }
                    const bool clearComplete=firedodoImpostorClearProof(resX,resY);
                    if(!bridge.nativeImpostorContinuousSourceActive(avatar->getID(),avatar))
                    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorCapture PREFLIGHT frame=" << LLFrameTimer::getFrameCount()
                        << " cullIsolated=" << cullIsolated << " clearComplete=" << clearComplete
                        << " sourceColorPlanes=" << avatar->mImpostor.getNumTextures() << LL_ENDL;
                    firedodoBeginImpostorViewerCapture(avatar,identity,stamp,LLFrameTimer::getFrameCount(),*capture,
                        cullIsolated && clearComplete,&result);
                }
            }
        }
#endif
        renderGeomDeferred(camera);

        renderGeomPostDeferred(camera);

        // Shameless hack time: render it all again,
        // this time writing the depth
        // values we need to generate the alpha mask below
        // while preserving the alpha-sorted color rendering
        // from the previous pass
        //
        sImpostorRenderAlphaDepthPass = true;
        // depth-only here...
        //
        gGL.setColorMask(false,false);
        renderGeomPostDeferred(camera);

        sImpostorRenderAlphaDepthPass = false;

    }

    LLDrawPoolAvatar::sMinimumAlpha = old_alpha;

    if (!for_profile)
    { //create alpha mask based on depth buffer (grey out if muted)
#if !LL_WINDOWS
        if (LLPipeline::sRenderDeferred &&
            !firedodoIsNativeD3D12ZeroGlModeActive() && !firedodoIsNativeD3D12UiPassScopeActive())
        {
            GLuint buff = GL_COLOR_ATTACHMENT0;
            glDrawBuffers(1, &buff);
        }
#endif

        LLGLDisable blend(GL_BLEND);

        // <FS> FIRE-34340-2 RLV silhouettes need a solid color baked into the impostor too
        if (visually_muted || too_complex || rlv_silhouette)
        // </FS>
        {
            gGL.setColorMask(true, true);
        }
        else
        {
            gGL.setColorMask(false, true);
        }

        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

        LLGLDepthTest depth(GL_TRUE, GL_FALSE, GL_GREATER);

        gGL.flush();

        gGL.pushMatrix();
        gGL.loadIdentity();
        gGL.matrixMode(LLRender::MM_PROJECTION);
        gGL.pushMatrix();
        gGL.loadIdentity();

        static const F32 clip_plane = 0.99999f;

        gDebugProgram.bind();

        // <FS> FIRE-34340-2 Use getMutedAVColor() for all muted/silhouette avatars
        if (visually_muted || rlv_silhouette)
        // </FS>
        {   // Visually muted avatar
            LLColor4 muted_color(avatar->getMutedAVColor());
            LL_DEBUGS_ONCE("AvatarRenderPipeline") << "Avatar " << avatar->getID() << " MUTED set solid color " << muted_color << LL_ENDL;
            gGL.diffuseColor4fv( muted_color.mV );
        }
        else if (!preview_avatar)
        { //grey muted avatar
            LL_DEBUGS_ONCE("AvatarRenderPipeline") << "Avatar " << avatar->getID() << " MUTED set grey" << LL_ENDL;
            gGL.diffuseColor4fv(LLColor4::pink.mV );
        }

        gGL.begin(LLRender::TRIANGLES);
        {
            gGL.vertex3f(-1.f, -1.f, clip_plane);
            gGL.vertex3f(1.f, -1.f, clip_plane);
            gGL.vertex3f(1.f, 1.f, clip_plane);

            gGL.vertex3f(-1.f, -1.f, clip_plane);
            gGL.vertex3f(1.f, 1.f, clip_plane);
            gGL.vertex3f(-1.f, 1.f, clip_plane);
        }
        gGL.end();
        gGL.flush();
#if !LL_WINDOWS
        if(firedodoActiveImpostorViewerCapture)
            nativeImpostorMaskComplete=firedodoImpostorMaskProof(resX,resY);
#endif

        gDebugProgram.unbind();

        gGL.popMatrix();
        gGL.matrixMode(LLRender::MM_MODELVIEW);
        gGL.popMatrix();
    }

    if (!preview_avatar && !for_profile)
    {
#if !LL_WINDOWS
        firedodoFinishImpostorViewerCapture(nativeImpostorMaskComplete);
#endif
        avatar->mImpostor.flush();
        avatar->setImpostorDim(tdim);
    }

    sUseOcclusion = occlusion;
    sReflectionRender = false;
    sImpostorRender = false;
    sShadowRender = false;
    popRenderTypeMask();

    if (!preview_avatar)
    {
        gGL.matrixMode(LLRender::MM_PROJECTION);
        gGL.popMatrix();
        gGL.matrixMode(LLRender::MM_MODELVIEW);
        gGL.popMatrix();
    }

    if (!preview_avatar && !for_profile)
    {
        if(firedodo_native::impostorContactDepthGenerationFailed())
        {
            // A failed per-pass depth copy cannot become a complete cached
            // avatar. Keep regeneration requested and discard the partial FBO.
            avatar->mImpostor.release();
            avatar->mNeedsImpostorUpdate=true;
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorContactDepth GENERATION_FAIL source-cache-discarded=1" << LL_ENDL;
        }
        else
        {
            avatar->mNeedsImpostorUpdate = false;
            avatar->cacheImpostorValues();
            avatar->mLastImpostorUpdateFrameTime = gFrameTimeSeconds;
        }
    }

    LLVertexBuffer::unbind();
    LLGLState::checkStates();
}

bool LLPipeline::hasRenderBatches(const U32 type) const
{
    // <FS:ND>  FIRE-31942, sCull can be invalid if triggering 360 snapshosts fast enough  (due to snapshots running in their own co routine)
    if( !sCull )
        return {};
    // </FS:ND>

    return sCull->getRenderMapSize(type) > 0;
}

LLCullResult::drawinfo_iterator LLPipeline::beginRenderMap(U32 type)
{
    // <FS:ND>  FIRE-31942, sCull can be invalid if triggering 360 snapshosts fast enough  (due to snapshots running in their own co routine)
    if( !sCull )
        return {};
    // </FS:ND>

    return sCull->beginRenderMap(type);
}

LLCullResult::drawinfo_iterator LLPipeline::endRenderMap(U32 type)
{
    // <FS:ND>  FIRE-31942, sCull can be invalid if triggering 360 snapshosts fast enough  (due to snapshots running in their own co routine)
    if( !sCull )
        return {};
    // </FS:ND>

    return sCull->endRenderMap(type);
}

LLCullResult::sg_iterator LLPipeline::beginAlphaGroups()
{
    // <FS:ND>  FIRE-31942, sCull can be invalid if triggering 360 snapshosts fast enough  (due to snapshots running in their own co routine)
    if( !sCull )
        return {};
    // </FS:ND>

    return sCull->beginAlphaGroups();
}

LLCullResult::sg_iterator LLPipeline::endAlphaGroups()
{
    // <FS:ND>  FIRE-31942, sCull can be invalid if triggering 360 snapshosts fast enough  (due to snapshots running in their own co routine)
    if( !sCull )
        return {};
    // </FS:ND>

    return sCull->endAlphaGroups();
}

LLCullResult::sg_iterator LLPipeline::beginRiggedAlphaGroups()
{
    // <FS:ND>  FIRE-31942, sCull can be invalid if triggering 360 snapshosts fast enough  (due to snapshots running in their own co routine)
    if( !sCull )
        return {};
    // </FS:ND>

    return sCull->beginRiggedAlphaGroups();
}

LLCullResult::sg_iterator LLPipeline::endRiggedAlphaGroups()
{
    // <FS:ND>  FIRE-31942, sCull can be invalid if triggering 360 snapshosts fast enough  (due to snapshots running in their own co routine)
    if( !sCull )
        return {};
    // </FS:ND>

    return sCull->endRiggedAlphaGroups();
}

bool LLPipeline::hasRenderType(const U32 type) const
{
    // STORM-365 : LLViewerJointAttachment::setAttachmentVisibility() is setting type to 0 to actually mean "do not render"
    // We then need to test that value here and return false to prevent attachment to render (in mouselook for instance)
    // TODO: reintroduce RENDER_TYPE_NONE in LLRenderTypeMask and initialize its mRenderTypeEnabled[RENDER_TYPE_NONE] to false explicitely
    return (type == 0 ? false : mRenderTypeEnabled[type]);
}

void LLPipeline::setRenderTypeMask(U32 type, ...)
{
    va_list args;

    va_start(args, type);
    while (type < END_RENDER_TYPES)
    {
        mRenderTypeEnabled[type] = true;
        type = va_arg(args, U32);
    }
    va_end(args);

    if (type > END_RENDER_TYPES)
    {
        LL_ERRS() << "Invalid render type." << LL_ENDL;
    }
}

bool LLPipeline::hasAnyRenderType(U32 type, ...) const
{
    va_list args;

    va_start(args, type);
    while (type < END_RENDER_TYPES)
    {
        if (mRenderTypeEnabled[type])
        {
            va_end(args);
            return true;
        }
        type = va_arg(args, U32);
    }
    va_end(args);

    if (type > END_RENDER_TYPES)
    {
        LL_ERRS() << "Invalid render type." << LL_ENDL;
    }

    return false;
}

void LLPipeline::pushRenderTypeMask()
{
    std::string cur_mask;
    cur_mask.assign((const char*) mRenderTypeEnabled, sizeof(mRenderTypeEnabled));
    mRenderTypeEnableStack.push(cur_mask);
}

void LLPipeline::popRenderTypeMask()
{
    if (mRenderTypeEnableStack.empty())
    {
        LL_ERRS() << "Depleted render type stack." << LL_ENDL;
    }

    memcpy(mRenderTypeEnabled, mRenderTypeEnableStack.top().data(), sizeof(mRenderTypeEnabled));
    mRenderTypeEnableStack.pop();
}

void LLPipeline::andRenderTypeMask(U32 type, ...)
{
    va_list args;

    bool tmp[NUM_RENDER_TYPES];
    for (U32 i = 0; i < NUM_RENDER_TYPES; ++i)
    {
        tmp[i] = false;
    }

    va_start(args, type);
    while (type < END_RENDER_TYPES)
    {
        if (mRenderTypeEnabled[type])
        {
            tmp[type] = true;
        }

        type = va_arg(args, U32);
    }
    va_end(args);

    if (type > END_RENDER_TYPES)
    {
        LL_ERRS() << "Invalid render type." << LL_ENDL;
    }

    for (U32 i = 0; i < LLPipeline::NUM_RENDER_TYPES; ++i)
    {
        mRenderTypeEnabled[i] = tmp[i];
    }

}

void LLPipeline::clearRenderTypeMask(U32 type, ...)
{
    va_list args;

    va_start(args, type);
    while (type < END_RENDER_TYPES)
    {
        mRenderTypeEnabled[type] = false;

        type = va_arg(args, U32);
    }
    va_end(args);

    if (type > END_RENDER_TYPES)
    {
        LL_ERRS() << "Invalid render type." << LL_ENDL;
    }
}

void LLPipeline::setAllRenderTypes()
{
    for (U32 i = 0; i < NUM_RENDER_TYPES; ++i)
    {
        mRenderTypeEnabled[i] = true;
    }
}

void LLPipeline::clearAllRenderTypes()
{
    for (U32 i = 0; i < NUM_RENDER_TYPES; ++i)
    {
        mRenderTypeEnabled[i] = false;
    }
}

void LLPipeline::addDebugBlip(const LLVector3& position, const LLColor4& color)
{
    DebugBlip blip(position, color);
    mDebugBlips.push_back(blip);
}

void LLPipeline::hidePermanentObjects( std::vector<U32>& restoreList )
{
    //This method is used to hide any vo's from the object list that may have
    //the permanent flag set.

    U32 objCnt = gObjectList.getNumObjects();
    for (U32 i = 0; i < objCnt; ++i)
    {
        LLViewerObject* pObject = gObjectList.getObject(i);
        if ( pObject && pObject->flagObjectPermanent() )
        {
            LLDrawable *pDrawable = pObject->mDrawable;

            if ( pDrawable )
            {
                restoreList.push_back( i );
                hideDrawable( pDrawable );
            }
        }
    }

    skipRenderingOfTerrain( true );
}

void LLPipeline::restorePermanentObjects( const std::vector<U32>& restoreList )
{
    //This method is used to restore(unhide) any vo's from the object list that may have
    //been hidden because their permanency flag was set.

    std::vector<U32>::const_iterator itCurrent  = restoreList.begin();
    std::vector<U32>::const_iterator itEnd      = restoreList.end();

    U32 objCnt = gObjectList.getNumObjects();

    while ( itCurrent != itEnd )
    {
        U32 index = *itCurrent;
        LLViewerObject* pObject = NULL;
        if ( index < objCnt )
        {
            pObject = gObjectList.getObject( index );
        }
        if ( pObject )
        {
            LLDrawable *pDrawable = pObject->mDrawable;
            if ( pDrawable )
            {
                pDrawable->clearState( LLDrawable::FORCE_INVISIBLE );
                unhideDrawable( pDrawable );
            }
        }
        ++itCurrent;
    }

    skipRenderingOfTerrain( false );
}

void LLPipeline::skipRenderingOfTerrain( bool flag )
{
    pool_set_t::iterator iter = mPools.begin();
    while ( iter != mPools.end() )
    {
        LLDrawPool* pPool = *iter;
        U32 poolType = pPool->getType();
        if ( hasRenderType( pPool->getType() ) && poolType == LLDrawPool::POOL_TERRAIN )
        {
            pPool->setSkipRenderFlag( flag );
        }
        ++iter;
    }
}

void LLPipeline::hideObject( const LLUUID& id )
{
    LLViewerObject *pVO = gObjectList.findObject( id );

    if ( pVO )
    {
        LLDrawable *pDrawable = pVO->mDrawable;

        if ( pDrawable )
        {
            hideDrawable( pDrawable );
        }
    }
}

void LLPipeline::hideDrawable( LLDrawable *pDrawable )
{
    pDrawable->setState( LLDrawable::FORCE_INVISIBLE );
    markRebuild( pDrawable, LLDrawable::REBUILD_ALL);
    //hide the children
    LLViewerObject::const_child_list_t& child_list = pDrawable->getVObj()->getChildren();
    for ( LLViewerObject::child_list_t::const_iterator iter = child_list.begin();
          iter != child_list.end(); iter++ )
    {
        LLViewerObject* child = *iter;
        LLDrawable* drawable = child->mDrawable;
        if ( drawable )
        {
            drawable->setState( LLDrawable::FORCE_INVISIBLE );
            markRebuild( drawable, LLDrawable::REBUILD_ALL);
        }
    }
}
void LLPipeline::unhideDrawable( LLDrawable *pDrawable )
{
    pDrawable->clearState( LLDrawable::FORCE_INVISIBLE );
    markRebuild( pDrawable, LLDrawable::REBUILD_ALL);
    //restore children
    LLViewerObject::const_child_list_t& child_list = pDrawable->getVObj()->getChildren();
    for ( LLViewerObject::child_list_t::const_iterator iter = child_list.begin();
          iter != child_list.end(); iter++)
    {
        LLViewerObject* child = *iter;
        LLDrawable* drawable = child->mDrawable;
        if ( drawable )
        {
            drawable->clearState( LLDrawable::FORCE_INVISIBLE );
            markRebuild( drawable, LLDrawable::REBUILD_ALL);
        }
    }
}
void LLPipeline::restoreHiddenObject( const LLUUID& id )
{
    LLViewerObject *pVO = gObjectList.findObject( id );

    if ( pVO )
    {
        LLDrawable *pDrawable = pVO->mDrawable;
        if ( pDrawable )
        {
            unhideDrawable( pDrawable );
        }
    }
}

void LLPipeline::skipRenderingShadows()
{
    LLGLDepthTest depth(GL_TRUE);

    for (S32 j = 0; j < 4; j++)
    {
        mRT->shadow[j].bindTarget();
        mRT->shadow[j].clear();
        mRT->shadow[j].flush();
    }
}

void LLPipeline::handleShadowDetailChanged()
{
    if (RenderShadowDetail > gSavedSettings.getS32("RenderShadowDetail"))
    {
        skipRenderingShadows();
    }
    // else <FS:Beq/> Ghosting fix for Whirly to try. just remove this for now.
    {
        LLViewerShaderMgr::instance()->setShaders();
    }
}

class LLOctreeDirty : public OctreeTraveler
{
public:
    virtual void visit(const OctreeNode* state)
    {
        LLSpatialGroup* group = (LLSpatialGroup*)state->getListener(0);

        if (group->getSpatialPartition()->mRenderByGroup)
        {
            group->setState(LLSpatialGroup::GEOM_DIRTY);
            gPipeline.markRebuild(group);
        }

        for (LLSpatialGroup::bridge_list_t::iterator i = group->mBridgeList.begin(); i != group->mBridgeList.end(); ++i)
        {
            LLSpatialBridge* bridge = *i;
            traverse(bridge->mOctree);
        }
    }
};

// Called from LLViewHighlightTransparent when "Highlight Transparent" is toggled
void LLPipeline::rebuildDrawInfo()
{
    const U32 types_to_traverse[] =
    {
        LLViewerRegion::PARTITION_VOLUME,
        // <FS:Beq> Fix for alpha blend issues with highlight transparent resulting from fix for LL#2577
        // LLViewerRegion::PARTITION_BRIDGE,
        // LLViewerRegion::PARTITION_AVATAR,
        LLViewerRegion::PARTITION_BRIDGE
        // </FS:Beq>
    };

    LLOctreeDirty dirty;
    for (LLViewerRegion* region : LLWorld::getInstance()->getRegionList())
    {
        for (U32 type : types_to_traverse)
        {
            LLSpatialPartition* part = region->getSpatialPartition(type);
            dirty.traverse(part->mOctree);
        }
    }
}

void LLPipeline::rebuildTerrain()
{
    for (LLWorld::region_list_t::const_iterator iter = LLWorld::getInstance()->getRegionList().begin();
        iter != LLWorld::getInstance()->getRegionList().end(); ++iter)
    {
        LLViewerRegion* region = *iter;
        region->dirtyAllPatches();
    }
}

// <FS:Ansariel> Reset VB during TP
void LLPipeline::initDeferredVB()
{
    mDeferredVB = new LLVertexBuffer(DEFERRED_VB_MASK);
    if (!mDeferredVB->allocateBuffer(8, 0))
    {
        // Most likely going to crash...
        LL_WARNS() << "Failed to allocate Vertex Buffer for deferred rendering" << LL_ENDL;
    }
}
// </FS:Ansariel>
