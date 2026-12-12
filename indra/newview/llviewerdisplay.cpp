/**
 * @file llviewerdisplay.cpp
 * @brief LLViewerDisplay class implementation
 *
 * $LicenseInfo:firstyear=2004&license=viewerlgpl$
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
#include <bit>
#include <cstdlib>
#include <limits>
#include <typeinfo>
#include <utility>
#include "llgl.h"
#include "llglviewport.h"
#include "llrendertargettelemetry.h"

#include "llviewerdisplay.h"
#include "firedodo_final_world_groups.h"
#include "firedodo_legacy_main_dispatch_probe.h"
#include "firedodo_sky_cull_probe.h"

#include "fsyspath.h"
#include "hexdump.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llappviewer.h"
#include "llcoord.h"
#include "llcriticaldamp.h"
#include "llcubemap.h"
#include "lldir.h"
#include "lldrawpoolalpha.h"
#include "lldrawpoolbump.h"
#include "lldrawpoolwater.h"
#include "lldynamictexture.h"
#include "llenvironment.h"
#include "firedodo_display_environment_profile.h"
#include "firedodo_display_geometry_profile.h"
#include "firedodo_hud_eep_uniforms.h"
#include "firedodo_world_eep_lighting.h"
#include "llfasttimer.h"
#include "llfeaturemanager.h"
#include "llfloatertools.h"
#include "llfocusmgr.h"
#include "llgl.h"
#include "llglheaders.h"
#include "llgltfmateriallist.h"
#include "llhudmanager.h"
#include "llhudtext.h"
#include "llimagepng.h"
#include "llmachineid.h"
#include "llmemory.h"
#include "llparcel.h"
#include "llperfstats.h"
#include "llpostprocess.h"
#include "llrender.h"
#include "llscenemonitor.h"
#include "llsdjson.h"
#include "llselectmgr.h"
#include "llsky.h"
#include "llspatialpartition.h"
#include "llstartup.h"
#include "llstartup.h"
#include "lltooldraganddrop.h"
#include "lltoolfocus.h"
#include "lltoolmgr.h"
#include "lltoolmorph.h"
#include "lltoolpie.h"
#include "lltracker.h"
#include "lltrans.h"
#include "llui.h"
#include "lluuid.h"
#include "llversioninfo.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewernetwork.h"
#include "llviewerobjectlist.h"
#include "llviewerparcelmgr.h"
#include "llviewerregion.h"
#include "llviewershadermgr.h"
#include "llviewertexturelist.h"
#include "llviewerwindow.h"
#include "llvoavatarself.h"
#include "llvograss.h"
#include "llworld.h"
#include "pipeline.h"
// <FS:Firedodo>
#include "firedodo_render_bridge.h"
#include "firedodo_viewer_d3d12_scopes_internal.h"
#include "firedodo_impostor_viewer_capture.h"
#include "firedodo_startup_render_gate.h"
#include "llconsole.h"
#include "lldebugview.h"
#include "llfloatermap.h"
#include "lllineeditor.h"
#include "llmodaldialog.h"
#include "llnetmap.h"
#include "llstatbar.h"
#include "llstatgraph.h"
#include "lltextbase.h"
#include "lltooltip.h"
#include "llbutton.h"
#include "llloadingindicator.h"
#include "llmenugl.h"
// </FS:Firedodo>

#include <boost/json.hpp>
// [RLVa:KB] - Checked: 2011-05-22 (RLVa-1.3.1a)
#include "llvisualeffect.h"
#include "rlvactions.h"
#include "rlvlocks.h"
// [/RLVa:KB]
#include "llpresetsmanager.h"
#include "fsdata.h"

// <FS:PP> Render chat range spheres in 3D world
#include "lfsimfeaturehandler.h"
#include "llrendersphere.h"
#include "lluicolortable.h"
// </FS:PP>

#include <filesystem>
#include <array>
#include <chrono>
#include <iomanip>
#include <optional>
#include <sstream>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

extern LLPointer<LLViewerTexture> gStartTexture;

namespace
{
struct FiredodoDynamicTextureInspector : public LLViewerDynamicTexture
{
    static bool anyInstanceActuallyNeedsRender()
    {
        for (S32 order = 0; order < ORDER_COUNT; ++order)
        {
            for (LLViewerDynamicTexture* dt : sInstances[order])
            {
                if (!dt)
                {
                    continue;
                }
                if (dt->getType() == LL_VISUAL_PARAM_RESET)
                {
                    if (LLVisualParamReset::sDirty)
                    {
                        return true;
                    }
                    continue;
                }
                if (dt->needsRender())
                {
                    return true;
                }
            }
        }
        return false;
    }
};
} // namespace
extern bool gShiftFrame;

LLPointer<LLViewerTexture> gDisconnectedImagep = nullptr;

// used to toggle renderer back on after teleport
bool         gTeleportDisplay = false;
LLFrameTimer gTeleportDisplayTimer;
LLFrameTimer gTeleportArrivalTimer;
constexpr F32 RESTORE_GL_TIME = 5.f;  // Wait this long while reloading textures before we raise the curtain
// <FS:Ansariel> Draw Distance stepping; originally based on SpeedRez by Henri Beauchamp, licensed under LGPL
F32         gSavedDrawDistance = 0.0f;
F32         gLastDrawDistanceStep = 0.0f;
// <FS:Ansariel> FIRE-12004: Attachments getting lost on TP
LLFrameTimer gPostTeleportFinishKillObjectDelayTimer;

bool gForceRenderLandFence = false;
bool gDisplaySwapBuffers = false;
bool gDepthDirty = false;
bool gResizeScreenTexture = false;
bool gResizeShadowTexture = false;
bool gWindowResized = false;
bool gSnapshot = false;
bool gCubeSnapshot = false;
bool gSnapshotNoPost = false;
bool gShaderProfileFrame = false;

// This is how long the sim will try to teleport you before giving up.
constexpr F32 TELEPORT_EXPIRY = 15.0f;
// Additional time (in seconds) to wait per attachment
constexpr F32 TELEPORT_EXPIRY_PER_ATTACHMENT = 3.f;

U32 gRecentFrameCount = 0; // number of 'recent' frames
LLFrameTimer gRecentFPSTime;
LLFrameTimer gRecentMemoryTime;
LLFrameTimer gAssetStorageLogTime;

// Rendering stuff
void render_ui(F32 zoom_factor = 1.f, int subfield = 0);
void swap();
void render_hud_attachments();
void render_ui_3d();
void render_ui_2d();
void render_disconnected_background();

void getProfileStatsContext(boost::json::object& stats);
std::string getProfileStatsFilename();

namespace
{
firedodo_startup::RenderGate<> sStartupRenderGate;
U32 sStartupWorldDisplayFrames = 0;

// CPU wall times only: no GPU query, fence wait or extra GL flush. Log one
// record after a slow call returns so ordinary loading frames stay quiet.
class StartupRenderTiming
{
public:
    StartupRenderTiming(const char* stage, bool enabled, bool continuous = false)
        : mStage(stage), mEnabled(enabled), mContinuous(continuous)
    {
        if (mEnabled) mStarted = mPrevious = Clock::now();
    }

    void mark(const char* phase)
    {
        if (!mEnabled) return;
        const auto now = Clock::now();
        if (mCount < mPhases.size())
        {
            mPhases[mCount++] = {phase, milliseconds(now - mPrevious)};
        }
        mPrevious = now;
    }

    ~StartupRenderTiming()
    {
        if (!mEnabled) return;
        mark("finish");
        const double total = milliseconds(mPrevious - mStarted);
        if (total <= (mContinuous ? 50.0 : 250.0)) return;
        if (mContinuous)
        {
            // Observe movement/streaming hitches after startup without logging
            // every slow frame or adding GPU queries and synchronization.
            static Clock::time_point nextReport{};
            if (mPrevious < nextReport) return;
            nextReport = mPrevious + std::chrono::seconds(2);
        }
        std::ostringstream phases;
        phases << std::fixed << std::setprecision(3);
        for (size_t i = 0; i < mCount; ++i)
        {
            if (i) phases << ",";
            phases << mPhases[i].name << ":" << mPhases[i].milliseconds;
        }
        LL_WARNS("Firedodo") << (mContinuous ? "WorldRenderSlow stage=" : "StartupRenderSlow stage=") << mStage
            << " state=" << static_cast<S32>(LLStartUp::getStartupState())
            << " frame=" << LLFrameTimer::getFrameCount()
            << " totalMs=" << total << " phasesMs=[" << phases.str() << "]"
            << " cpuWallTime=1 gpuWaitAdded=0" << LL_ENDL;
    }

private:
    using Clock = std::chrono::steady_clock;
    static double milliseconds(Clock::duration duration)
    { return std::chrono::duration<double, std::milli>(duration).count(); }
    struct Phase { const char* name; double milliseconds; };
    std::array<Phase, 24> mPhases{};
    size_t mCount = 0;
    const char* mStage;
    bool mEnabled;
    bool mContinuous;
    Clock::time_point mStarted{}, mPrevious{};
};
// CPU wall-time attribution only; ordinary UI frames add no GPU queries or waits.
class UIRenderTiming
{
public:
    explicit UIRenderTiming(bool enabled) : mEnabled(enabled)
    {
        if (mEnabled) mStarted = mPrevious = Clock::now();
    }
    UIRenderTiming(const UIRenderTiming&) = delete;
    UIRenderTiming& operator=(const UIRenderTiming&) = delete;

    void mark(const char* phase)
    {
        if (!mEnabled) return;
        const auto now = Clock::now();
        if (mCount < mPhases.size())
        {
            mPhases[mCount++] = {phase, milliseconds(now - mPrevious)};
        }
        mPrevious = now;
    }

    ~UIRenderTiming()
    {
        if (!mEnabled) return;
        mark("finish");
        const double total = milliseconds(mPrevious - mStarted);
        if (total <= 20.0) return;
        static Clock::time_point nextReport{};
        if (mPrevious < nextReport) return;
        nextReport = mPrevious + std::chrono::seconds(2);
        std::ostringstream phases;
        phases << std::fixed << std::setprecision(3);
        for (size_t i = 0; i < mCount; ++i)
        {
            if (i) phases << ",";
            phases << mPhases[i].name << ":" << mPhases[i].milliseconds;
        }
        LL_WARNS("Firedodo") << "UIRenderSlow frame=" << LLFrameTimer::getFrameCount()
            << " totalMs=" << total << " phasesMs=[" << phases.str() << "]"
            << " cpuWallTime=1 gpuWaitAdded=0" << LL_ENDL;
    }

private:
    using Clock = std::chrono::steady_clock;
    static double milliseconds(Clock::duration duration)
    { return std::chrono::duration<double, std::milli>(duration).count(); }
    struct Phase { const char* name; double milliseconds; };
    std::array<Phase, 16> mPhases{};
    size_t mCount = 0;
    bool mEnabled;
    Clock::time_point mStarted{}, mPrevious{};
};
}

extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
extern void firedodoPumpDirectNativeD3D12DeferredRetirements() noexcept;

void display_startup()
{
    sStartupWorldDisplayFrames = 0;
    if (   !gViewerWindow
        || !gViewerWindow->getActive()
        || !gViewerWindow->getWindow()->getVisible()
        || gViewerWindow->getWindow()->getMinimized()
        || gNonInteractive)
    {
        sStartupRenderGate.reset();
        if (!gNonInteractive &&
            (FiredodoRenderBridge::getInstance().isD3D12SwapChainActive() ||
             firedodoIsNativeD3D12FullCutoverActive()))
        {
            firedodoPumpDirectNativeD3D12DeferredRetirements();
        }
        return;
    }

    // Startup can request several progress redraws inside one main-loop
    // iteration. Network/state work happens in the caller and continues even
    // when the next loading image is not due yet. The first image is immediate.
    if (!sStartupRenderGate.shouldRender(std::chrono::steady_clock::now())) return;
    StartupRenderTiming startupTiming("loading-screen", true);

    extern void firedodoSyncNativeD3D12ZeroGlModeFromSettings() noexcept;
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    extern void firedodoBeginNativeD3D12UiFrame() noexcept;
    extern void firedodoPushNativeD3D12UiPassScope() noexcept;
    extern void firedodoPopNativeD3D12UiPassScope() noexcept;
    extern void firedodoRecordNativeD3D12MainClear(
        bool clearColor, const float (&rgba)[4], bool clearDepth, float depth) noexcept;

    firedodoSyncNativeD3D12ZeroGlModeFromSettings();
    firedodoBeginNativeD3D12UiFrame();

    gPipeline.updateGL();
    startupTiming.mark("update-gl");

    // Written as branch to appease GCC which doesn't like different
    // pointer types across ternary ops
    //
    if (!LLViewerFetchedTexture::sWhiteImagep.isNull())
    {
    LLTexUnit::sWhiteTexture = LLViewerFetchedTexture::sWhiteImagep->getTexName();
    }

    struct LocalStartupUiScope
    {
        LocalStartupUiScope() noexcept
        {
            gGL.flush();
            firedodoPushNativeD3D12UiPassScope();
        }
        ~LocalStartupUiScope() noexcept
        {
            gGL.flush();
            firedodoPopNativeD3D12UiPassScope();
        }
    };

    {
        LocalStartupUiScope startupUiScope;
        LLGLSDefault gls_default;

        // Required for HTML update in login screen
        static S32 frame_count = 0;

        LLGLState::checkStates();

        if (frame_count++ > 1) // make sure we have rendered a frame first
        {
            LLViewerDynamicTexture::updateAllInstances();
        }
        else
        {
            LL_DEBUGS("Window") << "First display_startup frame" << LL_ENDL;
        }

        LLGLState::checkStates();

        startupTiming.mark("dynamic-textures");
        LLRenderTarget::sCurFBO = 0;
        gGL.setColorMask(true, true);
        const float kBlack[4] = {0.f, 0.f, 0.f, 1.f};
        firedodoRecordNativeD3D12MainClear(true, kBlack, true, 1.0f);

        LLGLSUIDefault gls_ui;
        gPipeline.disableLights();

        if (gViewerWindow)
        gViewerWindow->setup2DRender();
        startupTiming.mark("prepare-ui");
        if (gViewerWindow)
        {
            gViewerWindow->draw();
        }
        startupTiming.mark("draw-ui");
        gGL.flush();

        LLVertexBuffer::unbind();

        LLGLState::checkStates();
        startupTiming.mark("flush-ui");
    }

    if (gViewerWindow && gViewerWindow->getWindow())
    {
        (void)FiredodoRenderBridge::getInstance().presentD3D12();
    }
    startupTiming.mark("present");
}

using FiredodoMainProjectionHook = void (*)(const FiredodoCameraLateralProjection&) noexcept;
static thread_local FiredodoMainProjectionHook sMainProjectionHookForTest = nullptr;

FiredodoMainProjectionHook firedodoExchangeMainProjectionHookForTest(FiredodoMainProjectionHook hook) noexcept
{
    const auto prior = sMainProjectionHookForTest;
    sMainProjectionHookForTest = hook;
    return prior;
}

static thread_local FiredodoSnapshotGroupsProbe* sSnapshotGroupsProbe = nullptr;

FiredodoSnapshotGroupsProbe* firedodoExchangeSnapshotGroupsProbeForTest(FiredodoSnapshotGroupsProbe* probe) noexcept
{
    auto* previous = sSnapshotGroupsProbe;
    sSnapshotGroupsProbe = probe;
    return previous;
}

static thread_local FiredodoSkyCullProof* sSkyCullProof = nullptr;

FiredodoSkyCullProof* firedodoExchangeSkyCullProofForTest(FiredodoSkyCullProof* proof) noexcept
{
    return std::exchange(sSkyCullProof, proof);
}

void firedodoNotifySkyCullSnapshotTileForTest(U32 subfield)
{
    if (auto* proof = sSkyCullProof; proof && proof->onSnapshotTile)
    {
        proof->onSnapshotTile(subfield, proof->snapshotContext);
    }
}

static void display_update_camera(FiredodoCameraLateralProjection* camera_projection)
{
    LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Update Camera");
    // TODO: cut draw distance down if customizing avatar?
    // TODO: cut draw distance on per-parcel basis?

    // Cut draw distance in half when customizing avatar,
    // but on the viewer only.
    if (LLPipeline::RenderFarClip > 16.f && gAgentCamera.mDrawDistance < LLPipeline::RenderFarClip && !gSavedSettings.getBOOL("FSRenderFarClipStepping")) gAgentCamera.mDrawDistance = LLPipeline::RenderFarClip; F32 final_far = llmax(gAgentCamera.mDrawDistance, LLPipeline::RenderFarClip);
    // <FS:TJ> [FIRE-35748] Only enable the LL Draw Distance VRAM optimization when the setting is enabled
    static LLCachedControl<bool> use_vram_optimization(gSavedSettings, "FSDrawDistanceVRAMOptimization", false);
    // </FS:TJ>
    if (gCubeSnapshot)
    {
        // <FS:Firedodo> Dedicated Planar Mirror Draw Distance to protect performance
        if (gPipeline.mHeroProbeManager.isRenderingPlanarMirror())
        {
            static LLCachedControl<F32> planar_mirror_draw_distance(gSavedSettings, "RenderPlanarMirrorDrawDistance", 64.f);
            final_far = llmin(planar_mirror_draw_distance(), gAgentCamera.mDrawDistance);
        }
        else
        {
            static LLCachedControl<F32> reflection_probe_draw_distance(gSavedSettings, "RenderReflectionProbeDrawDistance", 64.f);
            final_far = reflection_probe_draw_distance();
        }
        // </FS:Firedodo>
    }
    else if (CAMERA_MODE_CUSTOMIZE_AVATAR == gAgentCamera.getCameraMode())
    {
        final_far *= 0.5f;
    }
    // When system memory is critically low or recovering, shrink draw distance.
    // <FS:TJ> [FIRE-35748] Only enable the LL Draw Distance VRAM optimization when the setting is enabled
    //else if (const F32 mem_factor = LLMemory::getSystemMemoryBudgetFactor(); mem_factor > 1.f)
    else if (const F32 mem_factor = LLMemory::getSystemMemoryBudgetFactor(); use_vram_optimization && mem_factor > 1.f)
    {
        final_far = llmax(32.f, final_far / mem_factor);
    }
// <FS:CR> Aurora sim
    if (LLWorld::getInstance()->getLockedDrawDistance())
    {
        //Reset the draw distance and do not update with the new val
        final_far = LLViewerCamera::getInstance()->getFar();
    }
// </FS:CR> Aurora sim
    LLViewerCamera::getInstance()->setFar(final_far);
    LLVOAvatar::sRenderDistance = llclamp(final_far, 16.f, 256.f);
    gViewerWindow->setup3DRender(camera_projection);

    if (!gCubeSnapshot)
    {
        // Update land visibility too
        LLWorld::getInstance()->setLandFarClip(final_far);
    }
}

void display_update_camera()
{
    display_update_camera(nullptr);
}

// Write some stats to LL_INFOS()
void display_stats()
{
    LL_PROFILE_ZONE_SCOPED;
    constexpr F32 FPS_LOG_FREQUENCY = 10.f;
    if (gRecentFPSTime.getElapsedTimeF32() >= FPS_LOG_FREQUENCY)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("DS - FPS");
        LLTrace::Recording& recording = LLTrace::get_frame_recording().getLastRecording();
        F64 normalized_session_jitter = recording.getLastValue(LLStatViewer::NOTRMALIZED_FRAMETIME_JITTER_SESSION);
        F64 normalized_period_jitter = recording.getLastValue(LLStatViewer::NORMALIZED_FRAMTIME_JITTER_PERIOD);
        F32 fps = gRecentFrameCount / FPS_LOG_FREQUENCY;
        LL_INFOS() << llformat("FPS: %.02f SESSION JITTER: %.4f PERIOD JITTER: %.4f", fps, normalized_session_jitter, normalized_period_jitter) << LL_ENDL;
        gRecentFrameCount = 0;
        gRecentFPSTime.reset();
    }
    static LLCachedControl<F32> mem_log_freq(gSavedSettings, "MemoryLogFrequency", 600.f);
    if (mem_log_freq > 0.f && gRecentMemoryTime.getElapsedTimeF32() >= mem_log_freq)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("DS - Memory");
        gMemoryAllocated = U64Bytes(LLMemory::getCurrentRSS());
        U32Megabytes memory = gMemoryAllocated;
        LL_INFOS() << "MEMORY: " << memory << LL_ENDL;
        LLMemory::logMemoryInfo(true) ;
        gRecentMemoryTime.reset();
    }
    constexpr F32 ASSET_STORAGE_LOG_FREQUENCY = 60.f;
    if (gAssetStorageLogTime.getElapsedTimeF32() >= ASSET_STORAGE_LOG_FREQUENCY)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("DS - Asset Storage");
        gAssetStorageLogTime.reset();
        gAssetStorage->logAssetStorageInfo();
    }
}

static void update_tp_display(bool minimized)
{
    static LLCachedControl<F32> teleport_arrival_delay(gSavedSettings, "TeleportArrivalDelay");
    static LLCachedControl<F32> teleport_local_delay(gSavedSettings, "TeleportLocalDelay");

    // <FS:PP> Speed optimisation
    static LLCachedControl<bool> disable_teleport_screens(gSavedSettings, "FSDisableTeleportScreens");
    static LLCachedControl<bool> reset_camera_on_tp(gSavedSettings, "FSResetCameraOnTP");
    static LLCachedControl<LLVector3> nacl_ml_fov_values(gSavedSettings, "_NACL_MLFovValues");
    // </FS:PP>

    S32 attach_count = 0;
    if (isAgentAvatarValid())
    {
        attach_count = gAgentAvatarp->getAttachmentCount();
    }
    F32 teleport_save_time = TELEPORT_EXPIRY + TELEPORT_EXPIRY_PER_ATTACHMENT * attach_count;
    F32 teleport_elapsed = gTeleportDisplayTimer.getElapsedTimeF32();
    F32 teleport_percent = teleport_elapsed * (100.f / teleport_save_time);
    if (gAgent.getTeleportState() != LLAgent::TELEPORT_START && teleport_percent > 100.f)
    {
        // Give up.  Don't keep the UI locked forever.
        LL_WARNS("Teleport") << "Giving up on teleport. elapsed time " << teleport_elapsed << " exceeds max time " << teleport_save_time << LL_ENDL;
        gAgent.setTeleportState(LLAgent::TELEPORT_NONE);
        gAgent.setTeleportMessage(std::string());
    }

    // Make sure the TP progress panel gets hidden in case the viewer window
    // is minimized *during* a TP. HB
    if (minimized)
    {
        gViewerWindow->setShowProgress(false, false);
    }

    const std::string& message = gAgent.getTeleportMessage();
    switch (gAgent.getTeleportState())
    {
        case LLAgent::TELEPORT_PENDING:
        {
            gTeleportDisplayTimer.reset();
            const std::string& msg = LLAgent::sTeleportProgressMessages["pending"];
            if (!minimized)
            {
                // <FS:PP> Speed optimisation
                // gViewerWindow->setShowProgress(true, !gSavedSettings.getBOOL("FSDisableTeleportScreens"));
                gViewerWindow->setShowProgress(true, !disable_teleport_screens());
                // </FS:PP>
                gViewerWindow->setProgressPercent(llmin(teleport_percent, 0.0f));
                gViewerWindow->setProgressString(msg);
            }
            gAgent.setTeleportMessage(msg);
            break;
        }

        case LLAgent::TELEPORT_START:
        {
            // Transition to REQUESTED.  Viewer has sent some kind
            // of TeleportRequest to the source simulator

            // Reset view angle if in mouselook. Fixes camera angle getting stuck on teleport. -Zi
            if (gAgentCamera.cameraMouselook())
            {
                // If someone knows how to call "View.ZoomDefault" by hand, we should do that instead of
                // replicating the behavior here. -Zi
                LLViewerCamera::instance().setDefaultFOV(DEFAULT_FIELD_OF_VIEW);
                // <FS:PP> Speed optimisation
                // if (gSavedSettings.getBOOL("FSResetCameraOnTP"))
                if (reset_camera_on_tp())
                // </FS:PP>
                {
                    gSavedSettings.setF32("CameraAngle", LLViewerCamera::instance().getView()); // FS:LO Dont reset rightclick zoom when we teleport however. Fixes FIRE-6246.
                }
                // also, reset the marker for "currently zooming" in the mouselook zoom settings. -Zi
                // <FS:PP> Speed optimisation
                // LLVector3 vTemp = gSavedSettings.getVector3("_NACL_MLFovValues");
                LLVector3 vTemp = nacl_ml_fov_values();
                // </FS:PP>
                vTemp.mV[VZ] = 0.0f;
                gSavedSettings.setVector3("_NACL_MLFovValues", vTemp);
            }

            gTeleportDisplayTimer.reset();
            const std::string& msg = LLAgent::sTeleportProgressMessages["requesting"];
            LL_INFOS("Teleport") << "A teleport request has been sent, setting state to TELEPORT_REQUESTED" << LL_ENDL;
            gAgent.setTeleportState(LLAgent::TELEPORT_REQUESTED);
            gAgent.setTeleportMessage(msg);
            FSData::instance().selectNextMOTD();
            if (!minimized)
            {
                // <FS:PP> Speed optimisation
                // gViewerWindow->setShowProgress(true, !gSavedSettings.getBOOL("FSDisableTeleportScreens"));
                gViewerWindow->setShowProgress(true, !disable_teleport_screens());
                // </FS:PP>
                gViewerWindow->setProgressPercent(llmin(teleport_percent, 0.0f));
                gViewerWindow->setProgressString(msg);
                gViewerWindow->setProgressMessage(gAgent.mMOTD);
            }
            break;
        }

        case LLAgent::TELEPORT_REQUESTED:
            // Waiting for source simulator to respond
            if (!minimized)
            {
                gViewerWindow->setProgressPercent(llmin(teleport_percent, 37.5f));
                gViewerWindow->setProgressString(message);
            }
            break;

        case LLAgent::TELEPORT_MOVING:
            // Viewer has received destination location from source simulator
            if (!minimized)
            {
                gViewerWindow->setProgressPercent(llmin(teleport_percent, 75.f));
                gViewerWindow->setProgressString(message);
            }
            break;

        case LLAgent::TELEPORT_START_ARRIVAL:
            // Transition to ARRIVING.  Viewer has received avatar update, etc.,
            // from destination simulator
            gTeleportArrivalTimer.reset();
            LL_INFOS("Teleport") << "Changing state to TELEPORT_ARRIVING" << LL_ENDL;
            gAgent.setTeleportState(LLAgent::TELEPORT_ARRIVING);
            gAgent.setTeleportMessage(LLAgent::sTeleportProgressMessages["arriving"]);
            gAgent.sheduleTeleportIM();
            gTextureList.mForceResetTextureStats = true;
            gAgentCamera.resetView(true, true);
            if (!minimized)
            {
                gViewerWindow->setProgressCancelButtonVisible(false, LLTrans::getString("Cancel"));
                gViewerWindow->setProgressPercent(75.f);
            }

            // <FS:Ansariel> FIRE-12004: Attachments getting lost on TP
            gPostTeleportFinishKillObjectDelayTimer.reset();
            break;

        case LLAgent::TELEPORT_ARRIVING:
        // Make the user wait while content "pre-caches"
        {
            F32 arrival_fraction = (gTeleportArrivalTimer.getElapsedTimeF32() / teleport_arrival_delay());
            if (arrival_fraction > 1.f)
            {
                arrival_fraction = 1.f;
                //LLFirstUse::useTeleport();
                LL_INFOS("Teleport") << "arrival_fraction is " << arrival_fraction << " changing state to TELEPORT_NONE" << LL_ENDL;
                gAgent.setTeleportState(LLAgent::TELEPORT_NONE);
            }
            if (!minimized)
            {
                gViewerWindow->setProgressCancelButtonVisible(false, LLTrans::getString("Cancel"));
                gViewerWindow->setProgressPercent(arrival_fraction * 25.f + 75.f);
                gViewerWindow->setProgressString(message);
            }
            break;
        }

        case LLAgent::TELEPORT_LOCAL:
        // Short delay when teleporting in the same sim (progress screen active but not shown - did not
        // fall-through from TELEPORT_START)
        {
            // <FS:CR> FIRE-8721 - Remove local teleport delay
            //if (gTeleportDisplayTimer.getElapsedTimeF32() > teleport_local_delay())
            // </FS:CR>
            {
                //LLFirstUse::useTeleport();
                LL_INFOS("Teleport") << "State is local and gTeleportDisplayTimer " << gTeleportDisplayTimer.getElapsedTimeF32()
                                     << " exceeds teleport_local_delete " << teleport_local_delay
                                     << "; setting state to TELEPORT_NONE"
                                     << LL_ENDL;
                gAgent.setTeleportState(LLAgent::TELEPORT_NONE);
            }
            break;
        }

        case LLAgent::TELEPORT_NONE:
            // No teleport in progress
            gViewerWindow->setShowProgress(false, false);
            gTeleportDisplay = false;
    }
}

extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
extern void firedodoSyncNativeD3D12ZeroGlModeFromSettings() noexcept;
extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
extern void firedodoBeginNativeD3D12UiFrame() noexcept;
extern void firedodoPushNativeD3D12UiPassScope() noexcept;
extern void firedodoPopNativeD3D12UiPassScope() noexcept;
extern void firedodoRecordNativeD3D12MainClear(
    bool clearColor, const float (&rgba)[4], bool clearDepth, float depth) noexcept;
extern void firedodoSetNativeUiTrackedCullFace(U32 mode) noexcept;
extern void firedodoSetNativeUiTrackedPolygonWireframe(bool wireframe) noexcept;
extern void firedodoSetNativeD3D12UiSubpass(uint8_t subpass) noexcept;
extern void firedodoRegisterLluiAfterChildDrawHook(
    void (*afterChildDrawFn)(const LLView* child) noexcept) noexcept;
extern bool firedodoIsStatusBarDynamicLeaf(const LLView* v) noexcept;
extern std::uint64_t firedodoQueryLluiTreeMutationEpoch() noexcept;
extern bool firedodoCanFastSkipNativeD3D12UiSubpass1(U32 mainWidth, U32 mainHeight) noexcept;
extern void firedodoMarkNativeD3D12UiSubpass1FastSkipped() noexcept;
extern std::uint32_t firedodoGetNativeD3D12UiRecordedCommandCount() noexcept;
extern bool firedodoAnyNativeD3D12UiCmdDemotedInRange(std::uint32_t cmdBegin, std::uint32_t cmdEnd) noexcept;
extern bool gShowOverlayTitle;

namespace
{
    struct CapturedDynamicUiRoot
    {
        LLHandle<LLView> handle;
        U32 cmdBegin = 0u;
        U32 cmdEnd = 0u;
        bool isStatusBarLeaf = false;
        // Round 136: Non-interactive periodic widgets (LLStatBar/LLStatGraph/minimap/loading/flashing)
        // that are overlapped by another subpass-1 UI element can safely refresh at 5 Hz (0.20s)
        // instead of disabling the entire 2D UI fast-skip cache on 100% of frames (dem=250/300).
        bool isThrottleableDemotedLeaf = false;
    };

    thread_local uint8_t sCurrentNativeUiSubpass = 0u;
    thread_local bool sInCacheableUi2dScope = false;
    thread_local uint32_t sExplicitDynamicUiSubpassDepth = 0u;
    thread_local const LLView* sObserverDynamicRoot = nullptr;
    thread_local std::size_t sActiveObserverRootIdx = static_cast<std::size_t>(-1);
    thread_local bool sSawUncapturedDynamicSubpass = false;
    // Round 137: Keep flashing buttons (e.g. Nearby Chat notification tabs inside dimmed/clipped
    // floaters) in subpass 1 so they keep exact parent mAlpha & LLLocalClipRect, and simply refresh
    // the cached 2D UI at 4 Hz (0.25s) while flashing instead of replaying standalone in subpass 2!
    bool sSawFlashingUiButtonInLastFullDraw = false;
    std::vector<CapturedDynamicUiRoot> sCapturedDynamicUiRoots;
    bool sLastFullUi2dValid = false;
    U64 sLastFullUi2dEpoch = 0u;
    U32 sLastFullUi2dWinW = 0u;
    U32 sLastFullUi2dWinH = 0u;
    LLVector2 sLastFullUi2dDisplayScale;
    LLVector2 sLastFullUi2dUiScale;
    const LLTool* sLastFullUi2dToolPtr = nullptr;
    const LLFocusableElement* sLastFullUi2dFocusPtr = nullptr;
    const LLMouseHandler* sLastFullUi2dMouseCaptor = nullptr;
    bool sLastFullUi2dToolTipVisible = false;
    LLFrameTimer sLastFullUi2dTimer;
    bool sLastObservedMouseInit = false;
    S32 sLastObservedMouseX = 0;
    S32 sLastObservedMouseY = 0;
    U32 sUiInteractiveSettleFrames = 0u;

    inline void syncEffectiveDynamicUiSubpass() noexcept
    {
        if (!sInCacheableUi2dScope)
        {
            return;
        }
        const uint8_t desired =
            (sExplicitDynamicUiSubpassDepth > 0u || sObserverDynamicRoot != nullptr) ? 2u : 1u;
        if (sCurrentNativeUiSubpass != desired)
        {
            gGL.flush();
            sCurrentNativeUiSubpass = desired;
            firedodoSetNativeD3D12UiSubpass(desired);
        }
    }

    void observeUi2dChildDraw(void*, const LLView*, const LLView& child) noexcept
    {
        if (!sInCacheableUi2dScope)
        {
            return;
        }
        if (sObserverDynamicRoot != nullptr)
        {
            if (child.hasAncestor(sObserverDynamicRoot))
            {
                return;
            }
            sObserverDynamicRoot = nullptr;
            syncEffectiveDynamicUiSubpass();
            if (sActiveObserverRootIdx < sCapturedDynamicUiRoots.size())
            {
                sCapturedDynamicUiRoots[sActiveObserverRootIdx].cmdEnd =
                    firedodoGetNativeD3D12UiRecordedCommandCount();
                sActiveObserverRootIdx = static_cast<std::size_t>(-1);
            }
        }
        const std::type_info& childTi = typeid(child);
        const LLView* focusView = dynamic_cast<const LLView*>(gFocusMgr.getKeyboardFocus());
        const bool isBlinkingFocusText =
            focusView && (&child == focusView) && gFocusMgr.getAppHasFocus() &&
            (dynamic_cast<const LLLineEditor*>(&child) != nullptr ||
             dynamic_cast<const LLTextBase*>(&child) != nullptr);
        const LLButton* asButton = dynamic_cast<const LLButton*>(&child);
        const bool isFlashingButton = (asButton != nullptr && asButton->getFlashing());
        if (isFlashingButton)
        {
            sSawFlashingUiButtonInLastFullDraw = true;
            syncEffectiveDynamicUiSubpass();
            return;
        }
        const bool isStatusLeaf = firedodoIsStatusBarDynamicLeaf(&child);
        const bool isThrottleableDemoted =
            childTi == typeid(LLStatBar) ||
            childTi == typeid(LLStatGraph) ||
            dynamic_cast<const LLFloaterMap*>(&child) != nullptr ||
            dynamic_cast<const LLNetMap*>(&child) != nullptr ||
            dynamic_cast<const LLLoadingIndicator*>(&child) != nullptr;
        if (&child == static_cast<const LLView*>(gToolTipView) ||
            isStatusLeaf ||
            isThrottleableDemoted ||
            isBlinkingFocusText)
        {
            sObserverDynamicRoot = &child;
            syncEffectiveDynamicUiSubpass();
            LLView* mutableChild = const_cast<LLView*>(&child);
            if (!mutableChild->isDead())
            {
                const U32 cmdPos = firedodoGetNativeD3D12UiRecordedCommandCount();
                auto it = std::find_if(
                    sCapturedDynamicUiRoots.begin(),
                    sCapturedDynamicUiRoots.end(),
                    [mutableChild](const CapturedDynamicUiRoot& e) noexcept {
                        return e.handle.get() == mutableChild;
                    });
                if (it == sCapturedDynamicUiRoots.end())
                {
                    sActiveObserverRootIdx = sCapturedDynamicUiRoots.size();
                    sCapturedDynamicUiRoots.push_back(CapturedDynamicUiRoot{
                        mutableChild->getHandle(), cmdPos, cmdPos, isStatusLeaf, isThrottleableDemoted});
                }
                else
                {
                    it->cmdBegin = cmdPos;
                    it->cmdEnd = cmdPos;
                    it->isStatusBarLeaf = isStatusLeaf;
                    it->isThrottleableDemotedLeaf = isThrottleableDemoted;
                    sActiveObserverRootIdx = static_cast<std::size_t>(it - sCapturedDynamicUiRoots.begin());
                }
            }
            return;
        }
        syncEffectiveDynamicUiSubpass();
    }

    void afterUi2dChildDraw(const LLView* child) noexcept
    {
        if (!sInCacheableUi2dScope || sObserverDynamicRoot == nullptr)
        {
            return;
        }
        if (child == sObserverDynamicRoot)
        {
            sObserverDynamicRoot = nullptr;
            syncEffectiveDynamicUiSubpass();
            if (sActiveObserverRootIdx < sCapturedDynamicUiRoots.size())
            {
                sCapturedDynamicUiRoots[sActiveObserverRootIdx].cmdEnd =
                    firedodoGetNativeD3D12UiRecordedCommandCount();
                sActiveObserverRootIdx = static_cast<std::size_t>(-1);
            }
        }
    }

    struct NativeUiSubpassScope
    {
        uint8_t prevSubpass = 0u;

        explicit NativeUiSubpassScope(uint8_t nextSubpass) noexcept
            : prevSubpass(sCurrentNativeUiSubpass)
        {
            if (prevSubpass != nextSubpass)
            {
                gGL.flush();
                sCurrentNativeUiSubpass = nextSubpass;
                firedodoSetNativeD3D12UiSubpass(nextSubpass);
            }
        }

        ~NativeUiSubpassScope() noexcept
        {
            if (sCurrentNativeUiSubpass != prevSubpass)
            {
                gGL.flush();
                sCurrentNativeUiSubpass = prevSubpass;
                firedodoSetNativeD3D12UiSubpass(prevSubpass);
            }
        }
    };

    struct FiredodoCacheableUi2dDrawScope
    {
        LLView::ScopedDrawObservation drawObservation;

        FiredodoCacheableUi2dDrawScope() noexcept
            : drawObservation(nullptr, &observeUi2dChildDraw)
        {
            static const bool sRegisteredHooks = []() noexcept {
                firedodoRegisterLluiDynamicSubpassHooks(
                    &firedodoEnterDynamicNativeD3D12UiSubpass,
                    &firedodoLeaveDynamicNativeD3D12UiSubpass);
                firedodoRegisterLluiAfterChildDrawHook(&afterUi2dChildDraw);
                return true;
            }();
            (void)sRegisteredHooks;
            sInCacheableUi2dScope = true;
            sExplicitDynamicUiSubpassDepth = 0u;
            sObserverDynamicRoot = nullptr;
            sActiveObserverRootIdx = static_cast<std::size_t>(-1);
            sSawUncapturedDynamicSubpass = false;
            sSawFlashingUiButtonInLastFullDraw = false;
            sCapturedDynamicUiRoots.clear();
        }

        ~FiredodoCacheableUi2dDrawScope() noexcept
        {
            sExplicitDynamicUiSubpassDepth = 0u;
            sObserverDynamicRoot = nullptr;
            sActiveObserverRootIdx = static_cast<std::size_t>(-1);
            syncEffectiveDynamicUiSubpass();
            sInCacheableUi2dScope = false;
        }
    };
}

uint8_t firedodoGetNativeD3D12UiSubpass() noexcept
{
    return sCurrentNativeUiSubpass;
}

uint8_t firedodoEnterDynamicNativeD3D12UiSubpass() noexcept
{
    if (!sInCacheableUi2dScope)
    {
        return 0xFFu;
    }
    if (sObserverDynamicRoot == nullptr)
    {
        sSawUncapturedDynamicSubpass = true;
    }
    const uint8_t prev = sCurrentNativeUiSubpass;
    ++sExplicitDynamicUiSubpassDepth;
    syncEffectiveDynamicUiSubpass();
    return prev;
}

void firedodoLeaveDynamicNativeD3D12UiSubpass(uint8_t prevSubpass) noexcept
{
    if (prevSubpass == 0xFFu || !sInCacheableUi2dScope)
    {
        return;
    }
    if (sExplicitDynamicUiSubpassDepth > 0u)
    {
        --sExplicitDynamicUiSubpassDepth;
    }
    syncEffectiveDynamicUiSubpass();
}

// Paint the display!
void display(bool rebuild, F32 zoom_factor, int subfield, bool for_snapshot,
             bool native_world_only_snapshot, bool stock_snapshot_projection)
{
#if LL_WINDOWS
    const firedodo_display_geometry::ScopedClassicUv1 clearClassicUv1(nullptr);
#endif
    // The resize and disconnected paths can present without the normal swap guard.
    if (native_world_only_snapshot && (!for_snapshot || gDisplaySwapBuffers || gWindowResized || gDisconnected ||
        gCubeSnapshot || !LLPipeline::sRenderDeferred || !firedodoIsNativeD3D12FullCutoverActive())) return;

    llrt_telemetry::Scope preludeCPU(llrt_telemetry::Stage::DisplayPrelude);
    LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Render");
    LL_PROFILE_GPU_ZONE("Render");

    LLPerfStats::RecordSceneTime T (LLPerfStats::StatType_t::RENDER_DISPLAY); // render time capture - This is the main stat for overall rendering.

    firedodoSyncNativeD3D12ZeroGlModeFromSettings();
    FiredodoSuppressSwapChainPresentScope snapshotSuppressPresent(
        for_snapshot || gSnapshot || gCubeSnapshot);

    const bool worldStarted = LLStartUp::getStartupState() == STATE_STARTED;
    if (worldStarted) sStartupRenderGate.reset();
    const bool traceWorld = worldStarted && !for_snapshot && !gCubeSnapshot &&
        sStartupWorldDisplayFrames < 120;
    if (traceWorld) ++sStartupWorldDisplayFrames;
    StartupRenderTiming startupWorldTiming(traceWorld ? "first-world-frames" : "streaming-world",
        worldStarted && !for_snapshot && !gCubeSnapshot, !traceWorld);

    // <FS:Firedodo> Begin frame state tracking
    if (worldStarted && !for_snapshot && !gCubeSnapshot)
    {
        FiredodoRenderBridge::getInstance().beginFrame();
    }
    // </FS:Firedodo>
    startupWorldTiming.mark("bridge-frame");

    LLViewerCamera& camera = LLViewerCamera::instance(); // <FS:Ansariel> Factor out calls to getInstance

    if (gWindowResized)
    { //skip render on frames where window has been resized
        LL_DEBUGS("Window") << "Resizing window" << LL_ENDL;
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Resize Window");
        extern void firedodoFlushRenderThread() noexcept;
        firedodoFlushRenderThread();
        gGL.flush();
        firedodoBeginNativeD3D12UiFrame();
        const float kBlackClear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        firedodoRecordNativeD3D12MainClear(true, kBlackClear, false, 1.0f);
        if (!for_snapshot && !gSnapshot && !firedodoIsSuppressSwapChainPresentForSnapshot())
        {
            (void)FiredodoRenderBridge::getInstance().presentD3D12();
            firedodoFlushRenderThread();
        }
        LLPipeline::refreshCachedSettings();
        gPipeline.resizeScreenTexture();
        startupWorldTiming.mark("resize");
        gResizeScreenTexture = false;
        gWindowResized = false;
        return;
    }

    if (gResizeShadowTexture)
    { //skip render on frames where window has been resized
        gPipeline.resizeShadowTexture();
        // gResizeShadowTexture = false; // <FS:Beq/> This prevents the deferred resize from working properly.
    }

    const bool requested_for_snapshot = for_snapshot;
    gSnapshot = for_snapshot;

    if (LLPipeline::sRenderDeferred)
    { //hack to make sky show up in deferred snapshots
        for_snapshot = false;
    }

    const bool d3d12_full_cutover = firedodoIsNativeD3D12FullCutoverActive();
    const bool zero_gl_mode = firedodoIsNativeD3D12ZeroGlModeActive();

    LLGLSDefault gls_default;
    LLGLDepthTest gls_depth(GL_TRUE, GL_TRUE, GL_LEQUAL);

    if (!zero_gl_mode)
    {
        LLVertexBuffer::unbind();

        if (!gGLManager.mIsDisabled)
        {
            LLGLState::checkStates();
        }

        gPipeline.disableLights();
    }

    // Don't draw if the window is hidden or minimized, unless executing an
    // explicit offscreen Zero-GL native D3D12 snapshot or headless render call.
    // Attempting to draw into a minimized window causes a GL error. JC
    const bool allow_native_offscreen =
        zero_gl_mode && d3d12_full_cutover && !gNonInteractive &&
        (gHeadlessClient || requested_for_snapshot || native_world_only_snapshot);
    if (!allow_native_offscreen &&
        (   !gViewerWindow->getActive()
         || !gViewerWindow->getWindow()->getVisible()
         || gViewerWindow->getWindow()->getMinimized()
         || gNonInteractive))
    {
        // Clean up memory the pools may have allocated
        if (rebuild)
        {
            stop_glerror();
            gPipeline.rebuildPools();
            stop_glerror();
        }

        // <FS:ND> FIRE-15789; Make sure there's not backlog for thousands and thousands of beam objects
        LLHUDObject::renderAllForTimer();
        // </FS:ND>

        stop_glerror();
        if (!native_world_only_snapshot) gViewerWindow->returnEmptyPicks();
        stop_glerror();

        // We still need to update the teleport progress (to get changes done
        // in TP states, else the sim does not get the messages signaling the
        // agent's arrival). This fixes BUG-230616. HB
        if (gTeleportDisplay)
        {
            // true = minimized, do not show/update the TP screen. HB
            update_tp_display(true);
        }

        // Run texture subsystem to discard memory while backgrounded
        if (!gNonInteractive)
        {
            LL_PROFILE_ZONE_NAMED("Update Images");

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Class");
                LLViewerTexture::updateClass();
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Image Update Bump");
                if (!zero_gl_mode)
                {
                    gBumpImageList.updateImages();  // must be called before gTextureList version so that it's textures are thrown out first.
                }
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("List");
                F32 max_image_decode_time = 0.050f * gFrameIntervalSeconds.value();          // 50 ms/second decode time
                if (d3d12_full_cutover)
                {
                    max_image_decode_time = llclamp(0.025f * gFrameIntervalSeconds.value(), 0.00075f, 0.0015f);
                }
                else
                {
                    max_image_decode_time = llclamp(max_image_decode_time, 0.002f, 0.005f);  // min 2ms/frame, max 5ms/frame)
                }
                gTextureList.updateImages(max_image_decode_time);
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("GLTF Materials Cleanup");
                // remove dead gltf materials
                gGLTFMaterialList.flushMaterials();
            }

            firedodoPumpDirectNativeD3D12DeferredRetirements();
        }
        return;
    }

    gViewerWindow->checkSettings();

    if (!native_world_only_snapshot)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Picking");
        gViewerWindow->performPick();
    }

    LLAppViewer::instance()->pingMainloopTimeout("Display:CheckStates");
    if (!zero_gl_mode && !gGLManager.mIsDisabled)
    {
        LLGLState::checkStates();
    }

    //////////////////////////////////////////////////////////
    //
    // Logic for forcing window updates if we're in drone mode.
    //

    // *TODO: Investigate running display() during gHeadlessClient.  See if this early exit is needed DK 2011-02-18
    if (gHeadlessClient && !allow_native_offscreen)
    {
#if LL_WINDOWS
        static F32 last_update_time = 0.f;
        if ((gFrameTimeSeconds - last_update_time) > 1.f)
        {
            InvalidateRect((HWND)gViewerWindow->getPlatformWindow(), NULL, false);
            last_update_time = gFrameTimeSeconds;
        }
#elif LL_DARWIN
        // MBW -- Do something clever here.
#endif
        // Not actually rendering, don't bother.
        return;
    }


    //
    // Bail out if we're in the startup state and don't want to try to
    // render the world.
    //
    // <FS:Ansariel> Revert to original state to prevent flickering if login progress screen is disabled
    //if (LLStartUp::getStartupState() < STATE_PRECACHE)
    if (LLStartUp::getStartupState() < STATE_STARTED)
    // </FS:Ansariel>
    {
        LLAppViewer::instance()->pingMainloopTimeout("Display:Startup");
        display_startup();
        return;
    }

    if (!native_world_only_snapshot && !gCubeSnapshot)
    {
        firedodoBeginNativeD3D12UiFrame();
    }

    startupWorldTiming.mark("prelude");

    if (gShaderProfileFrame)
    {
        LLGLSLShader::initProfile();
    }

    //LLGLState::verify(false);

    /////////////////////////////////////////////////
    //
    // Update GL Texture statistics (used for discard logic?)
    //

    LLAppViewer::instance()->pingMainloopTimeout("Display:TextureStats");
    if (!zero_gl_mode)
    {
        stop_glerror();
    }

    LLImageGL::updateStats(gFrameTimeSeconds);

    static LLCachedControl<S32> avatar_name_tag_mode(gSavedSettings, "AvatarNameTagMode", 1);
    static LLCachedControl<S32> name_tag_show_group_titles(gSavedSettings, "GroupTitlesTagMode", 2 /*all group tags*/);
// <FS:CR> Aurora sim
    //LLVOAvatar::sRenderName = avatar_name_tag_mode;
    //LLVOAvatar::sRenderGroupTitles = avatar_name_tag_mode > 0 ? name_tag_show_group_titles : 0;;
    auto& world_instance = LLWorld::instance();
    LLVOAvatar::sRenderName = avatar_name_tag_mode > world_instance.getAllowRenderName() ? world_instance.getAllowRenderName() : avatar_name_tag_mode;
    LLVOAvatar::sRenderGroupTitles = LLVOAvatar::sRenderName > 0 ? name_tag_show_group_titles : 0;
// <FS:CR> Aurora sim

    gPipeline.mBackfaceCull = true;
    gFrameCount++;
    gRecentFrameCount++;
    if (gFocusMgr.getAppHasFocus())
    {
        gForegroundFrameCount++;
    }

    //////////////////////////////////////////////////////////
    //
    // Display start screen if we're teleporting, and skip render
    //

    if (gTeleportDisplay)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Teleport Display");
        LLAppViewer::instance()->pingMainloopTimeout("Display:Teleport");
        // Note: false = not minimized, do update the TP screen. HB
        update_tp_display(false);
    }
    else if(LLAppViewer::instance()->logoutRequestSent())
    {
        LLAppViewer::instance()->pingMainloopTimeout("Display:Logout");
        F32 percent_done = gLogoutTimer.getElapsedTimeF32() * 100.f / gLogoutMaxTime;
        if (percent_done > 100.f)
        {
            percent_done = 100.f;
        }

        if( LLApp::isExiting() )
        {
            percent_done = 100.f;
        }

        gViewerWindow->setProgressPercent( percent_done );
        gViewerWindow->setProgressMessage(std::string());
    }
    else
    if (gRestoreGL)
    {
        LLAppViewer::instance()->pingMainloopTimeout("Display:RestoreGL");
        F32 percent_done = gRestoreGLTimer.getElapsedTimeF32() * 100.f / RESTORE_GL_TIME;
        if( percent_done > 100.f )
        {
            gViewerWindow->setShowProgress(false,false);
            gRestoreGL = false;
        }
        else
        {

            if( LLApp::isExiting() )
            {
                percent_done = 100.f;
            }

            gViewerWindow->setProgressPercent( percent_done );
        }
        gViewerWindow->setProgressMessage(std::string());
    }

    // <FS::Ansariel> Draw Distance stepping; originally based on SpeedRez by Henri Beauchamp, licensed under LGPL
    // Progressively increase draw distance after TP when required.
    static LLCachedControl<F32> renderFarClip(gSavedSettings, "RenderFarClip");
    if (gSavedDrawDistance > 0.0f && gAgent.getTeleportState() == LLAgent::TELEPORT_NONE)
    {
        if (gLastDrawDistanceStep != renderFarClip())
        {
            LLPresetsManager::instance().setIsDrawDistanceSteppingActive(false);
            gSavedDrawDistance = 0.0f;
            gLastDrawDistanceStep = 0.0f;
            gSavedSettings.setF32("FSSavedRenderFarClip", 0.0f);
        }

        if (gTeleportArrivalTimer.getElapsedTimeF32() >=
            (F32)gSavedSettings.getU32("FSRenderFarClipSteppingInterval"))
        {
            gTeleportArrivalTimer.reset();
            F32 current = gSavedSettings.getF32("RenderFarClip");
            if (gSavedDrawDistance > current)
            {
                current *= 2.0f;
                if (current > gSavedDrawDistance)
                {
                    current = gSavedDrawDistance;
                }
                gSavedSettings.setF32("RenderFarClip", current);
                gLastDrawDistanceStep = current;
            }
            if (current >= gSavedDrawDistance)
            {
                LLPresetsManager::instance().setIsDrawDistanceSteppingActive(false);
                gSavedDrawDistance = 0.0f;
                gLastDrawDistanceStep = 0.0f;
                gSavedSettings.setF32("FSSavedRenderFarClip", 0.0f);
            }
        }
    }
    // </FS::Ansariel>

    //////////////////////////
    //
    // Prepare for the next frame
    //

    /////////////////////////////
    //
    // Update the camera
    //
    //

    LLAppViewer::instance()->pingMainloopTimeout("Display:Camera");
    if (LLViewerCamera::instanceExists())
    {
        LLViewerCamera::getInstance()->setZoomParameters(zoom_factor, subfield);
        LLViewerCamera::getInstance()->setNear(MIN_NEAR_PLANE);
    }

    //////////////////////////
    //
    // clear the next buffer
    // (must follow dynamic texture writing since that uses the frame buffer)
    //

    if (gDisconnected)
    {
        LLAppViewer::instance()->pingMainloopTimeout("Display:Disconnected");
        render_ui();
        swap();
        gShiftFrame = false;
        return;
    }

    const bool fullscreen_logout_progress = !for_snapshot && !requested_for_snapshot && !native_world_only_snapshot &&
        !gCubeSnapshot && !gRestoreGL && gViewerWindow && gViewerWindow->getShowProgress() &&
        LLAppViewer::instance() && LLAppViewer::instance()->hasSavedFinalSnapshot();
    if (fullscreen_logout_progress)
    {
        LLAppViewer::instance()->pingMainloopTimeout("Display:LogoutProgress");
        render_ui(zoom_factor, subfield);
        swap();
        gShiftFrame = false;
        return;
    }

    //////////////////////////
    //
    // Set rendering options
    //
    //
    LLAppViewer::instance()->pingMainloopTimeout("Display:RenderSetup");
    if (!zero_gl_mode)
    {
        stop_glerror();
    }

    // <FS:Firedodo> NVIDIA Reflex Frame Simulation Marker & Sleep (fallback if doFrame did not run it before gatherInput)
    {
        extern bool firedodoBeginFrameReflexIfPending(U64 frameNumber) noexcept;
        if (firedodoBeginFrameReflexIfPending(static_cast<U64>(gFrameCount)))
        {
            {
                llrt_telemetry::Scope reflexCPU(llrt_telemetry::Stage::FrameReflex);
                FiredodoRenderBridge::getInstance().sleepReflex();
            }
            FiredodoRenderBridge::getInstance().setLatencyMarker(0); // SIMULATION_START
        }
    }
    // </FS:Firedodo>

    ///////////////////////////////////////
    //
    // Slam lighting parameters back to our defaults.
    // Note that these are not the same as GL defaults...

    if (!zero_gl_mode)
    {
        stop_glerror();
        gGL.setAmbientLightColor(LLColor4::white);
        stop_glerror();
    }

    /////////////////////////////////////
    //
    // Render
    //
    // Actually push all of our triangles to the screen.
    //

    // do render-to-texture stuff here
    if (!native_world_only_snapshot &&
        gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_DYNAMIC_TEXTURES) && !for_snapshot)
    {
        if (!d3d12_full_cutover || FiredodoDynamicTextureInspector::anyInstanceActuallyNeedsRender())
        {
            LLAppViewer::instance()->pingMainloopTimeout("Display:DynamicTextures");
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Update Dynamic Textures");
            (void)LLViewerDynamicTexture::updateAllInstances();
        }
    }

    gViewerWindow->setup3DViewport();

    gPipeline.resetFrameStats();    // Reset per-frame statistics.
    startupWorldTiming.mark("frame-state");

    // <FS:Firedodo> R88 (B14): Mark finalized camera/viewport pose before NVIDIA Reflex Simulation End
    FiredodoRenderBridge::getInstance().setLatencyMarker(17); // PCL eCameraConstructed
    FiredodoRenderBridge::getInstance().setLatencyMarker(1); // SIMULATION_END
    // </FS:Firedodo>

    if (!gDisconnected && !LLApp::isExiting())
    {
        preludeCPU.finish();
        llrt_telemetry::Scope prepareCPU(llrt_telemetry::Stage::DisplayPrepare);
        startupWorldTiming.mark("hero-probes");

        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("display - 1");
        LLAppViewer::instance()->pingMainloopTimeout("Display:Update");
        if (gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_HUD))
        { //don't draw hud objects in this frame
            gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_HUD);
        }

        if (gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_HUD_PARTICLES))
        { //don't draw hud particles in this frame
            gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_HUD_PARTICLES);
        }

        FiredodoCameraLateralProjection camera_projection{};
        FiredodoCameraLateralProjection* camera_projection_out = nullptr;
#if LL_WINDOWS
        if (stock_snapshot_projection && requested_for_snapshot && zero_gl_mode &&
            d3d12_full_cutover && !gCubeSnapshot)
        {
            camera_projection_out = &camera_projection;
        }
        else if (!requested_for_snapshot && !native_world_only_snapshot && !gCubeSnapshot &&
                 zero_gl_mode && d3d12_full_cutover && zoom_factor == 1.f && subfield == 0)
        {
            camera_projection.mainWorld = true;
            camera_projection_out = &camera_projection;
        }
#else
        (void)stock_snapshot_projection;
#endif
        stop_glerror();
        display_update_camera(camera_projection_out);
        stop_glerror();

        struct ScopedEnvironmentProfile
        {
            using Sample = firedodo_display_environment::Sample;
            std::optional<Sample> sample;
            Sample* previous = firedodo_display_environment::current;

            ScopedEnvironmentProfile(bool enabled, bool snapshot, int tile)
            {
                if (enabled) sample.emplace(Sample{LLFrameTimer::getFrameCount(), snapshot, tile});
                if (sample || previous) firedodo_display_environment::current = sample ? &*sample : nullptr;
            }

            ~ScopedEnvironmentProfile()
            {
                if (sample || previous) firedodo_display_environment::current = previous;
                if (!sample) return;
                const auto& row = *sample;
                LL_INFOS("Firedodo") << "D3D12DisplayEnvironment v=1"
                    << " viewerFrame=" << row.viewerFrame << " snapshot=" << static_cast<U32>(row.snapshot)
                    << " tile=" << row.tile << " updates=" << row.updates
                    << " waterBuilds=" << row.waterBuilds << " skyBuilds=" << row.skyBuilds
                    << " dirtyWrites=" << row.dirtyWrites << " legacyLookups=" << row.legacyLookups
                    << " legacyFields=" << row.legacyFields << " legacySkyReads=" << row.legacySkyReads
                    << " fallbacks=" << row.fallbacks << " publications=" << row.publications
                    << " constantPacks=" << row.constantPacks << " shaderRefreshes=" << row.shaderRefreshes
                    << " hudRefreshes=" << row.hudRefreshes << " hudBlendRefreshes=" << row.hudBlendRefreshes
                    << " waterNs=" << row.waterNs << " skyNs=" << row.skyNs
                    << " invalidationNs=" << row.invalidationNs << " lookupNs=" << row.lookupNs << LL_ENDL;
            }
        };
#if LL_WINDOWS
        static const bool profileEnvironment = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_DISPLAY_ENVIRONMENT");
            return value && value[0] == '1' && value[1] == '\0';
        }();
#else
        constexpr bool profileEnvironment = false;
#endif
        ScopedEnvironmentProfile environmentProfile(profileEnvironment && worldStarted && zero_gl_mode &&
            d3d12_full_cutover && LLPipeline::sRenderDeferred && !LLPipeline::CameraOffset &&
            !gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
            !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
            !gPipeline.mHeroProbeManager.isRenderingPlanarMirror(), requested_for_snapshot, subfield);

        std::optional<FiredodoWorldEepLighting> worldEepLighting;
#if LL_WINDOWS
        static const bool forceLegacyWorldEep = [] {
            const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_EEP_LIGHTING");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        static const bool observeTypedEep = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROBE_WORLD_EEP_LIGHTING");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        // The timing observer alone still measures the original uniform-vector reader.
        const bool useLegacyWorldEep = profileEnvironment && (!observeTypedEep || forceLegacyWorldEep);
        if (!useLegacyWorldEep && worldStarted && zero_gl_mode &&
            d3d12_full_cutover && LLPipeline::sRenderDeferred && !gSnapshot && !for_snapshot &&
            !requested_for_snapshot && !native_world_only_snapshot && zoom_factor == 1.f && subfield == 0 &&
            !LLPipeline::CameraOffset && !gCubeSnapshot && !LLPipeline::sReflectionRender &&
            !LLPipeline::sShadowRender && !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
            !gPipeline.mHeroProbeManager.isRenderingPlanarMirror())
        {
            worldEepLighting.emplace();
        }
#endif
        auto* eepLighting = worldEepLighting ? &*worldEepLighting : nullptr;
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Env Update");
            // update all the sky/atmospheric/water settings
            LLEnvironment::instance().update(&camera, worldEepLighting ? &*worldEepLighting : nullptr);
        }

        // Admit the one-frame cached-self route only after the actual world
        // camera/environment update, and before its same-frame shadow capture.
        if (!native_world_only_snapshot && !for_snapshot && !requested_for_snapshot) {
            static LLCachedControl<bool> regressionOnce(gSavedSettings,"RenderExperimentalD3D12NativeRegressionSuiteOnce",false);
            const bool requested=regressionOnce();
            if(requested) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeRegressionSuiteOnce",false);
            FiredodoRenderBridge::getInstance().tickNativeRegressionSuite(requested);
        }
        FiredodoRenderBridge::getInstance().pollNativeImpostorSelfSceneRequest();
        FiredodoRenderBridge::getInstance().pollNativeImpostorWorldPreparation();

        // Freeze native cache/geometry choices before geometry rebuild and
        // attachment culling. Every exit restores normal avatar classification.
        struct NativeImpostorGeometryFrameScope
        {
            FiredodoRenderBridge& bridge;
            bool owns=false;
            ~NativeImpostorGeometryFrameScope() { if(owns) bridge.endNativeImpostorGeometryFrame(); }
        } nativeImpostorGeometryFrame{FiredodoRenderBridge::getInstance()};
        LLViewerCamera::sCurCameraID=LLViewerCamera::CAMERA_WORLD;
        if(!gSnapshot) nativeImpostorGeometryFrame.owns=
            nativeImpostorGeometryFrame.bridge.beginNativeImpostorGeometryFrame(LLFrameTimer::getFrameCount());

        static LLCachedControl<bool> nativeImpostorWorldDepthSceneOnce(gSavedSettings,
            "RenderExperimentalD3D12NativeImpostorWorldDepthScenePresentOnce", false);
        static LLCachedControl<bool> nativeImpostorOnce(gSavedSettings,
            "RenderExperimentalD3D12NativeImpostorCaptureOnce", false);
        static LLCachedControl<bool> nativeWaterSceneOnce(gSavedSettings,
            "RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce", false);
        static LLCachedControl<bool> nativeVegetationSceneOnce(gSavedSettings,
            "RenderExperimentalD3D12NativeSkyTerrainVegetationWaterDLSSPresentOnce", false);
        static LLCachedControl<bool> nativeImpostorSelfSceneOnce(gSavedSettings,
            "RenderExperimentalD3D12NativeImpostorSelfScenePresentOnce", false);
        static LLCachedControl<bool> nativeImpostorSelfDepthSceneOnce(gSavedSettings,
            "RenderExperimentalD3D12NativeImpostorSelfDepthScenePresentOnce", false);
        const auto legacyDiagnosticCaptureRequested = [&] {
            return nativeImpostorOnce() || nativeImpostorSelfSceneOnce() || nativeImpostorSelfDepthSceneOnce() ||
                nativeWaterSceneOnce() || nativeVegetationSceneOnce();
        };
        const auto canDisplayNativeSky = [&] {
            return worldStarted && d3d12_full_cutover && zero_gl_mode && LLPipeline::sRenderDeferred &&
                !gRestoreGL && !(LLAppViewer::instance()->logoutRequestSent() && LLAppViewer::instance()->hasSavedFinalSnapshot()) &&
                !legacyDiagnosticCaptureRequested() && !nativeImpostorWorldDepthSceneOnce() &&
                !nativeImpostorGeometryFrame.bridge.nativeImpostorWorldPreparationNeedsSource() &&
                !nativeImpostorGeometryFrame.bridge.nativeImpostorContinuousNeedsSource();
        };
        const bool skyGeometryQueueView = requested_for_snapshot
            ? gSnapshot && stock_snapshot_projection && !gDisplaySwapBuffers
            : !gSnapshot && !native_world_only_snapshot && zoom_factor == 1.f && subfield == 0;

        // *TODO: merge these two methods
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("HUD Update");
            LLHUDManager::getInstance()->updateEffects();
            LLHUDObject::updateAll();
            stop_glerror();
        }

        using GeometryProfile = firedodo_display_geometry::Sample;
        std::optional<GeometryProfile> geometryProfile;
#if LL_WINDOWS
        static const bool profileDisplayGeometry = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_DISPLAY_GEOMETRY");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        if (profileDisplayGeometry && worldStarted && zero_gl_mode && d3d12_full_cutover &&
            !requested_for_snapshot && !for_snapshot && !native_world_only_snapshot && zoom_factor == 1.f && subfield == 0 &&
            firedodoCanUseFinalWorldGroups())
        {
            geometryProfile.emplace();
            geometryProfile->viewerFrame = LLFrameTimer::getFrameCount();
            geometryProfile->rebuildRequested = rebuild;
            geometryProfile->start = gPipeline.displayGeometryQueues();
        }
#endif
        auto* const geometrySample = geometryProfile ? &*geometryProfile : nullptr;
#if LL_WINDOWS
        using firedodo_display_geometry::ClassicUv1Phase;
        using firedodo_display_geometry::ScopedClassicUv1;
        struct ClassicUv1DisplaySample
        {
            ClassicUv1Phase queues, sort;
        };
        std::optional<ClassicUv1DisplaySample> classicUv1;
        if (geometrySample && !LLDrawPoolAlpha::sShowDebugAlpha)
        {
            classicUv1.emplace();
        }
#endif
        using firedodo_display_geometry::measure;
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Update Geom");
#if LL_WINDOWS
            const ScopedClassicUv1 profileClassicUv1(classicUv1 ? &classicUv1->queues : nullptr);
#endif
            // Interactive frames share a bounded creation/rebuild budget so
            // a previous slow frame cannot amplify the next streaming hitch.
            // The pipeline bypasses time slicing for gSnapshot, keeping queued
            // geometry from appearing progressively across snapshot tiles.
            const F32 max_geom_update_time = 0.005f;
            LLTimer geometry_timer;
            measure(geometrySample, &GeometryProfile::create,
                [&] { gPipeline.createObjects(max_geom_update_time * 0.25f); });
            measure(geometrySample, &GeometryProfile::partition, [&] { gPipeline.processPartitionQ(); });
            const F32 remaining = llmax(0.f, max_geom_update_time - geometry_timer.getElapsedTimeF32().value());
            const bool nativeSkyQueue = skyGeometryQueueView && canDisplayNativeSky();
            measure(geometrySample, &GeometryProfile::geometry, [&] { gPipeline.updateGeom(remaining, nativeSkyQueue); });
            if (geometrySample) geometrySample->afterGeometry = gPipeline.displayGeometryQueues();
            stop_glerror();
        }

        if (!native_world_only_snapshot)
        {
#if LL_WINDOWS
            const ScopedClassicUv1 profileClassicUv1(classicUv1 ? &classicUv1->queues : nullptr);
#endif
            measure(geometrySample, &GeometryProfile::queue, [&] { gPipeline.updateGL(geometrySample); });
        }
        startupWorldTiming.mark("geometry-update");

        stop_glerror();

        LLAppViewer::instance()->pingMainloopTimeout("Display:Cull");

        //Increment drawable frame counter
        LLDrawable::incrementVisible();

        const auto* snapshotProbe = stock_snapshot_projection && requested_for_snapshot
            ? sSnapshotGroupsProbe : nullptr;
        if (snapshotProbe && snapshotProbe->lateBridgeForTest && snapshotProbe->beforeRegionCullForTest &&
            firedodoCanUseSnapshotFinalGroups())
        {
            snapshotProbe->beforeRegionCullForTest(*snapshotProbe->lateBridgeForTest);
        }
        LLSpatialGroup::sNoDelete = true;
        LLTexUnit::sWhiteTexture = LLViewerFetchedTexture::sWhiteImagep->getTexName();

        S32 occlusion = 0;
        LLPipeline::sUseOcclusion = 0;
        gDepthDirty = false;

        if (!zero_gl_mode && !gGLManager.mIsDisabled)
        {
            LLGLState::checkStates();
        }

        static LLCullResult result;
        LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;
        LLPipeline::sUnderWaterRender = LLViewerCamera::getInstance()->cameraUnderWater();
        FiredodoSnapshotCullTile snapshotCull;
        std::optional<FiredodoSnapshotRegionCullRoute> snapshotRegionProof;
        std::optional<FiredodoSnapshotStateSortRoute> snapshotSortProof;
        if (stock_snapshot_projection && requested_for_snapshot && firedodoCanUseSnapshotFinalGroups())
        {
            static thread_local U64 nextSnapshotGroupCapture = 0;
            snapshotCull.capture = ++nextSnapshotGroupCapture;
            snapshotCull.viewerFrame = LLFrameTimer::getFrameCount();
            if (const auto* probe = sSnapshotGroupsProbe)
            {
                if (probe->profileRegionCull)
                {
                    snapshotCull.regionProof = &snapshotRegionProof.emplace();
                    snapshotCull.watchedRegionGroup = probe->watchedRegionGroup;
                    snapshotCull.forceLegacyRegionCull = probe->forceLegacyRegionCull;
                }
                if (probe->profileStateSort)
                {
                    snapshotCull.stateSortProof = &snapshotSortProof.emplace();
                    snapshotCull.watchedNestedGroup = probe->watchedNestedGroup;
                    snapshotCull.forceLegacyStateSort = probe->forceLegacyStateSort;
                    snapshotCull.postSortRebuildForTest = probe->postSortRebuildForTest;
                    snapshotCull.directDrawablesForTest = probe->directDrawablesForTest;
                }
            }
        }
        const bool nativeSkyDisplay = canDisplayNativeSky();
        FiredodoSkyCullRow* skyCullRow = nullptr;
        if (auto* proof = sSkyCullProof)
        {
            if (proof->count < proof->rows.size())
            {
                skyCullRow = &proof->rows[proof->count++];
                *skyCullRow = {};
                skyCullRow->viewerFrame = LLFrameTimer::getFrameCount();
                skyCullRow->subfield = static_cast<U32>(subfield);
                skyCullRow->cameraOffset = LLPipeline::CameraOffset;
                skyCullRow->snapshot = requested_for_snapshot;
                skyCullRow->freshSnapshot = native_world_only_snapshot;
                skyCullRow->forceLegacy = proof->forceLegacy;
            }
            else proof->overflow = true;
        }
        gPipeline.updateCull(*LLViewerCamera::getInstance(), result, false,
                             snapshotCull.capture != 0 ? &snapshotCull : nullptr, nativeSkyDisplay, skyCullRow);
        startupWorldTiming.mark("cull");
        stop_glerror();

        if (!zero_gl_mode && !gGLManager.mIsDisabled)
        {
            LLGLState::checkStates();
        }

        LLAppViewer::instance()->pingMainloopTimeout("Display:Swap");

        prepareCPU.finish();
        {
            llrt_telemetry::Scope shadowsCPU(llrt_telemetry::Stage::DisplayShadows);
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("display - 2")
            gPipeline.resizeScreenTexture();
            if (gResizeScreenTexture)
            {
                gResizeScreenTexture = false;
            }

            gGL.setColorMask(true, true);

            if (!zero_gl_mode && !gGLManager.mIsDisabled)
            {
                LLGLState::checkStates();
            }

            if (!native_world_only_snapshot && !for_snapshot)
            {
                // Select depth mode before the ordinary full-scene flag is
                // peeked by this frame's sun-shadow and source captures.
                if(nativeImpostorWorldDepthSceneOnce()) {
                    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeImpostorWorldDepthScenePresentOnce",false);
                    FiredodoRenderBridge::getInstance().beginNativeImpostorWorldDepthSceneRequest();
                }
                // Peek the main request before source generation; its existing
                // main-scene arm remains responsible for consuming those flags.
                static LLCachedControl<bool> nativeImpostorContinuous(gSavedSettings,
                    "RenderExperimentalD3D12NativeImpostors",false);
                const bool anyLegacyDiagnosticCapture = legacyDiagnosticCaptureRequested();
                auto* const dispatchProof = firedodo_legacy_main_dispatch::active;
                const bool nativeShadowDispatch = firedodoIsNativeD3D12ZeroGlModeActive() && !anyLegacyDiagnosticCapture;
                if (dispatchProof)
                {
                    static thread_local U64 generation = 0;
                    dispatchProof->generation = ++generation;
                    dispatchProof->viewerFrame = LLFrameTimer::getFrameCount();
                    dispatchProof->actualWorldEligible = worldStarted && !requested_for_snapshot &&
                        firedodoCanUseFinalWorldGroups();
                    dispatchProof->legacyShadowWouldBeEligible = gFrameCount > 1 && !for_snapshot &&
                        LLPipeline::sRenderDeferred && LLPipeline::RenderShadowDetail > 0;
                    ++dispatchProof->shadowDecisions;
                }
                if (nativeShadowDispatch)
                {
                    if (dispatchProof) ++dispatchProof->nativeShadowSkips;
                    startupWorldTiming.mark("shadow-prepare");
                    startupWorldTiming.mark("shadow-maps");
                    LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;
                    startupWorldTiming.mark("impostors");
                }
                else
                {
                    if (dispatchProof) ++dispatchProof->legacyPreparations;
                    auto& impostorBridge=FiredodoRenderBridge::getInstance();
                    // Select before shadow generation. Only an admitted source frame
                    // may collect its caster bank; the setting alone never arms it.
                    const bool continuousImpostors=impostorBridge.prepareNativeImpostorUpdates(LLFrameTimer::getFrameCount(),
                        nativeImpostorContinuous(),anyLegacyDiagnosticCapture);
                    startupWorldTiming.mark("shadow-prepare");
                    if (gFrameCount > 1 && !for_snapshot)
                    { //for some reason, ATI 4800 series will error out if you
                      //try to generate a shadow before the first frame is through
                        gPipeline.generateSunShadow(*LLViewerCamera::getInstance());
                    }
                    startupWorldTiming.mark("shadow-maps");

                    LLVertexBuffer::unbind();

                    if (!zero_gl_mode && !gGLManager.mIsDisabled)
                    {
                        LLGLState::checkStates();
                    }

                    glm::mat4 proj = get_current_projection();
                    glm::mat4 mod = get_current_modelview();

                    // Sun/spot shadows leave their camera ID installed. The stock
                    // updateImpostors selects WORLD, but explicit source requests
                    // now precede it and need the same phase transition.
                    LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;

                    const bool captureSelf=nativeImpostorOnce();
                    if(nativeImpostorSelfSceneOnce() || nativeImpostorSelfDepthSceneOnce())
                    {
                        const bool preserveDepth=nativeImpostorSelfDepthSceneOnce();
                        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeImpostorSelfScenePresentOnce",false);
                        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeImpostorSelfDepthScenePresentOnce",false);
                        if(isAgentAvatarValid())
                            impostorBridge.beginNativeImpostorSelfSceneRequest(gAgentAvatarp->getID(),gAgentAvatarp.get(),preserveDepth);
                    }
                    const bool captureSelfScene=impostorBridge.nativeImpostorSelfSceneWantsSource();
                    const bool diagnosticImpostors=captureSelf || captureSelfScene ||
                        impostorBridge.nativeImpostorWorldPreparationNeedsSource() || nativeWaterSceneOnce() || nativeVegetationSceneOnce();
                    const bool earlyArmed=impostorBridge.armNativeImpostorCapture(LLFrameTimer::getFrameCount(),
                        diagnosticImpostors || continuousImpostors);
                    if(continuousImpostors && !earlyArmed) impostorBridge.endNativeImpostorUpdates();
                    if(captureSelf || captureSelfScene)
                    {
                        if(captureSelf) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeImpostorCaptureOnce",false);
                        if(earlyArmed && isAgentAvatarValid()) gPipeline.generateImpostor(gAgentAvatarp);
                        if(captureSelfScene && isAgentAvatarValid())
                            impostorBridge.completeNativeImpostorSelfSceneSource(gAgentAvatarp->getID(),gAgentAvatarp.get());
                        else if(captureSelfScene)
                            impostorBridge.cancelNativeImpostorSelfSceneRequest("self-scene-agent-not-valid");
                    }
                    if(earlyArmed) impostorBridge.captureNativeImpostorWorldPreparationSource();
                    const bool ranGlImpostors = (earlyArmed || diagnosticImpostors || continuousImpostors);
                    if (ranGlImpostors)
                    {
                        LLVOAvatar::updateImpostors();
                    }
                    firedodoCancelImpostorViewerCapture("impostor-update-complete");
                    impostorBridge.disarmNativeImpostorCapture();
                    startupWorldTiming.mark("impostors");

                    set_current_projection(proj);
                    set_current_modelview(mod);
                    gViewerWindow->setup3DViewport();
                    if (ranGlImpostors)
                    {
                        gGL.matrixMode(LLRender::MM_PROJECTION);
                        gGL.loadMatrix(glm::value_ptr(proj));
                        gGL.matrixMode(LLRender::MM_MODELVIEW);
                        gGL.loadMatrix(glm::value_ptr(mod));
                        gViewerWindow->setup3DViewport();
                        if (!zero_gl_mode && !gGLManager.mIsDisabled)
                        {
                            LLGLState::checkStates();
                        }
                    }
                }
            }
        }
        startupWorldTiming.mark("shadow-finish");

        //////////////////////////////////////
        //
        // Update images, using the image stats generated during object update/culling
        //
        // Can put objects onto the retextured list.
        //
        // Doing this here gives hardware occlusion queries extra time to complete
        LLAppViewer::instance()->pingMainloopTimeout("Display:UpdateImages");

        {
            llrt_telemetry::Scope imagesCPU(llrt_telemetry::Stage::DisplayImages);
            LL_PROFILE_ZONE_NAMED("Update Images");

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Class");
                LLViewerTexture::updateClass();
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Image Update Bump");
                if (!zero_gl_mode)
                {
                    gBumpImageList.updateImages();  // must be called before gTextureList version so that it's textures are thrown out first.
                }
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("List");
                F32 max_image_decode_time = 0.050f*gFrameIntervalSeconds.value(); // 50 ms/second decode time
                if (d3d12_full_cutover)
                {
                    const bool d3d12_image_cold_start =
                        traceWorld ||
                        gTeleportDisplay ||
                        (gAgent.getTeleportState() != LLAgent::TELEPORT_NONE);
                    max_image_decode_time = d3d12_image_cold_start
                        ? llclamp(max_image_decode_time, 0.0025f, 0.0035f)
                        : llclamp(0.050f * gFrameIntervalSeconds.value(), 0.0020f, 0.0035f);
                }
                else
                {
                    max_image_decode_time = llclamp(max_image_decode_time, 0.004f, 0.008f);
                }
                gTextureList.updateImages(max_image_decode_time);
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("GLTF Materials Cleanup");
                //remove dead gltf materials
                gGLTFMaterialList.flushMaterials();
            }
        }

        if (!zero_gl_mode && !gGLManager.mIsDisabled)
        {
            LLGLState::checkStates();
        }

        ///////////////////////////////////
        //
        // StateSort
        //
        // Responsible for taking visible objects, and adding them to the appropriate draw orders.
        // In the case of alpha objects, z-sorts them first.
        // Also creates special lists for outlines and selected face rendering.
        //
        startupWorldTiming.mark("images");
        LLAppViewer::instance()->pingMainloopTimeout("Display:StateSort");
        llrt_telemetry::Scope sortCPU(llrt_telemetry::Stage::DisplaySort);
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("display - 4")
            LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;
            if (firedodoCanUseFinalWorldGroups())
            {
                const U32 viewerFrame = LLFrameTimer::getFrameCount();
                result.requestWorldBeaconFaces(viewerFrame);
                result.requestWorldAlphaInput(viewerFrame);
                result.requestWorldAlphaInput(viewerFrame, LLCullResult::WorldAlphaKind::Rigged);
                for (std::size_t i = 0; i < LLCullResult::WORLD_CLASSIC_INPUT_PASSES.size(); ++i)
                {
                    result.requestWorldClassicInput(viewerFrame, static_cast<LLCullResult::WorldClassicInputKind>(i));
                }
            }
            if (snapshotCull.capture != 0 && snapshotProbe && snapshotProbe->lateBridgeForTest &&
                snapshotProbe->beforeStateSortForTest && firedodoCanUseSnapshotFinalGroups())
            {
                snapshotProbe->beforeStateSortForTest(*snapshotProbe->lateBridgeForTest, result);
            }
#if LL_WINDOWS
            const ScopedClassicUv1 profileClassicUv1(classicUv1 ? &classicUv1->sort : nullptr);
#endif
            gPipeline.stateSort(camera, result, nullptr, snapshotCull.capture != 0 ? &snapshotCull : nullptr,
                                nullptr, skyCullRow, requested_for_snapshot && skyGeometryQueueView && nativeSkyDisplay);
            stop_glerror();

            if (rebuild)
            {
                //////////////////////////////////////
                //
                // rebuildPools
                //
                //
                measure(geometrySample, &GeometryProfile::pools, [&] { gPipeline.rebuildPools(geometrySample); });
                stop_glerror();
            }
        }

        sortCPU.finish();
        if (geometrySample)
        {
            const auto& g = *geometrySample;
            LL_INFOS("Firedodo") << "D3D12DisplayGeometry v=1 viewerFrame=" << g.viewerFrame
                << " rebuild=" << static_cast<U32>(g.rebuildRequested)
                << " createCalls=" << g.create.calls << " partitionCalls=" << g.partition.calls
                << " geometryCalls=" << g.geometry.calls << " queueCalls=" << g.queue.calls
                << " poolCalls=" << g.pools.calls << " poolVisits=" << g.poolVisits << " poolsRemoved=" << g.poolsRemoved
                << " createStart=" << g.start.create << " partitionStart=" << g.start.partition
                << " drawableStart=" << g.start.drawables << " groupStart=" << g.start.groups
                << " createEnd=" << g.afterGeometry.create << " partitionEnd=" << g.afterGeometry.partition
                << " drawableEnd=" << g.afterGeometry.drawables << " groupEnd=" << g.afterGeometry.groups
                << " queueStart=" << g.queueStart << " queueEnd=" << g.queueEnd
                << " avatarJobs=" << g.avatar.calls << " terrainJobs=" << g.terrain.calls
                << " parcelJobs=" << g.parcel.calls << " otherJobs=" << g.other.calls
                << " avatarDirty=" << g.avatarDirtyUpdates << " terrainDirty=" << g.terrainDirtyUpdates
                << " createNs=" << g.create.wallNs << " partitionNs=" << g.partition.wallNs
                << " geometryNs=" << g.geometry.wallNs << " queueNs=" << g.queue.wallNs << " poolsNs=" << g.pools.wallNs
                << " avatarNs=" << g.avatar.wallNs << " terrainNs=" << g.terrain.wallNs
                << " parcelNs=" << g.parcel.wallNs << " otherNs=" << g.other.wallNs << LL_ENDL;
        }
#if LL_WINDOWS
        if (classicUv1)
        {
            // Keep the existing display geometry wire format stable for its verifier.
            LL_INFOS("Firedodo") << "D3D12DisplayClassicUv1 v=1 viewerFrame=" << geometrySample->viewerFrame;
            const auto appendPhase = [&](const char* phase, const ClassicUv1Phase& data)
            {
                const auto appendRebuilds = [&](const char* skin, const ClassicUv1Phase::Rebuilds& rebuilds)
                {
                    constexpr const char* names[] = {"Full", "UvOnly", "Partial"};
                    for (std::size_t i = 0; i < rebuilds.size(); ++i)
                    {
                        const auto& work = rebuilds[i];
                        LL_CONT << ' ' << phase << skin << names[i] << '='
                                << work.readyUv.calls << ',' << work.readyUv.wallNs << ','
                                << work.exclusiveMatrix.calls << ',' << work.exclusiveMatrix.wallNs << ','
                                << work.overwrite.calls << ',' << work.overwrite.wallNs << ','
                                << work.vertices << ',' << work.writeBindFailures;
                    }
                };
                appendRebuilds("Unrigged", data.unrigged);
                appendRebuilds("Rigged", data.rigged);
            };
            appendPhase("queues", classicUv1->queues);
            appendPhase("sort", classicUv1->sort);
            LL_CONT << LL_ENDL;
        }
#endif
        startupWorldTiming.mark("state-sort");
        LLPipeline::sUseOcclusion = occlusion;

        {
            LLAppViewer::instance()->pingMainloopTimeout("Display:Sky");
            LL_PROFILE_ZONE_NAMED_CATEGORY_ENVIRONMENT("update sky"); //LL_RECORD_BLOCK_TIME(FTM_UPDATE_SKY);
            gSky.updateSky();
        }

        LLAppViewer::instance()->pingMainloopTimeout("Display:RenderStart");

        LLPipeline::sUnderWaterRender = LLViewerCamera::getInstance()->cameraUnderWater();

// <FS:CR> Aurora Sim
        if (!LLWorld::getInstance()->getAllowRenderWater())
        {
            LLPipeline::sUnderWaterRender = false;
        }
// </FS:CR> Aurora Sim
        if (!zero_gl_mode && !gGLManager.mIsDisabled)
        {
            LLGLState::checkStates();
        }

        stop_glerror();

        gGL.setColorMask(true, false);

        startupWorldTiming.mark("sky-render-setup");
        llrt_telemetry::Scope geometryCPU(llrt_telemetry::Stage::DisplayGeometry);
        const bool d3d12_full_cutover = !gCubeSnapshot;

        LLAppViewer::instance()->pingMainloopTimeout("Display:RenderGeom");

        if (!(LLAppViewer::instance()->logoutRequestSent() && LLAppViewer::instance()->hasSavedFinalSnapshot())
                && !gRestoreGL)
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("display - 5")
            LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;

            gGL.setColorMask(true, true);
            if (const auto hook = sMainProjectionHookForTest;
                hook && camera_projection_out && camera_projection_out->mainWorld)
            {
                hook(*camera_projection_out);
            }
            if (snapshotCull.capture != 0 && snapshotCull.viewerFrame == LLFrameTimer::getFrameCount() &&
                firedodoCanUseSnapshotFinalGroups())
            {
                const U64 capture = snapshotCull.capture;
                const U32 viewerFrame = snapshotCull.viewerFrame;
                const auto sorted = firedodoMakeFinalWorldGroups(result, viewerFrame);
                FiredodoSnapshotCullGroups completed{viewerFrame, capture, sorted.visible, sorted.drawable};
                FiredodoSnapshotGroupInvocation snapshot{capture, &completed};
                snapshot.drawInputs = {capture, viewerFrame, &result};
                if (auto* probe = sSnapshotGroupsProbe)
                {
                    snapshot.forceLegacy = probe->mode == FiredodoSnapshotGroupsProbe::Mode::Legacy;
                    if (probe->count < probe->rows.size())
                    {
                        if (probe->mode == FiredodoSnapshotGroupsProbe::Mode::StaleEarlierTile &&
                            subfield > 0 && probe->count > 0)
                        {
                            const auto& earlier = probe->rows[probe->count - 1];
                            if (earlier.recorded && earlier.groups.viewerFrame == viewerFrame)
                            {
                                // Offer an expired tile identity without retaining its borrowed storage.
                                completed = {viewerFrame, earlier.capture, {}, {}};
                            }
                        }
                        snapshot.proof = &probe->rows[probe->count++];
                        *snapshot.proof = {};
                        snapshot.proof->tile = subfield;
                        if (probe->profileDrawInputs)
                        {
                            snapshot.drawInputs.proof = &snapshot.proof->drawInputs;
                            snapshot.drawInputs.watched = probe->watchedDrawInput;
                            snapshot.drawInputs.forceLegacy = probe->forceLegacyDrawInputs;
                        }
                        if (snapshotRegionProof)
                        {
                            snapshot.proof->regionCull = *snapshotRegionProof;
                        }
                        if (snapshotSortProof)
                        {
                            snapshot.proof->stateSort = *snapshotSortProof;
                        }
                    }
                    else
                    {
                        probe->overflow = true;
                    }
                }
                FiredodoFinalWorldGroups handoff;
                handoff.snapshot = &snapshot;
                gPipeline.renderGeomDeferred(*LLViewerCamera::getInstance(), true, camera_projection_out, &handoff);
            }
            else
            {
#if LL_WINDOWS
                static const bool expireTypedEep = [] {
                    const char* value = std::getenv("FIREDODO_D3D12_TEST_STALE_WORLD_EEP_LIGHTING");
                    return value && value[0] == '1' && value[1] == '\0';
                }();
                if (observeTypedEep && expireTypedEep && eepLighting && eepLighting->revision != 0u)
                {
                    // A second real uniform update in the same viewer frame invalidates the
                    // already published input. A stale read cannot pass the normal finite check.
                    LLEnvironment::instance().updateSettingsUniforms();
                    eepLighting->blueDensity[0] = std::numeric_limits<F32>::quiet_NaN();
                }
#endif
                if ((!camera_projection_out || camera_projection_out->mainWorld) && firedodoCanUseFinalWorldGroups())
                {
                    const auto finalWorldGroups = firedodoMakeFinalWorldGroups(result, LLFrameTimer::getFrameCount());
                    gPipeline.renderGeomDeferred(*LLViewerCamera::getInstance(), true, camera_projection_out,
                                                 &finalWorldGroups, eepLighting);
                }
                else
                {
                    result.restoreUnconsumedWorldBeaconFaces(LLFrameTimer::getFrameCount(), gPipeline.mHighlightFaces);
                    gPipeline.renderGeomDeferred(*LLViewerCamera::getInstance(), true, camera_projection_out,
                                                 nullptr, eepLighting);
                }
            }
        }

        // The compatibility path must still see any queued faces if native geometry skipped the record.
        result.restoreUnconsumedWorldBeaconFaces(LLFrameTimer::getFrameCount(), gPipeline.mHighlightFaces);
        LLAppViewer::instance()->pingMainloopTimeout("Display:RenderFlush");

        geometryCPU.finish();
        startupWorldTiming.mark("geometry");
        if (LLPipeline::sRenderDeferred)
        {
            llrt_telemetry::Scope lightingCPU(llrt_telemetry::Stage::DisplayLighting);
            gPipeline.renderDeferredLighting();
        }
        startupWorldTiming.mark("lighting");

        LLPipeline::sUnderWaterRender = false;

        LLAppViewer::instance()->pingMainloopTimeout("Display:RenderUI");
        if (!native_world_only_snapshot && requested_for_snapshot && d3d12_full_cutover)
        {
            if (!for_snapshot)
            {
                extern void firedodoFlushRenderThread() noexcept;
                extern bool firedodoRenderOffscreenNativeD3D12SnapshotFrame(U32 width, U32 height) noexcept;
                firedodoFlushRenderThread();
                render_ui(zoom_factor, subfield);
                if (gViewerWindow)
                {
                    (void)firedodoRenderOffscreenNativeD3D12SnapshotFrame(
                        static_cast<U32>(gViewerWindow->getWindowWidthRaw()),
                        static_cast<U32>(gViewerWindow->getWindowHeightRaw()));
                }
                gDisplaySwapBuffers = false;
            }
        }
        else if (!native_world_only_snapshot && !for_snapshot)
        {
            render_ui(zoom_factor, subfield);
            startupWorldTiming.mark("ui");
            if (gDisplaySwapBuffers)
            {
                FiredodoRenderBridge::getInstance().setLatencyMarker(2); // RENDERSUBMIT_START
            }
            swap();
            startupWorldTiming.mark("present");
        }


        LLSpatialGroup::sNoDelete = false;

        gPipeline.clearReferences();
        result.finishWorldClassicInput();
        result.finishWorldAlphaInput();

        if (firedodoIsNativeD3D12ZeroGlModeActive() && !for_snapshot && !gCubeSnapshot)
        {
            const uint64_t evict_frame = static_cast<uint64_t>(LLFrameTimer::getFrameCount());
            (void)firedodoFlushColdCpuVboEvictions(evict_frame, 180u);
            if ((evict_frame & 255ull) == 0ull)
            {
                (void)firedodoTrimVboPoolIdleFreeList(32ULL * 1024ULL * 1024ULL);
            }
        }
    }

    LLAppViewer::instance()->pingMainloopTimeout("Display:FrameStats");

    stop_glerror();

    display_stats();

    LLAppViewer::instance()->pingMainloopTimeout("Display:Done");

    gShiftFrame = false;

    if (gShaderProfileFrame)
    {
        gShaderProfileFrame = false;
        boost::json::value stats{ boost::json::object_kind };
        getProfileStatsContext(stats.as_object());
        LLGLSLShader::finishProfile(stats);

        auto report_name = getProfileStatsFilename();
        std::ofstream outf(report_name);
        if (! outf)
        {
            LL_WARNS() << "Couldn't write to " << std::quoted(report_name) << LL_ENDL;
        }
        else
        {
            outf << stats;
            LL_INFOS() << "(also dumped to " << std::quoted(report_name) << ")" << LL_ENDL;
        }
    }
}

void getProfileStatsContext(boost::json::object& stats)
{
    // populate the context with info from LLFloaterAbout
    auto contextit = stats.emplace("context",
                                   LlsdToJson(LLAppViewer::instance()->getViewerInfo())).first;
    auto& context = contextit->value().as_object();

    // then add a few more things
    unsigned char unique_id[MAC_ADDRESS_BYTES]{};
    LLMachineID::getUniqueID(unique_id, sizeof(unique_id));
    context.emplace("machine", stringize(LL::hexdump(unique_id, sizeof(unique_id))));
    context.emplace("grid", LLGridManager::instance().getGrid());
    LLViewerRegion* region = gAgent.getRegion();
    if (region)
    {
        context.emplace("regionid", stringize(region->getRegionID()));
    }
    LLParcel* parcel = LLViewerParcelMgr::instance().getAgentParcel();
    if (parcel)
    {
        context.emplace("parcel", parcel->getName());
        context.emplace("parcelid", parcel->getLocalID());
    }
    context.emplace("time", LLDate::now().toHTTPDateString("%Y-%m-%dT%H:%M:%S"));
}

std::string getProfileStatsFilename()
{
    std::ostringstream basebuff;
    // viewer build
    basebuff << "profile.v" << LLVersionInfo::instance().getBuild();
    // machine ID: zero-initialize unique_id in case LLMachineID fails
    unsigned char unique_id[MAC_ADDRESS_BYTES]{};
    LLMachineID::getUniqueID(unique_id, sizeof(unique_id));
    basebuff << ".m" << LL::hexdump(unique_id, sizeof(unique_id));
    // region ID
    LLViewerRegion *region = gAgent.getRegion();
    basebuff << ".r" << (region? region->getRegionID() : LLUUID());
    // local parcel ID
    LLParcel* parcel = LLViewerParcelMgr::instance().getAgentParcel();
    basebuff << ".p" << (parcel? parcel->getLocalID() : 0);
    // date/time -- omit seconds for now
    auto now = LLDate::now();
    basebuff << ".t" << LLDate::now().toHTTPDateString("%Y-%m-%dT%H-%M-");
    // put this candidate file in our logs directory
    auto base = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, basebuff.str());
    S32 sec;
    now.split(nullptr, nullptr, nullptr, nullptr, nullptr, &sec);
    // Loop over finished filename, incrementing sec until we find one that
    // doesn't yet exist. Should rarely loop (only if successive calls within
    // same second), may produce (e.g.) sec==61, but avoids collisions and
    // preserves chronological filename sort order.
    std::string name;
    std::error_code ec;
    do
    {
        // base + missing 2-digit seconds, append ".json"
        // post-increment sec in case we have to try again
        name = stringize(base, std::setw(2), std::setfill('0'), sec++, ".json");
    } while (std::filesystem::exists(fsyspath(name), ec));
    // Ignoring ec means we might potentially return a name that does already
    // exist -- but if we can't check its existence, what more can we do?
    return name;
}

// WIP simplified copy of display() that does minimal work
void display_cube_face()
{
    if (auto* proof = firedodo_legacy_main_dispatch::active) ++proof->legacyCubeDisplays;
    LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Render Cube Face");
    LL_PROFILE_GPU_ZONE("display cube face");

    llassert(!gSnapshot);
    llassert(!gTeleportDisplay);
    llassert(LLStartUp::getStartupState() >= STATE_PRECACHE);
    llassert(!LLAppViewer::instance()->logoutRequestSent());
    llassert(!gRestoreGL);

    bool rebuild = false;

    LLGLSDefault gls_default;
    LLGLDepthTest gls_depth(GL_TRUE, GL_TRUE, GL_LEQUAL);

    LLVertexBuffer::unbind();

    gPipeline.disableLights();

    gPipeline.mBackfaceCull = true;

    gViewerWindow->setup3DViewport();

    if (gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_HUD))
    { //don't draw hud objects in this frame
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_HUD);
    }

    if (gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_HUD_PARTICLES))
    { //don't draw hud particles in this frame
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_HUD_PARTICLES);
    }

    display_update_camera();

    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Env Update");
        // update all the sky/atmospheric/water settings
        LLEnvironment::instance().update(LLViewerCamera::getInstance());
    }

    FiredodoRenderBridge::getInstance().captureNativeDefaultProbeSourceCamera();
    FiredodoRenderBridge::getInstance().captureNativeLocalProbeSourceCamera();

    LLSpatialGroup::sNoDelete = true;

    S32 occlusion = LLPipeline::sUseOcclusion;
    LLPipeline::sUseOcclusion = 0; // occlusion data is from main camera point of view, don't read or write it during cube snapshots
    //gDepthDirty = true; //let "real" render pipe know it can't trust the depth buffer for occlusion data

    static LLCullResult result;
    LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;
    LLPipeline::sUnderWaterRender = LLViewerCamera::getInstance()->cameraUnderWater();
    gPipeline.updateCull(*LLViewerCamera::getInstance(), result);

    gGL.setColorMask(true, true);

    bool firedodoIsNativeProbeCaptureActiveOrRequested() noexcept;
    const bool skip_d3d12_cube_sun_shadows = !firedodoIsNativeProbeCaptureActiveOrRequested();
    if (!gPipeline.mHeroProbeManager.isRenderingPlanarMirror() && !skip_d3d12_cube_sun_shadows)
    {
        gPipeline.generateSunShadow(*LLViewerCamera::getInstance());
    }

    {
        LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;
        gPipeline.stateSort(*LLViewerCamera::getInstance(), result);

        if (rebuild)
        {
            //////////////////////////////////////
            //
            // rebuildPools
            //
            //
            gPipeline.rebuildPools();
            stop_glerror();
        }
    }

    LLPipeline::sUseOcclusion = occlusion;

    LLAppViewer::instance()->pingMainloopTimeout("Display:RenderStart");

    LLPipeline::sUnderWaterRender = LLViewerCamera::getInstance()->cameraUnderWater();

    gGL.setColorMask(true, true);

    gPipeline.mRT->deferredScreen.bindTarget();
    gPipeline.mRT->deferredScreen.clear();

    LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;

    gPipeline.renderGeomDeferred(*LLViewerCamera::getInstance());

    gPipeline.mRT->deferredScreen.flush();

    gPipeline.renderDeferredLighting();

    FiredodoRenderBridge::getInstance().finishNativeDefaultProbeSourceFace(true);
    FiredodoRenderBridge::getInstance().finishNativeLocalProbeSource();
    LLPipeline::sUnderWaterRender = false;

    // Finalize scene
    //gPipeline.renderFinalize();

    LLSpatialGroup::sNoDelete = false;
    gPipeline.clearReferences();
}

void render_hud_attachments()
{
    LLPerfStats::RecordSceneTime T ( LLPerfStats::StatType_t::RENDER_HUDS); // render time capture - Primary contributor to HUDs (though these end up in render batches)
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.pushMatrix();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.pushMatrix();

    glm::mat4 current_proj = get_current_projection();
    glm::mat4 current_mod = get_current_modelview();

    // clamp target zoom level to reasonable values
//  gAgentCamera.mHUDTargetZoom = llclamp(gAgentCamera.mHUDTargetZoom, 0.1f, 1.f);
// [RLVa:KB] - Checked: 2010-08-22 (RLVa-1.2.1a) | Modified: RLVa-1.0.0c
    gAgentCamera.mHUDTargetZoom = llclamp(gAgentCamera.mHUDTargetZoom, (!gRlvAttachmentLocks.hasLockedHUD()) ? 0.1f : 0.85f, 1.f);
// [/RLVa:KB]

    // smoothly interpolate current zoom level
    gAgentCamera.mHUDCurZoom = lerp(gAgentCamera.mHUDCurZoom, gAgentCamera.getAgentHUDTargetZoom(), LLSmoothInterpolation::getInterpolant(0.03f));

    const bool fullscreen_logout_progress = !gSnapshot && !gCubeSnapshot &&
        gViewerWindow && gViewerWindow->getShowProgress() &&
        LLAppViewer::instance() && LLAppViewer::instance()->hasSavedFinalSnapshot();
    if (LLPipeline::sShowHUDAttachments && !gDisconnected && !fullscreen_logout_progress && setup_hud_matrices())
    {
        gViewerWindow->setup3DViewport();
        LLPipeline::sRenderingHUDs = true;
        LLCamera hud_cam = *LLViewerCamera::getInstance();
        hud_cam.setOrigin(-1.f, 0.f, 0.f);
        hud_cam.setAxes(LLVector3(1.f, 0.f, 0.f), LLVector3(0.f, 1.f, 0.f), LLVector3(0.f, 0.f, 1.f));
        LLViewerCamera::updateFrustumPlanes(hud_cam, true);

        static LLCachedControl<bool> render_hud_particles(gSavedSettings, "RenderHUDParticles", false);
        bool render_particles = gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_PARTICLES) && render_hud_particles;

        //only render hud objects
        gPipeline.pushRenderTypeMask();

        // turn off everything
        gPipeline.andRenderTypeMask(LLPipeline::END_RENDER_TYPES);
        // turn on HUD
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_HUD);
        // turn on HUD particles
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_HUD_PARTICLES);

        // if particles are off, turn off hud-particles as well
        if (!render_particles)
        {
            // turn back off HUD particles
            gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_HUD_PARTICLES);
        }

        bool has_ui = gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI);
        if (has_ui)
        {
            gPipeline.toggleRenderDebugFeature(LLPipeline::RENDER_DEBUG_FEATURE_UI);
        }

        S32 use_occlusion = LLPipeline::sUseOcclusion;
        LLPipeline::sUseOcclusion = 0;

        //cull, sort, and render hud objects
        static LLCullResult result;
        LLSpatialGroup::sNoDelete = true;

        LLViewerCamera::sCurCameraID = LLViewerCamera::CAMERA_WORLD;
        gPipeline.updateCull(hud_cam, result, true);

        // Toggle render types
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_BUMP);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_SIMPLE);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_VOLUME);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_ALPHA);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_ALPHA_PRE_WATER);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_ALPHA_MASK);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_FULLBRIGHT_ALPHA_MASK);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_FULLBRIGHT);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_GLTF_PBR);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_GLTF_PBR_ALPHA_MASK);

        // Toggle render passes
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_ALPHA);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_ALPHA_MASK);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_BUMP);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_MATERIAL);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_ALPHA_MASK);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_FULLBRIGHT_SHINY);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_SHINY);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_INVISIBLE);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_INVISI_SHINY);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_GLTF_PBR);
        gPipeline.toggleRenderType(LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK);

#if LL_WINDOWS
        const bool nativeUiScope = firedodoIsNativeD3D12UiPassScopeActive();
        const bool nativeHudGltf = nativeUiScope && firedodoIsNativeD3D12FullCutoverActive() &&
            firedodoIsNativeD3D12ZeroGlModeActive();
        static const bool profileHudGltfInputs = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_HUD_GLTF_INPUTS");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        static const bool testLegacyHudGltfInputs = profileHudGltfInputs && [] {
            const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_HUD_GLTF_INPUTS");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        static const bool profileHudGltfGeometry = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_HUD_GLTF_GEOMETRY");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        static const bool testLegacyHudGltfGeometry = profileHudGltfGeometry && [] {
            const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_HUD_GLTF_GEOMETRY");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        static const bool testLegacyHudGltfHighlight = profileHudGltfGeometry && [] {
            const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_HUD_GLTF_HIGHLIGHT");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        const bool useOwnedHudGltfInputs = nativeHudGltf && !testLegacyHudGltfInputs;
        FiredodoHudGltfInputs hudGltfInputs;
        const bool testLegacyHighlightMap = testLegacyHudGltfHighlight && LLDrawPoolAlpha::sShowDebugAlpha &&
            !gCubeSnapshot && !LLPipeline::sReflectionRender;
        hudGltfInputs.ownsGeometry = useOwnedHudGltfInputs && !testLegacyHudGltfGeometry && !testLegacyHighlightMap;
        gPipeline.stateSort(hud_cam, result, useOwnedHudGltfInputs ? &hudGltfInputs : nullptr);

        static const bool profileHudAlpha = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_HUD_ALPHA_GROUPS");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        static const bool testLegacyHudAlpha = profileHudAlpha && [] {
            const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_HUD_ALPHA_GROUPS");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        const bool nativeHudAlpha = nativeHudGltf && !gCubeSnapshot && !LLPipeline::sReflectionRender &&
            !LLPipeline::sShadowRender && !LLPipeline::sImpostorRender && !LLDrawPoolAlpha::sShowDebugAlpha;
        const bool useHudAlphaSlot = nativeHudAlpha && !testLegacyHudAlpha;

        extern void firedodoBeginNativeUiHudGltfScope() noexcept;
        extern void firedodoRegisterNativeUiHudGltfDraw(
            const LLVertexBuffer* vb,
            U32 indicesOffset,
            U32 indexCount,
            const F32 (&baseColorTransform)[8],
            const F32 (&baseColorLinear)[4],
            S32 alphaMode,
            F32 alphaCutoff) noexcept;
        extern void firedodoEndNativeUiHudGltfScope() noexcept;

        struct ScopedHudGltfTable
        {
            bool active = false;
            explicit ScopedHudGltfTable(bool on) noexcept : active(on)
            {
                if (active) firedodoBeginNativeUiHudGltfScope();
            }
            ~ScopedHudGltfTable() noexcept
            {
                if (active) firedodoEndNativeUiHudGltfScope();
            }
        } scopedHudGltf(nativeUiScope);

        if (scopedHudGltf.active)
        {
            struct HudGltfPass
            {
                U32 type;
                const FiredodoHudGltfInputs::Draws& owned;
                U32 ownedReads = 0u;
                U32 legacyReads = 0u;
                U32 entriesRead = 0u;
                U32 registrations = 0u;
                U64 digest = 14695981039346656037ull;

                void addByte(U8 value) noexcept
                {
                    digest = (digest ^ value) * 1099511628211ull;
                }

                void addWord(U32 value) noexcept
                {
                    for (U32 shift = 0u; shift < 32u; shift += 8u)
                    {
                        addByte(static_cast<U8>(value >> shift));
                    }
                }
            };
            const bool profileInputs = profileHudGltfInputs && nativeHudGltf;
            auto registerDraw = [](const LLDrawInfo* draw, HudGltfPass* proof) noexcept {
                if (proof)
                {
                    ++proof->entriesRead;
                }
                if (!draw || draw->mGLTFMaterial.isNull() || draw->mVertexBuffer.isNull() || draw->mCount == 0u)
                {
                    return false;
                }
                const LLGLTFMaterial* mat = draw->mGLTFMaterial.get();
                LLGLTFMaterial::TextureTransform::Pack packedTransform{};
                mat->mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].getPacked(packedTransform);
                const F32 baseColorLinear[4] = {
                    mat->mBaseColor.mV[0],
                    mat->mBaseColor.mV[1],
                    mat->mBaseColor.mV[2],
                    mat->mBaseColor.mV[3]};
                firedodoRegisterNativeUiHudGltfDraw(
                    draw->mVertexBuffer.get(),
                    draw->mOffset,
                    draw->mCount,
                    packedTransform,
                    baseColorLinear,
                    static_cast<S32>(mat->mAlphaMode),
                    mat->mAlphaCutoff);
                if (proof)
                {
                    ++proof->registrations;
                    // Hash the ordered material payload without process-local vertex buffer addresses.
                    for (U8 byte : draw->mMaterialID.mData)
                    {
                        proof->addByte(byte);
                    }
                    proof->addWord(draw->mOffset);
                    proof->addWord(draw->mCount);
                    proof->addWord(static_cast<U32>(mat->mAlphaMode));
                    proof->addWord(std::bit_cast<U32>(mat->mAlphaCutoff));
                    for (F32 value : packedTransform)
                    {
                        proof->addWord(std::bit_cast<U32>(value));
                    }
                    for (F32 value : baseColorLinear)
                    {
                        proof->addWord(std::bit_cast<U32>(value));
                    }
                }
                return true;
            };

            // Preserve the table's first-match order for identical vertex-buffer draw keys.
            HudGltfPass gltfPasses[] = {
                {LLRenderPass::PASS_GLTF_PBR, hudGltfInputs.opaque},
                {LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK, hudGltfInputs.mask}};
            for (auto& pass : gltfPasses)
            {
                HudGltfPass* proof = profileInputs ? &pass : nullptr;
                if (useOwnedHudGltfInputs)
                {
                    ++pass.ownedReads;
                    for (const auto& draw : pass.owned)
                    {
                        registerDraw(draw.get(), proof);
                    }
                }
                else
                {
                    ++pass.legacyReads;
                    auto* begin = gPipeline.beginRenderMap(pass.type);
                    auto* end = gPipeline.endRenderMap(pass.type);
                    for (auto it = begin; it != end; )
                    {
                        LLDrawInfo* draw = *it;
                        LLCullResult::increment_iterator(it, end);
                        registerDraw(draw, proof);
                    }
                }
            }
            const bool profileAlphaSlots = profileHudAlpha && nativeHudAlpha;
            U32 alphaSlotReads = 0u;
            U32 alphaMapReads = 0u;
            U32 alphaRegistrations = 0u;
            for (auto sgIt = result.beginAlphaGroups(), sgEnd = result.endAlphaGroups(); sgIt != sgEnd; ++sgIt)
            {
                LLSpatialGroup* group = *sgIt;
                if (!group) continue;
                const LLSpatialGroup::drawmap_elem_t* draws = nullptr;
                if (useHudAlphaSlot)
                {
                    if (profileAlphaSlots) ++alphaSlotReads;
                    draws = group->getNativeGroupPassDraws(LLSpatialGroup::NativeGroupPass::Alpha);
                }
                else
                {
                    if (profileAlphaSlots) ++alphaMapReads;
                    const auto it = group->mDrawMap.find(LLRenderPass::PASS_ALPHA);
                    if (it != group->mDrawMap.end()) draws = &it->second;
                }
                if (!draws) continue;
                for (LLDrawInfo* draw : *draws)
                {
                    const bool registered = registerDraw(draw, nullptr);
                    if (profileAlphaSlots && registered) ++alphaRegistrations;
                }
            }
            if (profileAlphaSlots)
            {
                LL_INFOS("Firedodo") << "D3D12HudGltfBlendSlots v=1 fields=viewerFrame,snapshot,slotReads,mapReads,registrations rows="
                    << LLFrameTimer::getFrameCount() << ',' << (gSnapshot ? 1 : 0) << ','
                    << alphaSlotReads << ',' << alphaMapReads << ',' << alphaRegistrations << LL_ENDL;
            }
            if (profileInputs)
            {
                const auto& opaque = gltfPasses[0];
                const auto& mask = gltfPasses[1];
                LL_INFOS("Firedodo") << "D3D12HudGltfInputs v=1 fields=viewerFrame,snapshot,"
                    "ownedOpaqueReads,ownedMaskReads,legacyOpaqueReads,legacyMaskReads,"
                    "ownedOpaqueEntries,ownedMaskEntries,readOpaqueEntries,readMaskEntries,"
                    "registeredOpaque,registeredMask,opaqueDigest,maskDigest rows="
                    << LLFrameTimer::getFrameCount() << ',' << (gSnapshot ? 1 : 0) << ','
                    << opaque.ownedReads << ',' << mask.ownedReads << ','
                    << opaque.legacyReads << ',' << mask.legacyReads << ','
                    << opaque.owned.size() << ',' << mask.owned.size() << ','
                    << opaque.entriesRead << ',' << mask.entriesRead << ','
                    << opaque.registrations << ',' << mask.registrations << ','
                    << opaque.digest << ',' << mask.digest << LL_ENDL;
            }
        }
#else
        gPipeline.stateSort(hud_cam, result);
#endif

#if LL_WINDOWS
        FiredodoHudAlphaProof alphaProof;
        FiredodoHudAlphaInput::Groups alphaGroups;
        FiredodoHudAlphaInput alphaInput;
        if (nativeHudAlpha)
        {
            if (!testLegacyHudAlpha)
            {
                alphaGroups = {result.beginAlphaGroups(), result.endAlphaGroups()};
                alphaInput.completed = &alphaGroups;
            }
            if (profileHudAlpha) alphaInput.proof = &alphaProof;
        }
        const bool profileGeometry = profileHudGltfGeometry && useOwnedHudGltfInputs;
        FiredodoHudGltfGeometryProof geometryProof;
        {
            const bool nativeHudFullbrightOpaque = nativeHudAlpha && !gSnapshot && gDisplaySwapBuffers &&
                !LLPipeline::CameraOffset && !gPipeline.mHeroProbeManager.isRenderingPlanarMirror();
            const firedodo_hud_eep_uniforms::FullbrightOpaqueScope eepScope(nativeHudFullbrightOpaque);
            const firedodo_hud_eep_uniforms::FullbrightMaskedScope maskedEepScope(nativeHudFullbrightOpaque);
            gPipeline.renderGeomPostDeferred(hud_cam, hudGltfInputs.ownsGeometry ? &hudGltfInputs : nullptr,
                                            profileGeometry ? &geometryProof : nullptr,
                                            nativeHudAlpha ? &alphaInput : nullptr);
        }
        if (profileHudAlpha && nativeHudAlpha)
        {
            LL_INFOS("Firedodo") << "D3D12HudAlphaGroups v=1 fields=viewerFrame,snapshot,"
                "completedReads,legacyBegins,legacyEnds,groups,batches,orderedDigest rows="
                << LLFrameTimer::getFrameCount() << ',' << (gSnapshot ? 1 : 0) << ','
                << alphaProof.completedReads << ',' << alphaProof.legacyBegins << ',' << alphaProof.legacyEnds << ','
                << alphaProof.groups << ',' << alphaProof.batches << ',' << alphaProof.orderedDigest << LL_ENDL;
        }
        if (profileGeometry)
        {
            LL_INFOS("Firedodo") << "D3D12HudGltfGeometry v=1 fields=viewerFrame,snapshot,"
                "ownedOpaquePoolCalls,ownedMaskPoolCalls,legacyOpaquePoolCalls,legacyMaskPoolCalls,"
                "ownedOpaqueDraws,ownedMaskDraws,legacyOpaqueEntries,legacyMaskEntries rows="
                << LLFrameTimer::getFrameCount() << ',' << (gSnapshot ? 1 : 0) << ','
                << geometryProof.opaque.ownedPoolCalls << ',' << geometryProof.mask.ownedPoolCalls << ','
                << geometryProof.opaque.legacyPoolCalls << ',' << geometryProof.mask.legacyPoolCalls << ','
                << geometryProof.opaque.ownedDraws << ',' << geometryProof.mask.ownedDraws << ','
                << result.getRenderMapSize(LLRenderPass::PASS_GLTF_PBR) << ','
                << result.getRenderMapSize(LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK) << LL_ENDL;
            const auto& highlight = geometryProof.highlight;
            LL_INFOS("Firedodo") << "D3D12HudGltfHighlight v=1 fields=viewerFrame,snapshot,"
                "ownedReads,legacyReads,ownedEntries,legacyEntries,ownedDraws,legacyDraws rows="
                << LLFrameTimer::getFrameCount() << ',' << (gSnapshot ? 1 : 0) << ','
                << highlight.owned.reads << ',' << highlight.legacy.reads << ','
                << highlight.owned.entries << ',' << highlight.legacy.entries << ','
                << highlight.owned.draws << ',' << highlight.legacy.draws << LL_ENDL;
        }
#else
        gPipeline.renderGeomPostDeferred(hud_cam);
#endif
        gGL.getTexUnit(0)->activate();

        LLSpatialGroup::sNoDelete = false;
        //gPipeline.clearReferences();

        if ((!firedodoIsNativeD3D12FullCutoverActive() || firedodoIsNativeD3D12ZeroGlModeActive()) &&
            !gForceRenderLandFence && gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_HUD))
        {
            gPipeline.disableLights();
            LLGLSUIDefault gls_ui;
            gUIProgram.bind();
            gGL.color4f(1.f, 1.f, 1.f, 1.f);
            LLHUDText::renderAllHUD();
            gUIProgram.unbind();
        }

        //restore type mask
        gPipeline.popRenderTypeMask();

        if (has_ui)
        {
            gPipeline.toggleRenderDebugFeature(LLPipeline::RENDER_DEBUG_FEATURE_UI);
        }
        LLPipeline::sUseOcclusion = use_occlusion;
        LLPipeline::sRenderingHUDs = false;
    }
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.popMatrix();

    set_current_projection(current_proj);
    set_current_modelview(current_mod);
}

LLRect get_whole_screen_region()
{
    // <FS:Ansariel> Factor out calls to getInstance
    LLViewerCamera& camera = LLViewerCamera::instance();

    LLRect whole_screen = gViewerWindow->getWorldViewRectScaled();

    // apply camera zoom transform (for high res screenshots)
    F32 zoom_factor = camera.getZoomFactor(); // <FS:Ansariel> Factor out calls to getInstance
    S16 sub_region = camera.getZoomSubRegion(); // <FS:Ansariel> Factor out calls to getInstance
    if (zoom_factor > 1.f)
    {
        S32 num_horizontal_tiles = llceil(zoom_factor);
        S32 tile_width = ll_round((F32)gViewerWindow->getWorldViewWidthScaled() / zoom_factor);
        S32 tile_height = ll_round((F32)gViewerWindow->getWorldViewHeightScaled() / zoom_factor);
        int tile_y = sub_region / num_horizontal_tiles;
        int tile_x = sub_region - (tile_y * num_horizontal_tiles);

        whole_screen.setLeftTopAndSize(tile_x * tile_width, gViewerWindow->getWorldViewHeightScaled() - (tile_y * tile_height), tile_width, tile_height);
    }
    return whole_screen;
}

bool get_hud_matrices(const LLRect& screen_region, glm::mat4 &proj, glm::mat4&model)
{
    if (isAgentAvatarValid() && gAgentAvatarp->hasHUDAttachment())
    {
        F32 zoom_level = gAgentCamera.mHUDCurZoom;
        LLBBox hud_bbox = gAgentAvatarp->getHUDBBox();

        F32 hud_depth = llmax(1.f, hud_bbox.getExtentLocal().mV[VX] * 1.1f);

        // <FS:Ansariel> Factor out calls to getInstance
        //proj = glm::ortho(-0.5f * LLViewerCamera::getInstance()->getAspect(), 0.5f * LLViewerCamera::getInstance()->getAspect(), -0.5f, 0.5f, 0.f, hud_depth);
        //proj[2][2] = -0.01f;

        F32 aspect_ratio = LLViewerCamera::getInstance()->getAspect();
        proj = glm::ortho(-0.5f * aspect_ratio, 0.5f * aspect_ratio, -0.5f, 0.5f, 0.f, hud_depth);
        proj[2][2] = -0.01f;
        // <//FS:Ansariel> Factor out calls to getInstance

        F32 scale_x = (F32)gViewerWindow->getWorldViewWidthScaled() / (F32)screen_region.getWidth();
        F32 scale_y = (F32)gViewerWindow->getWorldViewHeightScaled() / (F32)screen_region.getHeight();

        glm::mat4 mat = glm::identity<glm::mat4>();
        mat = glm::translate(mat,
            glm::vec3(clamp_rescale((F32)(screen_region.getCenterX() - screen_region.mLeft), 0.f, (F32)gViewerWindow->getWorldViewWidthScaled(), 0.5f * scale_x * aspect_ratio, -0.5f * scale_x * aspect_ratio),
                clamp_rescale((F32)(screen_region.getCenterY() - screen_region.mBottom), 0.f, (F32)gViewerWindow->getWorldViewHeightScaled(), 0.5f * scale_y, -0.5f * scale_y),
                0.f));
        mat = glm::scale(mat, glm::vec3(scale_x, scale_y, 1.f));
        proj *= mat;

        glm::mat4 tmp_model = glm::make_mat4(OGL_TO_CFR_ROTATION);
        mat = glm::identity<glm::mat4>();
        mat = glm::translate(mat, glm::vec3(-hud_bbox.getCenterLocal().mV[VX] + (hud_depth * 0.5f), 0.f, 0.f));
        mat = glm::scale(mat, glm::vec3(zoom_level));
        tmp_model *= mat;
        model = tmp_model;

        return true;
    }
    else
    {
        return false;
    }
}

bool get_hud_matrices(glm::mat4 &proj, glm::mat4&model)
{
    LLRect whole_screen = get_whole_screen_region();
    return get_hud_matrices(whole_screen, proj, model);
}

bool setup_hud_matrices()
{
    LLRect whole_screen = get_whole_screen_region();
    return setup_hud_matrices(whole_screen);
}

bool setup_hud_matrices(const LLRect& screen_region)
{
    glm::mat4 proj, model;
    bool result = get_hud_matrices(screen_region, proj, model);
    if (!result) return result;

    // set up transform to keep HUD objects in front of camera
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.loadMatrix(glm::value_ptr(proj));
    set_current_projection(proj);

    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.loadMatrix(glm::value_ptr(model));
    set_current_modelview(model);
    return true;
}

static U32 sUi2dSkipHits = 0u;
static U32 sUi2dSkipMissEpoch = 0u;
static U32 sUi2dSkipMissCanSkip = 0u;
static U32 sUi2dSkipMissDemote = 0u;
static U32 sUi2dSkipMissState = 0u;

void render_ui(F32 zoom_factor, int subfield)
{
    const bool zero_gl_ui = !gCubeSnapshot;
    const bool measure_ui_phases =
        !gHeadlessClient &&
        !gSnapshot &&
        !gCubeSnapshot &&
        !gDisconnected &&
        !LLPipeline::sReflectionRender &&
        !LLPipeline::sShadowRender &&
        !LLPipeline::sImpostorRender &&
        !LLPipeline::sRenderingHUDs &&
        LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        LLStartUp::getStartupState() >= STATE_STARTED &&
        zero_gl_ui;
    using UiPhaseClock = std::chrono::steady_clock;
    const UiPhaseClock::time_point tUiAll0 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
    struct LocalRenderUiScope
    {
        bool active = false;
        explicit LocalRenderUiScope(bool a) noexcept : active(a)
        {
            if (active)
            {
                gGL.flush();
                firedodoPushNativeD3D12UiPassScope();
                sCurrentNativeUiSubpass = 0u;
                firedodoSetNativeD3D12UiSubpass(0u);
            }
        }
        ~LocalRenderUiScope() noexcept
        {
            if (active)
            {
                gGL.flush();
                sCurrentNativeUiSubpass = 0u;
                firedodoSetNativeD3D12UiSubpass(0u);
                firedodoPopNativeD3D12UiPassScope();
            }
        }
    } localRenderUiScope(zero_gl_ui);

    UIRenderTiming ui_timing(!gSnapshot && !gCubeSnapshot && !gDisconnected &&
        !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sImpostorRender && !LLPipeline::sRenderingHUDs &&
        LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD &&
        LLStartUp::getStartupState() >= STATE_STARTED);
    llrt_telemetry::Scope uiCPU(llrt_telemetry::Stage::DisplayUI);
    LLPerfStats::RecordSceneTime T ( LLPerfStats::StatType_t::RENDER_UI ); // render time capture - Primary UI stat can have HUD time overlap (TODO)
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI; //LL_RECORD_BLOCK_TIME(FTM_RENDER_UI);
    LL_PROFILE_GPU_ZONE("ui");
    const bool check_gl_states_ui = !firedodoIsNativeD3D12ZeroGlModeActive() && !gGLManager.mIsDisabled;
    if (check_gl_states_ui)
    {
        LLGLState::checkStates();
    }

    glm::mat4 saved_view = get_current_modelview();

    if (!gSnapshot)
    {
        gGL.pushMatrix();
        gGL.loadMatrix(gGLLastModelView);
        set_current_modelview(glm::make_mat4(gGLLastModelView));
    }
    ui_timing.mark("setup");
    ui_timing.mark("scene-monitor");

    // apply gamma correction and post effects
    const UiPhaseClock::time_point tFin0 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
    {
        llrt_telemetry::Scope finalizeCPU(llrt_telemetry::Stage::DisplayFinalize);
        gPipeline.renderFinalize();
    }
    const UiPhaseClock::time_point tFin1 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
    ui_timing.mark("finalize");
    ui_timing.mark("framegen-copy");

    double frameFinMs = measure_ui_phases ? std::chrono::duration<double, std::milli>(tFin1 - tFin0).count() : 0.0;
    double frameHudElMs = 0.0;
    double frameHudAttMs = 0.0;
    double frameUi3dMs = 0.0;
    double frameHudObjMs = 0.0;
    double frameUi2dMs = 0.0;
    double frameDbgMs = 0.0;
    {
        if (check_gl_states_ui)
        {
            LLGLState::checkStates();
        }
        NativeUiSubpassScope world3dHudSubpass(0u);


        const bool fullscreen_logout_progress = !gSnapshot && !gCubeSnapshot &&
            gViewerWindow && gViewerWindow->getShowProgress() &&
            LLAppViewer::instance() && LLAppViewer::instance()->hasSavedFinalSnapshot();

        LL_PROFILE_ZONE_NAMED_CATEGORY_UI("HUD");
        const UiPhaseClock::time_point tHudEl0 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
        if (!gDisconnected && !fullscreen_logout_progress && zero_gl_ui)
        {
            render_hud_elements();
        }
        if (zero_gl_ui)
        {
            gGL.flush();
            firedodoMarkNativeUi3DWorldOverlayEndBeforeHud();
            const float kZeroClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            firedodoRecordNativeD3D12MainClear(false, kZeroClear, true, 1.0f);
        }
        if (measure_ui_phases)
        {
            frameHudElMs = std::chrono::duration<double, std::milli>(UiPhaseClock::now() - tHudEl0).count();
        }
// [RLVa:KB] - Checked: RLVa-2.2 (@setoverlay)
        if (!gDisconnected && !fullscreen_logout_progress && RlvActions::hasBehaviour(RLV_BHVR_SETOVERLAY))
        {
            LLVfxManager::instance().runEffect(EVisualEffect::RlvOverlay);
        }
// [/RLVa:KB]
        if (check_gl_states_ui)
        {
            LLGLState::checkStates();
        }
        const UiPhaseClock::time_point tHudAtt0 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
        if (!gDisconnected && !fullscreen_logout_progress &&
            isAgentAvatarValid() && gAgentAvatarp->hasHUDAttachment())
        {
            render_hud_attachments();
        }
        if (measure_ui_phases)
        {
            frameHudAttMs = std::chrono::duration<double, std::milli>(UiPhaseClock::now() - tHudAtt0).count();
        }
        gGL.setColorMask(true, true);

        if (check_gl_states_ui)
        {
            LLGLState::checkStates();
        }
        ui_timing.mark("hud");

        LLGLSDefault gls_default;
        LLGLSUIDefault gls_ui;
        {
            gPipeline.disableLights();
        }

        bool render_ui = gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI);
        const UiPhaseClock::time_point tUi3d0 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
        if (render_ui)
        {
            if (!gDisconnected && !fullscreen_logout_progress)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_UI("UI 3D"); //LL_RECORD_BLOCK_TIME(FTM_RENDER_UI_3D);
                if (check_gl_states_ui)
                {
                    LLGLState::checkStates();
                }
                render_ui_3d();
                if (check_gl_states_ui)
                {
                    LLGLState::checkStates();
                }
            }
            else if (gDisconnected)
            {
                render_disconnected_background();
            }
        }
        else
        {
            // Make sure particle effects disappear
            LLHUDObject::renderAllForTimer();
        }
        if (measure_ui_phases)
        {
            frameUi3dMs = std::chrono::duration<double, std::milli>(UiPhaseClock::now() - tUi3d0).count();
        }

        ui_timing.mark("ui3d");
        if (render_ui)
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_UI("UI 2D"); //LL_RECORD_BLOCK_TIME(FTM_RENDER_UI_2D);
            const UiPhaseClock::time_point tHudObj0 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
            LLHUDObject::renderAll();
            const UiPhaseClock::time_point tUi2d0 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
            if (measure_ui_phases)
            {
                frameHudObjMs = std::chrono::duration<double, std::milli>(tUi2d0 - tHudObj0).count();
            }
            render_ui_2d();
            if (measure_ui_phases)
            {
                frameUi2dMs = std::chrono::duration<double, std::milli>(UiPhaseClock::now() - tUi2d0).count();
            }
        }
        // <FS:Beq> FIRE-33239 - particles do not sie when UI is disabled
        if (!render_ui)
        {
            // Make sure particle effects disappear
            LLHUDObject::renderAllForTimer();
        }
        // </FS:Beq>

        ui_timing.mark("ui2d");
        const UiPhaseClock::time_point tDbg0 = measure_ui_phases ? UiPhaseClock::now() : UiPhaseClock::time_point{};
        {
            NativeUiSubpassScope debugTextSubpass(2u);
            gViewerWindow->setup2DRender();
            gViewerWindow->updateDebugText();
            gViewerWindow->drawDebugText();
        }
        if (measure_ui_phases)
        {
            frameDbgMs = std::chrono::duration<double, std::milli>(UiPhaseClock::now() - tDbg0).count();
        }
        ui_timing.mark("debug");
    }

    if (!gSnapshot)
    {
        set_current_modelview(saved_view);
        gGL.popMatrix();
    }
    if (measure_ui_phases)
    {
        const double frameTotMs = std::chrono::duration<double, std::milli>(UiPhaseClock::now() - tUiAll0).count();
        static U32 sUiPhaseFrames = 0u;
        static double sUiTotMs = 0.0;
        static double sUiFinMs = 0.0;
        static double sUiHudElMs = 0.0;
        static double sUiHudAttMs = 0.0;
        static double sUi3dMs = 0.0;
        static double sUiHudObjMs = 0.0;
        static double sUi2dMs = 0.0;
        static double sUiDbgMs = 0.0;
        ++sUiPhaseFrames;
        sUiTotMs += frameTotMs;
        sUiFinMs += frameFinMs;
        sUiHudElMs += frameHudElMs;
        sUiHudAttMs += frameHudAttMs;
        sUi3dMs += frameUi3dMs;
        sUiHudObjMs += frameHudObjMs;
        sUi2dMs += frameUi2dMs;
        sUiDbgMs += frameDbgMs;
        if (sUiPhaseFrames >= 300u)
        {
            const double inv = 1.0 / static_cast<double>(sUiPhaseFrames);
            const U32 hits = sUi2dSkipHits;
            const U32 misses = sUi2dSkipMissEpoch + sUi2dSkipMissCanSkip + sUi2dSkipMissDemote + sUi2dSkipMissState;
            LL_INFOS("Firedodo")
                << "[D3D12UiPhases] frames=" << sUiPhaseFrames
                << " tot=" << (sUiTotMs * inv)
                << " fin=" << (sUiFinMs * inv)
                << " hudEl=" << (sUiHudElMs * inv)
                << " hudAtt=" << (sUiHudAttMs * inv)
                << " ui3d=" << (sUi3dMs * inv)
                << " hudObj=" << (sUiHudObjMs * inv)
                << " ui2d=" << (sUi2dMs * inv)
                << " dbg=" << (sUiDbgMs * inv)
                << " ui2dSkip=" << hits << "/" << (hits + misses)
                << "(ep=" << sUi2dSkipMissEpoch
                << " can=" << sUi2dSkipMissCanSkip
                << " dem=" << sUi2dSkipMissDemote
                << " st=" << sUi2dSkipMissState << ")"
                << LL_ENDL;
            sUiPhaseFrames = 0u;
            sUiTotMs = 0.0;
            sUiFinMs = 0.0;
            sUiHudElMs = 0.0;
            sUiHudAttMs = 0.0;
            sUi3dMs = 0.0;
            sUiHudObjMs = 0.0;
            sUi2dMs = 0.0;
            sUiDbgMs = 0.0;
            sUi2dSkipHits = 0u;
            sUi2dSkipMissEpoch = 0u;
            sUi2dSkipMissCanSkip = 0u;
            sUi2dSkipMissDemote = 0u;
            sUi2dSkipMissState = 0u;
        }
    }
}

void swap()
{
    llrt_telemetry::Scope presentCPU(llrt_telemetry::Stage::DisplayPresent);
    LLPerfStats::RecordSceneTime T ( LLPerfStats::StatType_t::RENDER_SWAP ); // render time capture - Swap buffer time - can signify excessive data transfer to/from GPU
    LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Swap");
    LL_PROFILE_GPU_ZONE("swap");
    if (gDisplaySwapBuffers && !gSnapshot && !firedodoIsSuppressSwapChainPresentForSnapshot())
    {
        FiredodoRenderBridge::getInstance().endFrame();
        (void)FiredodoRenderBridge::getInstance().presentD3D12();
    }
    gDisplaySwapBuffers = true;
}

void renderCoordinateAxes()
{
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.begin(LLRender::LINES);
        gGL.color3f(1.0f, 0.0f, 0.0f);   // i direction = X-Axis = red
        gGL.vertex3f(0.0f, 0.0f, 0.0f);
        gGL.vertex3f(2.0f, 0.0f, 0.0f);
        gGL.vertex3f(3.0f, 0.0f, 0.0f);
        gGL.vertex3f(5.0f, 0.0f, 0.0f);
        gGL.vertex3f(6.0f, 0.0f, 0.0f);
        gGL.vertex3f(8.0f, 0.0f, 0.0f);
        // Make an X
        gGL.vertex3f(11.0f, 1.0f, 1.0f);
        gGL.vertex3f(11.0f, -1.0f, -1.0f);
        gGL.vertex3f(11.0f, 1.0f, -1.0f);
        gGL.vertex3f(11.0f, -1.0f, 1.0f);

        gGL.color3f(0.0f, 1.0f, 0.0f);   // j direction = Y-Axis = green
        gGL.vertex3f(0.0f, 0.0f, 0.0f);
        gGL.vertex3f(0.0f, 2.0f, 0.0f);
        gGL.vertex3f(0.0f, 3.0f, 0.0f);
        gGL.vertex3f(0.0f, 5.0f, 0.0f);
        gGL.vertex3f(0.0f, 6.0f, 0.0f);
        gGL.vertex3f(0.0f, 8.0f, 0.0f);
        // Make a Y
        gGL.vertex3f(1.0f, 11.0f, 1.0f);
        gGL.vertex3f(0.0f, 11.0f, 0.0f);
        gGL.vertex3f(-1.0f, 11.0f, 1.0f);
        gGL.vertex3f(0.0f, 11.0f, 0.0f);
        gGL.vertex3f(0.0f, 11.0f, 0.0f);
        gGL.vertex3f(0.0f, 11.0f, -1.0f);

        gGL.color3f(0.0f, 0.0f, 1.0f);   // Z-Axis = blue
        gGL.vertex3f(0.0f, 0.0f, 0.0f);
        gGL.vertex3f(0.0f, 0.0f, 2.0f);
        gGL.vertex3f(0.0f, 0.0f, 3.0f);
        gGL.vertex3f(0.0f, 0.0f, 5.0f);
        gGL.vertex3f(0.0f, 0.0f, 6.0f);
        gGL.vertex3f(0.0f, 0.0f, 8.0f);
        // Make a Z
        gGL.vertex3f(-1.0f, 1.0f, 11.0f);
        gGL.vertex3f(1.0f, 1.0f, 11.0f);
        gGL.vertex3f(1.0f, 1.0f, 11.0f);
        gGL.vertex3f(-1.0f, -1.0f, 11.0f);
        gGL.vertex3f(-1.0f, -1.0f, 11.0f);
        gGL.vertex3f(1.0f, -1.0f, 11.0f);
    gGL.end();
}


void draw_axes()
{
    LLGLSUIDefault gls_ui;
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    // A vertical white line at origin
    LLVector3 v = gAgent.getPositionAgent();
    gGL.begin(LLRender::LINES);
        gGL.color3f(1.0f, 1.0f, 1.0f);
        gGL.vertex3f(0.0f, 0.0f, 0.0f);
        gGL.vertex3f(0.0f, 0.0f, 40.0f);
    gGL.end();
    // Some coordinate axes
    gGL.pushMatrix();
        gGL.translatef( v.mV[VX], v.mV[VY], v.mV[VZ] );
        renderCoordinateAxes();
    gGL.popMatrix();
}

// <FS:PP> Render chat range spheres in 3D world
static void renderChatRangeSphere(const LLVector3& center, F32 radius, const LLColor4& color)
{
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.pushMatrix();
    {
        gGL.translatef(center.mV[VX], center.mV[VY], center.mV[VZ]);
        gDebugProgram.bind();
        LLGLEnable blend(GL_BLEND);
        LLGLDepthTest depth(GL_TRUE, GL_TRUE);
        gGL.color4fv(color.mV);
        gGL.diffuseColor4fv(color.mV);
        gGL.pushMatrix();
        {
            gGL.scalef(radius, radius, radius);
            firedodoSetNativeUiTrackedCullFace(GL_FRONT);
            gSphere.render();
            firedodoSetNativeUiTrackedCullFace(GL_BACK);
            gSphere.render();
        }
        gGL.popMatrix();
        gUIProgram.bind();
    }
    gGL.popMatrix();
}

static void drawChatRangeSpheres()
{
    if (!isAgentAvatarValid())
    {
        return;
    }

    LFSimFeatureHandler& simfeatures = LFSimFeatureHandler::instance();
    F32 whisper_range = (F32)simfeatures.whisperRange();
    F32 say_range = (F32)simfeatures.sayRange();
    F32 shout_range = (F32)simfeatures.shoutRange();

    LLVector3 avatar_pos = gAgent.getPositionAgent();
    static LLUIColor whisper_color = LLUIColorTable::instance().getColor("MapWhisperRingColor", LLColor4::blue);
    static LLUIColor say_color = LLUIColorTable::instance().getColor("MapChatRingColor", LLColor4::yellow);
    static LLUIColor shout_color = LLUIColorTable::instance().getColor("MapShoutRingColor", LLColor4::red);
    renderChatRangeSphere(avatar_pos, whisper_range, whisper_color);
    renderChatRangeSphere(avatar_pos, say_range, say_color);
    renderChatRangeSphere(avatar_pos, shout_range, shout_color);
}
// </FS:PP>

void render_ui_3d()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI;
    LLGLSPipeline gls_pipeline;

    //////////////////////////////////////
    //
    // Render 3D UI elements
    // NOTE: zbuffer is cleared before we get here by LLDrawPoolHUD,
    //       so 3d elements requiring Z buffer are moved to LLDrawPoolHUD
    //

    /////////////////////////////////////////////////////////////
    //
    // Render 2.5D elements (2D elements in the world)
    // Stuff without z writes
    //

    // Debugging stuff goes before the UI.

    stop_glerror();

    gUIProgram.bind();
    gGL.color4f(1.f, 1.f, 1.f, 1.f);

    // Coordinate axes
    static LLCachedControl<bool> show_axes(gSavedSettings, "ShowAxes");
    if (show_axes())
    {
        draw_axes();
    }

    // <FS:PP> Render chat range spheres in 3D world
    static LLCachedControl<bool> show_spheres(gSavedSettings, "FSShowChatRangeSpheres", false);
    if (show_spheres())
    {
        drawChatRangeSpheres();
    }
    // </FS:PP>

    gViewerWindow->renderSelections(false, false, true); // Non HUD call in render_hud_elements

    if (gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
    {
        // Render debugging beacons.
        gObjectList.renderObjectBeacons();
        gObjectList.resetObjectBeacons();
        gSky.addSunMoonBeacons();
    }
    else
    {
        // Make sure particle effects disappear
        LLHUDObject::renderAllForTimer();
    }

    stop_glerror();
}

void render_ui_2d()
{
    llrt_telemetry::ContextScope context(llrt_telemetry::Context::UI2D);
    llrt_telemetry::Scope cpu(llrt_telemetry::Stage::UI2D);
    llrt_telemetry::Scope setupCPU(llrt_telemetry::Stage::UISetup);
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI;
    LLGLSUIDefault gls_ui;

    /////////////////////////////////////////////////////////////
    //
    // Render 2D UI elements that overlay the world (no z compare)

    {
        NativeUiSubpassScope cacheable2dSubpass(1u);

        //  Disable wireframe mode below here, as this is HUD/menus
        firedodoSetNativeUiTrackedPolygonWireframe(false);

        //  Menu overlays, HUD, etc
        gViewerWindow->setup2DRender();

        // <FS:Ansariel> Factor out instance() call
        //F32 zoom_factor = LLViewerCamera::getInstance()->getZoomFactor();
        //S16 sub_region = LLViewerCamera::getInstance()->getZoomSubRegion();
        LLViewerCamera& camera = LLViewerCamera::instance();
        F32 zoom_factor = camera.getZoomFactor();
        S16 sub_region = camera.getZoomSubRegion();

        if (zoom_factor > 1.f)
        {
            //decompose subregion number to x and y values
            int pos_y = sub_region / llceil(zoom_factor);
            int pos_x = sub_region - (pos_y*llceil(zoom_factor));
            // offset for this tile
            LLFontGL::sCurOrigin.mX -= ll_round((F32)gViewerWindow->getWindowWidthScaled() * (F32)pos_x / zoom_factor);
            LLFontGL::sCurOrigin.mY -= ll_round((F32)gViewerWindow->getWindowHeightScaled() * (F32)pos_y / zoom_factor);
        }

        stop_glerror();

        // render outline for HUD
        if (isAgentAvatarValid() && gAgentCamera.mHUDCurZoom < 0.98f)
        {
            gUIProgram.bind();
            gGL.pushMatrix();
            S32 half_width = (gViewerWindow->getWorldViewWidthScaled() / 2);
            S32 half_height = (gViewerWindow->getWorldViewHeightScaled() / 2);
            gGL.scalef(LLUI::getScaleFactor().mV[VX], LLUI::getScaleFactor().mV[VY], 1.f);
            gGL.translatef((F32)half_width, (F32)half_height, 0.f);
            F32 zoom = gAgentCamera.mHUDCurZoom;
            gGL.scalef(zoom,zoom,1.f);
            gGL.color4fv(LLColor4::white.mV);
            gl_rect_2d(-half_width, half_height, half_width, -half_height, false);
            gGL.popMatrix();
            gUIProgram.unbind();
            stop_glerror();
        }


        setupCPU.finish();
        llrt_telemetry::Scope contentCPU(llrt_telemetry::Stage::UIContent);
        gGL.setColorMask(true, true);
        const U64 curTreeEpoch = firedodoQueryLluiTreeMutationEpoch();
        const U32 curWinW = static_cast<U32>(std::max<S32>(0, gViewerWindow->getWindowWidthRaw()));
        const U32 curWinH = static_cast<U32>(std::max<S32>(0, gViewerWindow->getWindowHeightRaw()));
        const LLVector2 curDispScale = gViewerWindow->getDisplayScale();
        const LLVector2 curUiScale = LLUI::getScaleFactor();
        const LLTool* curToolPtr = LLToolMgr::instanceExists() ? LLToolMgr::getInstance()->getCurrentTool() : nullptr;
        const LLFocusableElement* curFocusPtr = gFocusMgr.getKeyboardFocus();
        const LLMouseHandler* curMouseCaptor = gFocusMgr.getMouseCapture();
        const bool mouseCaptureAllowsSkip =
            (curMouseCaptor == nullptr) ||
            (dynamic_cast<const LLModalDialog*>(curMouseCaptor) != nullptr);
        const bool curToolTipVis = LLToolTipMgr::instance().toolTipVisible();
        static LLCachedControl<bool> displayTimecode(gSavedSettings, "DisplayTimecode", false);
        const S32 curMouseX = gViewerWindow->getCurrentMouseX();
        const S32 curMouseY = gViewerWindow->getCurrentMouseY();
        if (!sLastObservedMouseInit)
        {
            sLastObservedMouseInit = true;
            sLastObservedMouseX = curMouseX;
            sLastObservedMouseY = curMouseY;
        }
        else if (curMouseX != sLastObservedMouseX || curMouseY != sLastObservedMouseY)
        {
            sLastObservedMouseX = curMouseX;
            sLastObservedMouseY = curMouseY;
            sUiInteractiveSettleFrames = std::max<U32>(sUiInteractiveSettleFrames, 2u);
        }
        const bool anyMouseBtnDown =
            gViewerWindow->getLeftMouseDown() ||
            gViewerWindow->getRightMouseDown() ||
            gViewerWindow->getMiddleMouseDown();
        const bool hasOpenMenu =
            (LLMenuGL::sMenuContainer != nullptr) &&
            (LLMenuGL::sMenuContainer->hasVisibleMenu() || LLMenuGL::sMenuContainer->hasActivationFadeForDraw());
        bool didFastSkipUi2d = false;
        bool enteredSkipBlock = false;
        if (firedodoIsNativeD3D12ZeroGlModeActive() &&
            LLStartUp::getStartupState() >= STATE_STARTED &&
            !gSnapshot &&
            !gCubeSnapshot &&
            !gViewerWindow->getShowProgress() &&
            zoom_factor <= 1.0f &&
            !gAgentCamera.cameraMouselook() &&
            !LLView::sDebugRects &&
            !gShowOverlayTitle &&
            !displayTimecode &&
            curFocusPtr == sLastFullUi2dFocusPtr &&
            mouseCaptureAllowsSkip &&
            curMouseCaptor == sLastFullUi2dMouseCaptor &&
            gFocusMgr.getTopCtrl() == nullptr &&
            !anyMouseBtnDown &&
            !hasOpenMenu &&
            sUiInteractiveSettleFrames == 0u &&
            sLastFullUi2dValid &&
            curTreeEpoch == sLastFullUi2dEpoch &&
            curWinW == sLastFullUi2dWinW &&
            curWinH == sLastFullUi2dWinH &&
            curDispScale == sLastFullUi2dDisplayScale &&
            curUiScale == sLastFullUi2dUiScale &&
            curToolPtr == sLastFullUi2dToolPtr &&
            curToolTipVis == sLastFullUi2dToolTipVisible &&
            firedodoCanFastSkipNativeD3D12UiSubpass1(curWinW, curWinH))
        {
            enteredSkipBlock = true;
            bool allLive = true;
            const F32 elapsedSinceFullUi2d = sLastFullUi2dTimer.getElapsedTimeF32();
            const bool timerExpiredForStatusLeaf = elapsedSinceFullUi2d >= 0.5f;
            const bool timerExpiredForThrottleableLeaf = elapsedSinceFullUi2d >= 0.20f;
            if (sSawFlashingUiButtonInLastFullDraw && elapsedSinceFullUi2d >= 0.25f)
            {
                allLive = false;
            }
            for (const auto& entry : sCapturedDynamicUiRoots)
            {
                if (!allLive)
                {
                    break;
                }
                LLView* v = entry.handle.get();
                if (!v || v->isDead())
                {
                    allLive = false;
                    break;
                }
                if (entry.cmdEnd > entry.cmdBegin &&
                    firedodoAnyNativeD3D12UiCmdDemotedInRange(entry.cmdBegin, entry.cmdEnd))
                {
                    const bool canDeferDemoted =
                        (entry.isStatusBarLeaf && !timerExpiredForStatusLeaf) ||
                        (entry.isThrottleableDemotedLeaf && !timerExpiredForThrottleableLeaf);
                    if (!canDeferDemoted)
                    {
                        allLive = false;
                        break;
                    }
                }
            }
            if (allLive)
            {
                firedodoMarkNativeD3D12UiSubpass1FastSkipped();
                {
                    NativeUiSubpassScope dynReplayScope(2u);
                    LLView::sIsDrawing = true;
                    LLView::sDirtyRect = gViewerWindow->getWindowRectScaled();
                    LLUI::setLineWidth(1.f);
                    gGL.matrixMode(LLRender::MM_MODELVIEW);
                    gGL.loadIdentity();
                    gUIProgram.bind();
                    gGL.color4f(1, 1, 1, 1);
                    gGL.pushMatrix();
                    LLUI::pushMatrix();
                    gGL.scaleUI(curDispScale.mV[VX], curDispScale.mV[VY], 1.f);
                    for (const auto& entry : sCapturedDynamicUiRoots)
                    {
                        if ((entry.isStatusBarLeaf || entry.isThrottleableDemotedLeaf) &&
                            entry.cmdEnd > entry.cmdBegin &&
                            firedodoAnyNativeD3D12UiCmdDemotedInRange(entry.cmdBegin, entry.cmdEnd))
                        {
                            continue;
                        }
                        LLView* v = entry.handle.get();
                        if (v && v->isInVisibleChain() && v->getRect().isValid())
                        {
                            S32 sx = 0;
                            S32 sy = 0;
                            v->localPointToScreen(0, 0, &sx, &sy);
                            LLUI::pushMatrix();
                            LLUI::translate(static_cast<F32>(sx), static_cast<F32>(sy));
                            v->draw();
                            LLUI::popMatrix();
                        }
                    }
                    gGL.flush();
                    LLUI::popMatrix();
                    gGL.popMatrix();
                    gUIProgram.unbind();
                    LLView::sIsDrawing = false;
                }
                didFastSkipUi2d = true;
            }
            else
            {
                sLastFullUi2dValid = false;
            }
        }
        if (firedodoIsNativeD3D12ZeroGlModeActive() &&
            LLStartUp::getStartupState() >= STATE_STARTED &&
            !gSnapshot &&
            !gCubeSnapshot &&
            !gDisconnected)
        {
            if (didFastSkipUi2d)
            {
                ++sUi2dSkipHits;
            }
            else if (curTreeEpoch != sLastFullUi2dEpoch)
            {
                ++sUi2dSkipMissEpoch;
            }
            else if (!firedodoCanFastSkipNativeD3D12UiSubpass1(curWinW, curWinH))
            {
                ++sUi2dSkipMissCanSkip;
            }
            else if (enteredSkipBlock)
            {
                ++sUi2dSkipMissDemote;
            }
            else
            {
                ++sUi2dSkipMissState;
            }
        }
        if (!didFastSkipUi2d)
        {
            FiredodoCacheableUi2dDrawScope cacheableUiDrawScope;
            gViewerWindow->draw();
            sLastFullUi2dEpoch = firedodoQueryLluiTreeMutationEpoch();
            sLastFullUi2dWinW = curWinW;
            sLastFullUi2dWinH = curWinH;
            sLastFullUi2dDisplayScale = gViewerWindow->getDisplayScale();
            sLastFullUi2dUiScale = LLUI::getScaleFactor();
            sLastFullUi2dToolPtr = LLToolMgr::instanceExists() ? LLToolMgr::getInstance()->getCurrentTool() : nullptr;
            sLastFullUi2dFocusPtr = gFocusMgr.getKeyboardFocus();
            const LLMouseHandler* postDrawCaptor = gFocusMgr.getMouseCapture();
            sLastFullUi2dMouseCaptor = postDrawCaptor;
            sLastFullUi2dToolTipVisible = LLToolTipMgr::instance().toolTipVisible();
            sLastFullUi2dTimer.reset();
            if (sUiInteractiveSettleFrames > 0u)
            {
                --sUiInteractiveSettleFrames;
            }
            const bool postAnyMouseBtnDown =
                gViewerWindow->getLeftMouseDown() ||
                gViewerWindow->getRightMouseDown() ||
                gViewerWindow->getMiddleMouseDown();
            const bool postHasOpenMenu =
                (LLMenuGL::sMenuContainer != nullptr) &&
                (LLMenuGL::sMenuContainer->hasVisibleMenu() || LLMenuGL::sMenuContainer->hasActivationFadeForDraw());
            sLastFullUi2dValid =
                firedodoIsNativeD3D12ZeroGlModeActive() &&
                LLStartUp::getStartupState() >= STATE_STARTED &&
                !gSnapshot &&
                !gCubeSnapshot &&
                !gViewerWindow->getShowProgress() &&
                zoom_factor <= 1.0f &&
                !gAgentCamera.cameraMouselook() &&
                !LLView::sDebugRects &&
                !gShowOverlayTitle &&
                !displayTimecode &&
                !sSawUncapturedDynamicSubpass &&
                !postAnyMouseBtnDown &&
                !postHasOpenMenu &&
                ((postDrawCaptor == nullptr) || (dynamic_cast<const LLModalDialog*>(postDrawCaptor) != nullptr)) &&
                gFocusMgr.getTopCtrl() == nullptr;
        }
        contentCPU.finish();
    }

    // <FS:Firedodo> Private live D3D12 G-buffer preview and debug OSD.
    llrt_telemetry::Scope overlayCPU(llrt_telemetry::Stage::UIOverlay);
    {
        NativeUiSubpassScope dynamicOverlaySubpass(2u);
        FiredodoRenderBridge::getInstance().renderLiveGBufferComposite(
            gViewerWindow->getWindowWidthScaled(),
            gViewerWindow->getWindowHeightScaled()
        );
        FiredodoRenderBridge::getInstance().renderDebugOverlay(
            gViewerWindow->getWindowWidthScaled(),
            gViewerWindow->getWindowHeightScaled()
        );
    }
    // </FS:Firedodo>

    // reset current origin for font rendering, in case of tiling render
    overlayCPU.finish();
    llrt_telemetry::Scope originCPU(llrt_telemetry::Stage::UIOriginReset);
    LLFontGL::sCurOrigin.set(0, 0);
    originCPU.finish(); // GL state destructor remains in the outer UI2D total.
}

void render_disconnected_background()
{
    extern S32 gStartImageWidth;
    extern S32 gStartImageHeight;
    static S32 sDisconnectedImageWidth = 0;
    static S32 sDisconnectedImageHeight = 0;

    gUIProgram.bind();

    gGL.color4f(1.f, 1.f, 1.f, 1.f);
    if (!gDisconnectedImagep && gDisconnected)
    {
        LL_INFOS() << "Loading last bitmap..." << LL_ENDL;

        std::string temp_str;
        temp_str = gDirUtilp->getLindenUserDir() + gDirUtilp->getDirDelimiter() + LLStartUp::getScreenLastFilename();

        LLPointer<LLImagePNG> image_png = new LLImagePNG;
        if( !image_png->load(temp_str) )
        {
            //LL_INFOS() << "Bitmap load failed" << LL_ENDL;
            return;
        }

        LLPointer<LLImageRaw> raw = new LLImageRaw;
        if (!image_png->decode(raw, 0.0f))
        {
            LL_INFOS() << "Bitmap decode failed" << LL_ENDL;
            gDisconnectedImagep = NULL;
            return;
        }

        sDisconnectedImageWidth = (S32)image_png->getWidth();
        sDisconnectedImageHeight = (S32)image_png->getHeight();

        U8* rawp = raw->getData();
        const S32 comps = raw->getComponents();
        const S32 npixels = sDisconnectedImageWidth * sDisconnectedImageHeight;
        if (rawp && comps >= 3)
        {
            for (S32 i = 0; i < npixels; ++i, rawp += comps)
            {
                const S32 sum = (static_cast<S32>(rawp[0]) + static_cast<S32>(rawp[1]) + static_cast<S32>(rawp[2])) / 3;
                rawp[0] = static_cast<U8>((sum * 6 + static_cast<S32>(rawp[0])) / 7);
                rawp[1] = static_cast<U8>((sum * 6 + static_cast<S32>(rawp[1])) / 7);
                rawp[2] = static_cast<U8>((sum * 6 + static_cast<S32>(rawp[2])) / 7);
            }
        }


        raw->expandToPowerOfTwo();
        gDisconnectedImagep = LLViewerTextureManager::getLocalTexture(raw.get(), false);
        gStartTexture = gDisconnectedImagep;
        if (sDisconnectedImageWidth > 0 && sDisconnectedImageHeight > 0)
        {
            gStartImageWidth = sDisconnectedImageWidth;
            gStartImageHeight = sDisconnectedImageHeight;
        }
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }

    if (gDisconnectedImagep && sDisconnectedImageWidth > 0 && sDisconnectedImageHeight > 0 &&
        gStartTexture == gDisconnectedImagep)
    {
        gStartImageWidth = sDisconnectedImageWidth;
        gStartImageHeight = sDisconnectedImageHeight;
    }

    // Make sure the progress view always fills the entire window.
    S32 width = gViewerWindow->getWindowWidthScaled();
    S32 height = gViewerWindow->getWindowHeightScaled();

    if (gDisconnectedImagep && !(gViewerWindow && gViewerWindow->getShowProgress()))
    {
        LLGLSUIDefault gls_ui;
        gViewerWindow->setup2DRender();
        gGL.matrixMode(LLRender::MM_MODELVIEW);
        gGL.pushMatrix();
        {
            // scale ui to reflect UIScaleFactor
            // this can't be done in setup2DRender because it requires a
            // pushMatrix/popMatrix pair
            const LLVector2& display_scale = gViewerWindow->getDisplayScale();
            gGL.scalef(display_scale.mV[VX], display_scale.mV[VY], 1.f);

            if (sDisconnectedImageWidth > 0 && sDisconnectedImageHeight > 0 && width > 0 && height > 0)
            {
                const F32 image_aspect = (F32)sDisconnectedImageWidth / (F32)sDisconnectedImageHeight;
                const F32 view_aspect = (F32)width / (F32)height;
                if (image_aspect > view_aspect)
                {
                    gGL.translatef(-0.5f * (image_aspect / view_aspect - 1.f) * width, 0.f, 0.f);
                    gGL.scalef(image_aspect / view_aspect, 1.f, 1.f);
                }
                else
                {
                    gGL.translatef(0.f, -0.5f * (view_aspect / image_aspect - 1.f) * height, 0.f);
                    gGL.scalef(1.f, view_aspect / image_aspect, 1.f);
                }
            }

            gGL.getTexUnit(0)->bind(gDisconnectedImagep);
            gGL.color4f(1.f, 1.f, 1.f, 1.f);
            gl_rect_2d_simple_tex(width, height);
            gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        }
        gGL.popMatrix();
    }
    gGL.flush();

    gUIProgram.unbind();
}

void display_cleanup()
{
    gDisconnectedImagep = nullptr;
}
