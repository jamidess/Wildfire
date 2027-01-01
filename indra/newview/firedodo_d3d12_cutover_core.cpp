// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_cutover_core.cpp
 * @brief Native D3D12 Cutover PSO/Shader Compiler, Resource Manager, and Present Target Recorder
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_shared_internal.h"
#include "firedodo_d3d12_core_present_recorder_internal.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_streamline_runtime.h"
#include "firedodo_fsr3_runtime.h"
#include "firedodo_d3d12_rtx_shared_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_ui_engine_internal.h"
#include "firedodo_d3d12_texture_slab_allocator_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_d3d12_world_post_engine_internal.h"
#include "firedodo_d3d12_arenas_internal.h"
#include "firedodo_d3d12_pipelines_internal.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_queues_and_bcn_internal.h"
#include "firedodo_d3d12_pass_epilogue_compute_internal.h"
#include "firedodo_d3d12_world_tex_encoder_internal.h"
#include "firedodo_d3d12_ray_picking_internal.h"
#include "firedodo_d3d12_reflection_probes_internal.h"
#include "firedodo_d3d12_readbacks_internal.h"
#include "firedodo_d3d12_pass_post_and_present_internal.h"
#include "firedodo_d3d12_dxr_air_light_internal.h"
#include "firedodo_d3d12_dynamic_resolution_internal.h"
#include "firedodo_d3d12_kept_surfaces_internal.h"
#include "firedodo_d3d12_world_size_switch_internal.h"
#include "firedodo_d3d12_dxr_and_skin_queries_internal.h"
#include "firedodo_d3d12_pass_gtao_and_hiz_internal.h"
#include "firedodo_d3d12_pass_water_prep_internal.h"
#include "firedodo_d3d12_pass_vrs_and_depth_resolve_internal.h"
#include "firedodo_d3d12_csm_indirect_internal.h"
#include "firedodo_d3d12_gpu_scene_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"
#include "firedodo_d3d12_render_thread_internal.h"
#include "firedodo_display_environment_profile.h"
#include "firedodo_step2a_raw_admission_profile.h"
#include "firedodo_d3d12_bc5_trials.h"
#include "firedodo_d3d12_brdf_lut.h"
#include "firedodo_d3d12_cutover_probe.h"
#include "firedodo_local_probe_publication_proof.h"
#include "firedodo_weather_director.h"
#include "firedodo_d3d12_weather_precip.h"
#include "firedodo_d3d12_weather_clouds.h"
#include "firedodo_d3d12_weather_snow_trails.h"
#include "firedodo_d3d12_water_ocean.h"
#include "firedodo_d3d12_debug_text_sample_gpu.h"
#include "firedodo_d3d12_login_media_gpu.h"
#include "firedodo_native_media_paint.h"
#include "firedodo_d3d12_startup_screen.h"
#include "firedodo_d3d12_startup_ui_scope.h"
#include "firedodo_d3d12_startup_menu.h"
#include "firedodo_d3d12_texture_flow.h"
#include "firedodo_d3d12_texture_trace.h"
#include "firedodo_native_world_texture_budget_probe.h"
#include "firedodo_rgba_alpha_probe.h"
#include "firedodo_rr_guide_probe.h"
#include "firedodo_native_csm_shader_probe.h"
#include "firedodo_native_scene_lists_probe.h"
#include "firedodo_sky_beacon_probe.h"
#include "firedodo_viewer_texture_inbox.h"
#include "llviewercontrol.h"
#include "llviewerwindow.h"
#include "llappviewer.h"
#include "llgl.h"
#include "lldir.h"
#include "llframetimer.h"
#include "llfile.h"
#include "llerror.h"
#include "llvertexbuffer.h"
#include "llimagegl.h"
#include "llimage.h"
#include "llgltfmaterial.h"
#include "llrendertarget.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include <sstream>
#include "llglslshader.h"
#include "llviewershadermgr.h"
#include "pipeline.h"
#include "llviewercamera.h"
#include "llsky.h"
#include "lluuid.h"
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <psapi.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <wrl/client.h>
#include <delayimp.h>

thread_local FiredodoRenderFramePacket* tActiveRenderFramePacket = nullptr;

namespace firedodo_d3d12_scene
{
    void logSubmittedAvatarRepresentations(U32 frame, U64 serial, S32 packetSlot, U8 readyBuffers, const U32* billboardEpochs);
}

namespace firedodo_d3d12_cutover
{
    DirectNativeNextGenState& nextGenState() noexcept
    {
        // Immortal heap-allocated singleton so CRT atexit never destroys mutexes/vectors early.
        static DirectNativeNextGenState* const sState = new DirectNativeNextGenState();
        return *sState;
    }

    GpuMipFeedbackTable& gpuMipFeedbackTable() noexcept
    {
        static GpuMipFeedbackTable* const sTable = new GpuMipFeedbackTable();
        return *sTable;
    }

    DirectNativeMasterSrvCacheState& masterSrvCacheState() noexcept
    {
        static DirectNativeMasterSrvCacheState* const sState = new DirectNativeMasterSrvCacheState();
        return *sState;
    }

    static FramePacing300Tracker sFramePacing300Tracker;

    void resetFramePacing300TrackerLocked() noexcept
    {
        sFramePacing300Tracker.reset();
    }

    // Dynamic resolution. The size is chosen under the renderer's lock; the two flags are read by the main thread.
    static firedodo_d3d12_dynamic_resolution::WorldSize sWorldSize;
    static std::atomic<bool> sWorldCanShrink{false}; // the graphics card is too slow, and the world can be drawn smaller
    static std::atomic<bool> sWorldIsShrunk{false};  // the world is drawn smaller than the quality the user has chosen

    float dynamicResolutionTargetFpsMainThread() noexcept
    {
        static LLCachedControl<bool> on(gSavedSettings, "RenderDynamicResolution", false);
        if (!on()) return 0.0f;
        static LLCachedControl<U32> own(gSavedSettings, "RenderDynamicResolutionTargetFPS", 60u);
        static LLCachedControl<bool> tuning(gSavedSettings, "AutoTuneFPS", false);
        static LLCachedControl<U32> tuningFps(gSavedSettings, "TargetFPS", 0u);
        static LLCachedControl<bool> vsync(gSavedSettings, "RenderVSyncEnable", false);
        static LLCachedControl<bool> limited(gSavedSettings, "FSLimitFramerate", false);
        static LLCachedControl<U32> limitFps(gSavedSettings, "FramePerSecondLimit", 0u);
        LLWindow* window = vsync() && gViewerWindow ? gViewerWindow->getWindow() : nullptr;
        return static_cast<float>(firedodo_d3d12_dynamic_resolution::targetFps(
            own(), tuning() ? tuningFps() : 0u, window ? std::max(0, window->getRefreshRate()) : 0, limited() ? limitFps() : 0u));
    }

    // The size comes in as the quality the user has chosen and goes out as what the graphics card has time for.
    static void applyDynamicResolutionLocked(
        const FiredodoRenderSettingsSnapshot& settings, bool dlss, bool fsr, bool nativeTaa,
        U32 width, U32 height, U32& renderW, U32& renderH) noexcept
    {
        using namespace firedodo_d3d12_dynamic_resolution;
        const Size output{width, height};
        const Size top{renderW, renderH};
        Size least{};
        // Ray Reconstruction takes only one size, and frame generation is told the size when it starts.
        const bool rayReconstruction =
            dlss && settings.renderDirectXRaytracing && settings.renderDlssRayReconstruction &&
            firedodoIsStagedDlssRrRuntimeAvailable() && !nextGenState().dlssRrFallbackToHandDenoise;
        if (!rayReconstruction && !settings.renderDlssFrameGen && !settings.renderFsr3FrameGen)
        {
            if (dlss) firedodoGetNativeD3D12DlssLeastSize(least.w, least.h);
            else if (fsr || nativeTaa) least = leastOf(output, top, fsr);
        }
        const U64 changes = sWorldSize.changes();
        const Ladder before = sWorldSize.controller().ladder();
        const double targetMs = settings.renderDynamicResolutionFps > 0.0f ? 1000.0 / settings.renderDynamicResolutionFps : 0.0;
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const Size size = sWorldSize.choose(output, top, least, targetMs, now);
        const Controller& controller = sWorldSize.controller();
        renderW = size.w;
        renderH = size.h;
        if (targetMs > 0.0 && !(controller.ladder() == before))
        {
            const Size& low = controller.ladder().at(controller.ladder().last);
            LL_INFOS("Firedodo") << "[D3D12DynRes] window=" << width << "x" << height
                << " most=" << top.w << "x" << top.h << " least=" << low.w << "x" << low.h
                << " steps=" << controller.ladder().last << " target=" << settings.renderDynamicResolutionFps << " fps"
                << (rayReconstruction ? " (one size: Ray Reconstruction)" : "") << LL_ENDL;
        }
        // The first changes one by one; after that the telemetry line has their number.
        if (sWorldSize.changes() != changes && changes < 40u)
        {
            LL_INFOS("Firedodo") << "[D3D12DynRes] world=" << size.w << "x" << size.h << " step=" << controller.step()
                << "/" << controller.ladder().last << " target=" << targetMs << " ms" << LL_ENDL;
        }
    }
} // namespace firedodo_d3d12_cutover

// The older tuning of figures and view distance waits while the size of the world does its part: down as long as it can
// be drawn smaller, up until it has the quality the user has chosen.
bool firedodoDynamicResolutionActsFirst(bool lowering) noexcept
{
    return (lowering ? firedodo_d3d12_cutover::sWorldCanShrink : firedodo_d3d12_cutover::sWorldIsShrunk)
        .load(std::memory_order_relaxed);
}
extern void firedodoBumpLluiTreeMutationEpoch() noexcept;
extern float firedodoQueryDirectNativeDxrMinSkyLightShare() noexcept;
extern float firedodoQueryDirectNativeDxrRoomLightLevel() noexcept;
extern float firedodoQueryDirectNativeDxrRoomLightEnough() noexcept;
extern std::uint64_t firedodoQueryDirectNativeStaticArenaRecycleEpoch() noexcept;

namespace firedodo_d3d12_csm_indirect
{
    using PfnCsmLoadOrCreateComputePso = HRESULT(*)(
        ID3D12Device*,
        const wchar_t*,
        const D3D12_COMPUTE_PIPELINE_STATE_DESC&,
        ID3D12PipelineState**) noexcept;
    void setCsmIndirectComputePsoFactory(PfnCsmLoadOrCreateComputePso fn) noexcept;
}

namespace firedodo_d3d12_cutover
{
thread_local FiredodoNativeSceneListsProbe tSceneListsProbe;
thread_local NativeSceneCpuProbe tNativeSceneCpuProbe;
}
namespace
{
using firedodo_d3d12_cutover::tSceneListsProbe;
using firedodo_d3d12_cutover::tNativeSceneCpuProbe;
}

FiredodoNativeSceneListsProbe firedodoExchangeNativeSceneListsProbeForTest(
    const FiredodoNativeSceneListsProbe& probe) noexcept
{
    const auto previous = tSceneListsProbe;
    tSceneListsProbe = probe;
    return previous;
}

firedodo_d3d12_cutover::NativeSceneCpuProbe firedodo_d3d12_cutover::exchangeNativeSceneCpuProbeForTest(
    const NativeSceneCpuProbe& probe) noexcept
{
    const auto previous = tNativeSceneCpuProbe;
    tNativeSceneCpuProbe = probe;
    return previous;
}

thread_local FiredodoNativeCsmShaderProbe tCsmShaderProbe = nullptr;

FiredodoNativeCsmShaderProbe firedodoExchangeNativeCsmShaderProbeForTest(
    FiredodoNativeCsmShaderProbe probe) noexcept
{
    const auto previous = tCsmShaderProbe;
    tCsmShaderProbe = probe;
    return previous;
}

#define XXH_INLINE_ALL
#include "xxhash/xxhash.h"


namespace firedodo_self_tex_pin
{
constexpr std::size_t kRingCap = 1024u;
std::mutex gMutex;
std::unordered_map<U64, U8> gKeys;
std::array<U64, kRingCap> gRing{};
std::size_t gCursor = 0u;
} // namespace firedodo_self_tex_pin

namespace firedodo_world_tex_pin
{
std::mutex gMutex;
std::unordered_set<U64> gPinnedKeys;
} // namespace firedodo_world_tex_pin

void firedodoPinWorldTextureKey(U64 texKey) noexcept
{
    if (texKey == 0u)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(firedodo_world_tex_pin::gMutex);
    firedodo_world_tex_pin::gPinnedKeys.insert(texKey);
}

void firedodoNoteSelfAvatarWorldTextureKey(U64 texKey) noexcept
{
    if (texKey == 0u)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(firedodo_self_tex_pin::gMutex);
    if (firedodo_self_tex_pin::gKeys.find(texKey) != firedodo_self_tex_pin::gKeys.end())
    {
        return;
    }
    const U64 old = firedodo_self_tex_pin::gRing[firedodo_self_tex_pin::gCursor];
    if (old != 0u)
    {
        firedodo_self_tex_pin::gKeys.erase(old);
    }
    firedodo_self_tex_pin::gRing[firedodo_self_tex_pin::gCursor] = texKey;
    firedodo_self_tex_pin::gCursor = (firedodo_self_tex_pin::gCursor + 1u) % firedodo_self_tex_pin::kRingCap;
    firedodo_self_tex_pin::gKeys[texKey] = 1u;
}


namespace firedodo_d3d12_cutover
{
bool isSelfAvatarPinnedWorldTexKey(U64 texKey) noexcept
{
    if (texKey == 0u)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(firedodo_self_tex_pin::gMutex);
    return firedodo_self_tex_pin::gKeys.find(texKey) != firedodo_self_tex_pin::gKeys.end();
}

bool isPermanentPinnedWorldTexKey(U64 texKey) noexcept
{
    if (texKey == 0u)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(firedodo_world_tex_pin::gMutex);
    return firedodo_world_tex_pin::gPinnedKeys.find(texKey) != firedodo_world_tex_pin::gPinnedKeys.end();
}

bool isPinnedWorldTexKey(U64 texKey) noexcept
{
    return isSelfAvatarPinnedWorldTexKey(texKey) || isPermanentPinnedWorldTexKey(texKey);
}
    std::atomic<std::uint32_t> sActiveWorldRenderWidth{0u};
    std::atomic<std::uint32_t> sActiveWorldRenderHeight{0u};
    std::atomic<std::uint32_t> sActiveOutputWidth{0u};
    std::atomic<std::uint32_t> sActiveOutputHeight{0u};
    std::atomic<bool> sHasLiveDirectPresentDevice{false};
    std::atomic<std::uint32_t> sDirtyWorldTexUploadCountAtomic{0u};
    std::atomic<std::size_t> sDirtyWorldTexUploadBytesAtomic{0u};
    std::atomic<std::uint32_t> sPendingWorldTexStagingCount{0u};
    std::atomic<std::size_t> sPendingWorldTexStagingBytes{0u};

    P23CoreFrameDiagAtomics sP23CoreDiag;
    std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> sWorldTexGpuIsBc5Bits{};
    std::atomic<U64> sWorldTexResidencyMutationEpoch{1u};
    static std::mutex sWorldTexDirtyResidencyMutex;
    static std::array<U32, kMaxWorldTexDirtyResidencySlots> sWorldTexDirtyResidencySlots{};
    static std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> sWorldTexDirtyResidencyBits{};
    static U32 sWorldTexDirtyResidencyCount = 0u;
    static bool sWorldTexDirtyResidencyOverflow = false;

    void recordWorldTexDirtyResidencySlot(U32 wi) noexcept
    {
        if (wi >= kDirectNativeWorldTexSlotCount) return;
        std::lock_guard<std::mutex> lock(sWorldTexDirtyResidencyMutex);
        if (sWorldTexDirtyResidencyOverflow) return;
        const U64 mask = U64{1u} << (wi & 63u);
        if ((sWorldTexDirtyResidencyBits[wi >> 6u] & mask) != 0u) return;
        if (sWorldTexDirtyResidencyCount >= kMaxWorldTexDirtyResidencySlots)
        {
            sWorldTexDirtyResidencyOverflow = true;
            return;
        }
        sWorldTexDirtyResidencyBits[wi >> 6u] |= mask;
        sWorldTexDirtyResidencySlots[sWorldTexDirtyResidencyCount++] = wi;
    }

    void invalidateAllWorldTexResidencySnap() noexcept
    {
        std::lock_guard<std::mutex> lock(sWorldTexDirtyResidencyMutex);
        sWorldTexDirtyResidencyOverflow = true;
    }

    void clearWorldTexDirtyResidencySlots() noexcept
    {
        std::lock_guard<std::mutex> lock(sWorldTexDirtyResidencyMutex);
        for (U32 i = 0u; i < sWorldTexDirtyResidencyCount; ++i)
        {
            const U32 wi = sWorldTexDirtyResidencySlots[i];
            if (wi < kDirectNativeWorldTexSlotCount)
            {
                sWorldTexDirtyResidencyBits[wi >> 6u] &= ~(U64{1u} << (wi & 63u));
            }
        }
        sWorldTexDirtyResidencyCount = 0u;
        sWorldTexDirtyResidencyOverflow = false;
    }

    void drainWorldTexDirtyResidencySlots(
        std::array<U32, kMaxWorldTexDirtyResidencySlots>& outSlots,
        U32& outCount,
        bool& outOverflow) noexcept
    {
        std::lock_guard<std::mutex> lock(sWorldTexDirtyResidencyMutex);
        outOverflow = sWorldTexDirtyResidencyOverflow;
        outCount = sWorldTexDirtyResidencyCount;
        for (U32 i = 0u; i < outCount; ++i)
        {
            const U32 wi = sWorldTexDirtyResidencySlots[i];
            outSlots[i] = wi;
            if (wi < kDirectNativeWorldTexSlotCount)
            {
                sWorldTexDirtyResidencyBits[wi >> 6u] &= ~(U64{1u} << (wi & 63u));
            }
        }
        sWorldTexDirtyResidencyCount = 0u;
        sWorldTexDirtyResidencyOverflow = false;
    }

    void bumpWorldTexResidencyMutationEpoch() noexcept
    {
        sWorldTexResidencyMutationEpoch.fetch_add(1u, std::memory_order_release);
    }

    bool recordCacheOptEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept -> bool {
            const char* env = std::getenv("FIREDODO_D3D12_RECORD_CACHE_OPT");
            if (env && env[0] != '\0')
            {
                if (_stricmp(env, "0") == 0 ||
                    _stricmp(env, "false") == 0 ||
                    _stricmp(env, "off") == 0 ||
                    _stricmp(env, "disabled") == 0)
                {
                    return false;
                }
            }
            return true;
        }();
        return sEnabled;
    }

    void syncWorldTexGpuBc5BitLocked(U32 wi, bool isBc5) noexcept
    {
        if (wi >= kDirectNativeWorldTexSlotCount) return;
        const U64 mask = U64{1} << (wi & 63u);
        if (isBc5)
        {
            sWorldTexGpuIsBc5Bits[wi >> 6u] |= mask;
        }
        else
        {
            sWorldTexGpuIsBc5Bits[wi >> 6u] &= ~mask;
        }
        recordWorldTexDirtyResidencySlot(wi);
        bumpWorldTexResidencyMutationEpoch();
    }




    // Wave 1A Etapp 2.3: Dedicated render-frame mutex (serializes D3D12 frame recording, GPU fence waits,
    // targets, and command lists) decoupled from the fine-grained world-texture registry mutex (st.mutex).
    // Lock order invariant: renderFrameMutex() -> st.mutex (NEVER lock renderFrameMutex() inside st.mutex).
    std::recursive_mutex& renderFrameMutex() noexcept
    {
        static std::recursive_mutex* const sMutex = new std::recursive_mutex();
        return *sMutex;
    }

    std::atomic<U64> sWorldTexRegistryLockCount{0u};
    std::atomic<U64> sWorldTexRegistryMaxWaitNs{0u};


    std::array<std::atomic<U32>, kFiredodoAvatarImpostorMaxSlots> sImpostorSlotValidEpoch{};
    std::array<std::atomic<U8>, kFiredodoAvatarImpostorMaxSlots> sImpostorSlotIsJellyDoll{};
    std::array<std::atomic<U8>, kFiredodoAvatarImpostorMaxSlots> sImpostorSlotIncompleteTextures{};

    void resetSubmittedImpostorTiles() noexcept;
    void publishSubmittedImpostorTiles() noexcept;
    const U32* recordedMainBillboardEpochs() noexcept;

    void resetAllImpostorSlotEpochs() noexcept
    {
        resetSubmittedImpostorTiles();
        for (std::size_t i = 0u; i < kFiredodoAvatarImpostorMaxSlots; ++i)
        {
            sImpostorSlotValidEpoch[i].store(0u, std::memory_order_release);
            sImpostorSlotIsJellyDoll[i].store(0u, std::memory_order_relaxed);
            sImpostorSlotIncompleteTextures[i].store(0u, std::memory_order_relaxed);
            sImpostorSlotIncompleteMeshesOrSlices[i].store(0u, std::memory_order_relaxed);
        }
    }

    // Strictly clamped to [0 .. kUnifiedWorldSyncEnd - 1] so [kUnifiedWorldSyncEnd .. 32767] unified sub-ranges are never overwritten.
    std::array<bool, kDirectNativeSrvFrameRegionCount> sSrvSlotNeedsFullSync{true, true, true};
    std::array<std::array<U64, kDirectNativeSrvDirtyWords>, kDirectNativeSrvFrameRegionCount> sSrvSlotDirtyWords{};
    std::array<U32, kDirectNativeSrvFrameRegionCount> sSrvSlotDirtyMin{
        kUnifiedWorldSyncEnd, kUnifiedWorldSyncEnd, kUnifiedWorldSyncEnd};
    std::array<U32, kDirectNativeSrvFrameRegionCount> sSrvSlotDirtyMax{0u, 0u, 0u};

    void markAllMasterSrvSlotsFullSyncLocked() noexcept
    {
        for (U32 s = 0u; s < kDirectNativeSrvFrameRegionCount; ++s)
        {
            sSrvSlotNeedsFullSync[s] = true;
            sSrvSlotDirtyWords[s].fill(0u);
            sSrvSlotDirtyMin[s] = kUnifiedWorldSyncEnd;
            sSrvSlotDirtyMax[s] = 0u;
        }
        masterSrvCacheState().lastBoundLocalProbeRadRes = nullptr;
        masterSrvCacheState().lastBoundLocalProbeRadGen = 0u;
        masterSrvCacheState().lastBoundLocalProbeIrrRes = nullptr;
        masterSrvCacheState().lastBoundLocalProbeIrrGen = 0u;
        masterSrvCacheState().hasInitializedNullLocalProbeSrvs = false;
        masterSrvCacheState().lastBoundMultiProbeRadRes.fill(nullptr);
        masterSrvCacheState().lastBoundMultiProbeRadGen.fill(0u);
        masterSrvCacheState().lastBoundMultiProbeIrrRes.fill(nullptr);
        masterSrvCacheState().lastBoundMultiProbeIrrGen.fill(0u);
        masterSrvCacheState().hasInitializedNullMultiProbeSrvs = false;
        nextGenState().lastBoundMultiProbeArrayHeap = nullptr;
        nextGenState().lastBoundMultiProbeMetaRes = nullptr;
        nextGenState().lastBoundMultiProbeMetaHeap = nullptr;
        masterSrvCacheState().lastBoundWaterSceneDepth = nullptr;
        masterSrvCacheState().lastBoundWaterSceneDepthHeap = nullptr;
        masterSrvCacheState().lastBoundWaterOpaqueShoreDepth = nullptr;
        masterSrvCacheState().lastBoundWaterOpaqueShoreDepthHeap = nullptr;
        masterSrvCacheState().lastBoundWaterTargetsHeap = nullptr;
        masterSrvCacheState().lastBoundPlanarMirrorHeap = nullptr;
        masterSrvCacheState().lastBoundGtaoTargetsHeap = nullptr;
        nextGenState().lastBoundWeatherShelterDepth = nullptr;
        nextGenState().lastBoundWeatherShelterHeap = nullptr;
        nextGenState().lastBoundWeatherCloudMap = nullptr;
        nextGenState().lastBoundWeatherCloudMapHeap = nullptr;
        nextGenState().lastBoundWeatherVolClouds = nullptr;
        nextGenState().lastBoundWeatherVolCloudsHeap = nullptr;
        nextGenState().boundWaterLandD3D12 = nullptr;
        nextGenState().boundWaterLandHeap = nullptr;
        nextGenState().lastBoundWaterFoam = nullptr;
        nextGenState().lastBoundWaterFoamHeap = nullptr;
    }

    void markMasterSrvDescriptorDirtyLocked(U32 descIdx) noexcept
    {
        if (descIdx >= kUnifiedWorldSyncEnd) return;
        const U32 wordIdx = descIdx >> 6u;
        const U64 bitMask = U64{1u} << (descIdx & 63u);
        for (U32 s = 0u; s < kDirectNativeSrvFrameRegionCount; ++s)
        {
            if (sSrvSlotNeedsFullSync[s]) continue;
            sSrvSlotDirtyWords[s][wordIdx] |= bitMask;
            if (descIdx < sSrvSlotDirtyMin[s]) sSrvSlotDirtyMin[s] = descIdx;
            if (descIdx > sSrvSlotDirtyMax[s]) sSrvSlotDirtyMax[s] = descIdx;
        }
    }

    U32 syncMasterSrvHeapToFrameSlotLocked(
        ID3D12Device* dev,
        ID3D12DescriptorHeap* masterHeap,
        ID3D12DescriptorHeap* shaderHeap,
        U32 descriptorSize,
        U32 slot) noexcept
    {
        if (!dev || !masterHeap || !shaderHeap || slot >= kDirectNativeSrvFrameRegionCount)
        {
            return 0u;
        }
        const D3D12_CPU_DESCRIPTOR_HANDLE srcBase = masterHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE dstBase = shaderHeap->GetCPUDescriptorHandleForHeapStart();
        dstBase.ptr += static_cast<SIZE_T>(slot) * kDirectNativeSrvHeapDescriptors * descriptorSize;

        if (sSrvSlotNeedsFullSync[slot])
        {
            dev->CopyDescriptorsSimple(
                kUnifiedWorldSyncEnd,
                dstBase,
                srcBase,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            sSrvSlotNeedsFullSync[slot] = false;
            sSrvSlotDirtyWords[slot].fill(0u);
            sSrvSlotDirtyMin[slot] = kUnifiedWorldSyncEnd;
            sSrvSlotDirtyMax[slot] = 0u;
            return kUnifiedWorldSyncEnd;
        }

        const U32 minIdx = sSrvSlotDirtyMin[slot];
        const U32 maxIdx = sSrvSlotDirtyMax[slot];
        if (minIdx > maxIdx || minIdx >= kUnifiedWorldSyncEnd)
        {
            return 0u;
        }

        auto& words = sSrvSlotDirtyWords[slot];
        const U32 clampedMax = std::min<U32>(maxIdx, kUnifiedWorldSyncEnd - 1u);
        const U32 minWord = minIdx >> 6u;
        const U32 maxWord = clampedMax >> 6u;
        U32 copiedTotal = 0u;
        U32 activeRunStart = kUnifiedWorldSyncEnd;
        U32 activeRunEnd = 0u;

        auto flushActiveRun = [&]() noexcept {
            if (activeRunStart >= kUnifiedWorldSyncEnd || activeRunEnd <= activeRunStart)
            {
                return;
            }
            const U32 runCount = activeRunEnd - activeRunStart;
            D3D12_CPU_DESCRIPTOR_HANDLE srcRun = srcBase;
            srcRun.ptr += static_cast<SIZE_T>(activeRunStart) * descriptorSize;
            D3D12_CPU_DESCRIPTOR_HANDLE dstRun = dstBase;
            dstRun.ptr += static_cast<SIZE_T>(activeRunStart) * descriptorSize;
            dev->CopyDescriptorsSimple(
                runCount,
                dstRun,
                srcRun,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            copiedTotal += runCount;
            activeRunStart = kUnifiedWorldSyncEnd;
            activeRunEnd = 0u;
        };

        for (U32 wIdx = minWord; wIdx <= maxWord; ++wIdx)
        {
            U64 w = words[wIdx];
            words[wIdx] = 0u;
            while (w != 0u)
            {
                unsigned long bit = 0ul;
                _BitScanForward64(&bit, w);
                const U32 descIdx = (wIdx << 6u) + static_cast<U32>(bit);
                if (descIdx > clampedMax)
                {
                    break;
                }
                const U64 shifted = w >> bit;
                unsigned long zeroBit = 0ul;
                const U32 runLen = _BitScanForward64(&zeroBit, ~shifted)
                    ? std::min<U32>(static_cast<U32>(zeroBit), 64u - static_cast<U32>(bit))
                    : (64u - static_cast<U32>(bit));
                if (static_cast<U32>(bit) + runLen >= 64u)
                {
                    w = 0u;
                }
                else
                {
                    w &= ~(((U64{1u} << runLen) - 1ull) << bit);
                }
                const U32 segEnd = std::min<U32>(descIdx + runLen, clampedMax + 1u);
                if (activeRunStart < kUnifiedWorldSyncEnd && descIdx == activeRunEnd)
                {
                    activeRunEnd = segEnd;
                }
                else
                {
                    flushActiveRun();
                    activeRunStart = descIdx;
                    activeRunEnd = segEnd;
                }
            }
            if ((wIdx + 1u) * 64u != activeRunEnd)
            {
                flushActiveRun();
            }
        }
        flushActiveRun();

        sSrvSlotDirtyMin[slot] = kUnifiedWorldSyncEnd;
        sSrvSlotDirtyMax[slot] = 0u;
        return copiedTotal;
    }



    // 2048x2048x4 R32_TYPELESS / D32_FLOAT 4-cascade static shadow depth cache (decoupled from WM_SIZE).
    DirectNativeStaticShadowCacheState sStaticShadowCache;

    DirectNativeStaticProjectorShadowCacheState sStaticProjectorShadowCache;

    double firedodoCsmCascadeOrthoRadiusMeters(
        std::size_t ci,
        bool rtxReplaceShadowsActive,
        float rtxShadowClarity) noexcept
    {
        if (rtxReplaceShadowsActive)
        {
            // R79 (B3): Wire RenderRTXShadowClarity (UI range 0.5..4.0, default 1.5 = balanced).
            // At default 1.5, scale == 1.0 -> exact {6.8, 24.0, 78.0, 236.0}. Higher clarity tightens
            // near cascades for sharper close-up texel density; lower clarity widens C0/C1 for smoother mid-range.
            const double clarity = std::clamp(
                std::isfinite(rtxShadowClarity) ? static_cast<double>(rtxShadowClarity) : 1.5,
                0.5,
                4.0);
            const double ratio = 1.5 / clarity;
            const double r0 = std::clamp(6.8 * ratio, 4.0, 11.5);
            const double r1 = std::clamp(24.0 * std::sqrt(ratio), 16.0, 34.0);
            const double r2 = std::clamp(78.0 * std::pow(ratio, 0.25), 62.0, 96.0);
            const double r3 = 236.0;
            const double radii[4] = {r0, r1, r2, r3};
            return radii[std::min<std::size_t>(ci, 3u)];
        }
        // Tighter near cascade (7.5m vs 13.5m) gives 1.8x sharper avatar self-shadows in non-DXR mode.
        static constexpr double kStockRadii[4] = {7.5, 34.0, 118.0, 236.0};
        return kStockRadii[std::min<std::size_t>(ci, 3u)];
    }


    StaticArenaCasterMotionTracker sStaticCasterMotionTracker;

    // Fas 19: Leaf-mutex external fence-deferred COM retirement queue (deadlock-free from any thread/lock context).
    std::mutex sExternalDeferredReleaseMutex;
    std::vector<D3D12DeferredReleaseEntry> sExternalDeferredReleaseStaging;
    std::atomic<bool> sHasExternalDeferredReleases{false};
    std::atomic<bool> sNativeDeviceLiveForDeferredRelease{false};
    std::atomic<U64> sLatestKnownFenceTargetAtomic{1u};

    void drainExternalDeferredReleasesLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        if (!sHasExternalDeferredReleases.load(std::memory_order_acquire))
        {
            return;
        }
        std::vector<D3D12DeferredReleaseEntry> drained;
        {
            std::lock_guard<std::mutex> lock(sExternalDeferredReleaseMutex);
            drained.swap(sExternalDeferredReleaseStaging);
            sHasExternalDeferredReleases.store(false, std::memory_order_release);
        }
        if (drained.empty())
        {
            return;
        }
        const U64 minSafeRetireFence = st.directPresentFenceValue + 1u;
        try
        {
            st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + drained.size());
            for (auto& item : drained)
            {
                if (!item.resource) continue;
                item.retireFenceValue = std::max<U64>(item.retireFenceValue, minSafeRetireFence);
                st.deferredReleaseQueue.push_back(item);
            }
        }
        catch (...)
        {
            // Never release immediately while older frames are in flight if device is live; push back to staging.
            std::lock_guard<std::mutex> lock(sExternalDeferredReleaseMutex);
            try
            {
                sExternalDeferredReleaseStaging.insert(
                    sExternalDeferredReleaseStaging.end(), drained.begin(), drained.end());
                sHasExternalDeferredReleases.store(true, std::memory_order_release);
            }
            catch (...)
            {
            }
        }
    }

    // Async texture encode cancellation tokens & upload buffer idle-shrink counters.
    static_assert((kWorldTexKeyEvictBuckets & (kWorldTexKeyEvictBuckets - 1u)) == 0u);
    std::atomic<U64> sAsyncWorldTexGlobalEpoch{1u};
    std::atomic<U64> sAsyncWorldTexTeleportCutoffFrame{0u};
    std::atomic<U64> sTeleportWorldTexDrainCompletedCutoff{0u};
    std::atomic<U64> sTeleportWorldTexDrainCompletedFrame{0u};
    std::atomic<U64> sTeleportWorldTexDrainCompletedBytes{0u};
    std::atomic<bool> sWorldTexHasAllocatableSlotAtomic{true};
    std::array<std::atomic<U64>, kDirectNativeWorldTexSlotCount> sWorldTexSlotGenerationAtomic{};
    std::array<std::atomic<U64>, kWorldTexKeyEvictBuckets> sWorldTexKeyEvictEpoch{};
    U64 sLastObservedWorldRegion = 0u;
    std::array<float, 3> sLastObservedWorldCameraOrigin{};
    bool sHasObservedWorldCameraOrigin = false;
    bool sLastObservedWorldStarted = false;
    U64 sLastImpostorActiveFrameSerial = 0u;
    bool sDirectNativeCmdListOpen = false;
    std::array<U32, 3> sWorldTexUploadIdleFrames{};
    std::array<U32, 3> sWorldDynVbIdleFrames{};
    std::array<U32, 3> sWorldDynIbIdleFrames{};

    // Lightweight GDDR6X residency recovery for frame-critical render targets, depth/shadow maps,
    // G-buffers, transient alias heap, and AMD FSR 3.1 upscale buffers after WDDM VRAM pressure
    // (e.g. toggling DXR ON -> OFF in a busy club or teleporting back to a quiet region).
    // Windows WDDM VidMm does NOT automatically migrate demoted D3D12 allocations out of Non-Local
    // PCIe System RAM back into Dedicated GDDR6X merely because DXR freed 2 GB; draining the GPU
    // queue, retiring deferred/DXR frees, reaping empty slabs, and cycling Evict + MakeResident
    // under D3D12_RESIDENCY_PRIORITY_MAXIMUM pulls every core render target straight back into GDDR6X.
    static bool recoverDirectNativeRenderTargetResidencyLocked(
        FiredodoD3D12NativeCutoverState& st,
        const char* reason,
        bool releaseDxrAuxTargets) noexcept
    {
        if (!st.directPresentDevice || !st.directPresentQueue ||
            sDirectNativeCmdListOpen ||
            isNativeD3D12DeviceRemoved(st.directPresentDevice, st.directPresentFence))
        {
            return false;
        }
        if (!drainDirectNativeQueueLocked(st, reason, false))
        {
            return false;
        }
        retireDirectNativeDeferredResourcesLocked(st, st.directPresentFenceValue);
        if (releaseDxrAuxTargets)
        {
            releaseDirectNativeNextGenTargetsLocked(
                st,
                true,
                DirectNativeNextGenState::kNgGroupRrGuide |
                    DirectNativeNextGenState::kNgGroupDxrDenoise);
        }
        const U64 reapedSlabBytes = textureSlabAllocator().reapEmptySlabs(0u);

        // AMD FSR 3.1 allocates ~458 MB of opaque internal textures inside amd_fidelityfx_upscaler_dx12.dll;
        // destroying the upscale context while the queue is idle lets evaluateUpscale() recreate it
        // seamlessly inside Dedicated GDDR6X on this exact frame.
        bool fsr3Reset = false;
        if (firedodo_fsr3::hasUpscaleContext())
        {
            firedodo_fsr3::destroyUpscaleContext();
            fsr3Reset = true;
        }

        ID3D12Device* const dev = st.directPresentDevice;
        auto& ng = nextGenState();
        std::vector<ID3D12Pageable*> pageables;
        pageables.reserve(24u);
        auto addUnique = [&](ID3D12Pageable* obj) noexcept {
            if (!obj) return;
            // A surface in kept memory (dynamic resolution) cannot be moved on its own, only that memory can.
            if (ID3D12Heap* const memory = firedodo_d3d12_kept_surfaces::keptMemoryOf(obj)) obj = memory;
            for (ID3D12Pageable* existing : pageables)
            {
                if (existing == obj) return;
            }
            pageables.push_back(obj);
        };

        // Committed core render targets, depth/shadow arrays, G-buffers, and static shadow caches.
        // NEVER include swapchain backbuffers, shader-visible descriptor heaps, or placed resources.
        addUnique(st.directPresentTargetD3D12);
        addUnique(st.directPresentUiLayerD3D12);
        addUnique(st.directPresentCompositeD3D12);
        addUnique(st.directPresentWorldHdrD3D12);
        addUnique(st.directPresentWorldHdrUpscaledD3D12);
        addUnique(st.directPresentDepthD3D12);
        addUnique(st.directPresentUiDepthD3D12);
        addUnique(st.directPresentShadowDepthD3D12);
        addUnique(sStaticShadowCache.directPresentStaticShadowCacheD3D12);
        addUnique(sStaticProjectorShadowCache.cacheDepthD3D12);
        addUnique(ng.directPresentVelocityD3D12);
        addUnique(ng.directPresentThinGBufferD3D12);
        addUnique(ng.directPresentPrimaryAlbedoD3D12);
        addUnique(ng.directPresentHiZPyramidD3D12);
        addUnique(ng.directPresentPreAlphaHdrD3D12);
        addUnique(ng.directPresentDlssTransparencyHintD3D12);
        addUnique(ng.projectorShadowDepthD3D12);

        std::vector<ID3D12Pageable*> transientPageables;
        ng.directTransientPool.collectResidentPageables(transientPageables);
        for (ID3D12Pageable* tp : transientPageables)
        {
            addUnique(tp);
        }

        std::vector<ID3D12Pageable*> evicted;
        evicted.reserve(pageables.size());
        for (ID3D12Pageable* obj : pageables)
        {
            setD3D12PageableResidencyPriorityMaximum(dev, obj);
            ID3D12Pageable* one[1] = {obj};
            if (SUCCEEDED(dev->Evict(1u, one)))
            {
                evicted.push_back(obj);
            }
        }

        std::size_t recoveredCount = 0u;
        if (!evicted.empty())
        {
            if (SUCCEEDED(dev->MakeResident(static_cast<UINT>(evicted.size()), evicted.data())))
            {
                recoveredCount = evicted.size();
            }
            else
            {
                for (ID3D12Pageable* obj : evicted)
                {
                    ID3D12Pageable* one[1] = {obj};
                    if (SUCCEEDED(dev->MakeResident(1u, one)))
                    {
                        ++recoveredCount;
                    }
                    else
                    {
                        LL_WARNS("Firedodo")
                            << "[VRAM] MakeResident fallback failed during " << reason << LL_ENDL;
                    }
                }
            }
        }

        sStaticShadowCache.invalidate();
        sStaticProjectorShadowCache.invalidate();

        LL_INFOS("Firedodo")
            << "[VRAM] Recovered GDDR6X residency (" << reason << "): targets="
            << recoveredCount << "/" << pageables.size()
            << " fsr3Reset=" << (fsr3Reset ? 1 : 0)
            << " dxrAuxReleased=" << (releaseDxrAuxTargets ? 1 : 0)
            << " reapedSlabsMiB=" << (reapedSlabBytes / (1024ull * 1024ull))
            << LL_ENDL;
        return true;
    }



    // The FastCache can finish before the scene asks for this native texture token.
    // Keep a short-lived copy of small previews without retaining an LLImageRaw.

    std::mutex sFastCachePreviewMutex;
    std::array<FastCachePreview, 4096> sFastCachePreviews{};

    FastCachePreview& fastCachePreviewForKey(U64 key) noexcept
    {
        const std::size_t idx =
            static_cast<std::size_t>((key * 11400714819323198485ull) >> 52u) &
            (sFastCachePreviews.size() - 1u);
        return sFastCachePreviews[idx];
    }

    using firedodo_d3d12_bc5::kTableSize;
    std::mutex sWorldTexRolesMutex;
    std::unordered_map<U64, WorldTexRoleEntry> sWorldTexRoles;
    std::unordered_set<U64> sWorldTexLegacyEmissiveDiffuseKeys;
    std::unordered_set<U64> sWorldTexBc7MaterialKeys;
    std::atomic<U32> sWorldTexBc7MaterialKeyCount{0u};
    std::unordered_set<U64> sWorldTexLinearDataKeys;
    std::atomic<U32> sWorldTexLinearDataKeyCount{0u};
    std::atomic<U64> sWorldTexRolesMutationEpoch{1u};
    static std::atomic<U32> sWorldTexNormalRoleCount{0u};
    static U32 sNextWorldTexRoleSlotId = 0u;
    U32 sWorldBc5FullChannelsRequired = 0u;
    U32 sWorldBc5EarlyRawKeys = 0u;
    U64 sWorldBc5CanceledStagingBytes = 0u;
    U64 sPbrGeometricAlphaDraws = 0u;
    U64 sPbrAlphaSidednessDraws = 0u;
    U64 sPbrEmissiveRgbDraws = 0u;
    U64 sPbrCapturedIblEligibleDraws = 0u;
    U64 sPbrAuthoredMaskDraws = 0u;
    U64 sPbrRoleUvDraws = 0u;
    U64 sAlphaGroupOrderDraws = 0u;
    U64 sAlphaGroupOrderMovedDraws = 0u;
    U64 sPbrOpaqueMapOrderDraws = 0u;
    U64 sPbrOpaqueMapOrderMovedDraws = 0u;
    U64 sRiggedAlphaOrderedDraws = 0u;
    U64 sRiggedAlphaTwoPassDraws = 0u;
    U64 sRiggedAlphaWboitDraws = 0u;
    U64 sRiggedAlphaPpllDraws = 0u;
    U64 sRiggedPbrGeometricAlphaDraws = 0u;

    U64 sLegacyAlphaNearGeometryDraws = 0u;

    bool parseLegacyAlphaNearGeometryEnv(const char* value) noexcept
    {
        return !(value && std::strcmp(value, "0") == 0);
    }

    bool legacyAlphaNearGeometryEnabled() noexcept
    {
        static const bool enabled =
            parseLegacyAlphaNearGeometryEnv(std::getenv("FIREDODO_D3D12_LEGACY_ALPHA_NEAR_GEOMETRY"));
        return enabled;
    }

    bool legacyAlphaMayCrossNearAfterPull(const std::array<float, 16>& viewProjection,
        const std::array<float, 16>& model, const std::array<float, 3>& center,
        const std::array<float, 3>& halfExtents) noexcept
    {
        (void)viewProjection;
        (void)model;
        (void)center;
        (void)halfExtents;
        // Phase 13: Vertex shader clamps the gentle 0.24 mm micro-tolerance smoothly at the
        // clip near plane without a discontinuous closestClipZ <= 0.0025f draw-level pop.
        return false;
    }

    bool useLegacyAlphaNearGeometry(bool enabled, bool sceneHasBounds, bool terrain,
        unsigned int kind, unsigned int flags, unsigned int pass, unsigned int alphaPass) noexcept
    {
        (void)enabled;
        (void)sceneHasBounds;
        (void)terrain;
        (void)kind;
        (void)flags;
        (void)pass;
        (void)alphaPass;
        return false;
    }

    bool pbrGeometricAlphaTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_PBR_ALPHA_GEOMETRIC_DEPTH");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool pbrAlphaSidednessTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_PBR_ALPHA_SIDEDNESS");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool riggedAlphaOrderedTrialEnabled() noexcept
    {
        const char* value = std::getenv("FIREDODO_D3D12_RIGGED_ALPHA_ORDERED");
        return value != nullptr && std::strcmp(value, "1") == 0;
    }

    bool riggedPbrGeometricDepthTrialEnabled() noexcept
    {
        const char* value = std::getenv("FIREDODO_D3D12_RIGGED_PBR_GEOMETRIC_DEPTH");
        return !(value && std::strcmp(value, "0") == 0);
    }

    bool multiCommandListEnabled() noexcept
    {
        const char* value = std::getenv("FIREDODO_D3D12_MULTI_CL");
        return !(value && (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0));
    }

    bool bindlessSceneTrialEnabled() noexcept
    {
        const char* value = std::getenv("FIREDODO_D3D12_BINDLESS");
        return !(value && (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0));
    }

    bool executeIndirectTrialEnabled() noexcept
    {
        const char* value = std::getenv("FIREDODO_D3D12_EXECUTE_INDIRECT");
        return bindlessSceneTrialEnabled() &&
            !(value && (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0));
    }



    std::atomic<bool> sGpuBc7EnabledAtomic{true};
    std::atomic<bool> sGpuMipFeedbackEnabledAtomic{true};


    const FiredodoRenderSettingsSnapshot& activeRenderSettings(
        FiredodoRenderSettingsSnapshot& fallbackStorage) noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings;
        }
        fallbackStorage = captureRenderSettingsSnapshotMainThreadImpl();
        return fallbackStorage;
    }

    U32 activeViewerFrameCount32() noexcept
    {
        return (tActiveRenderFramePacket != nullptr)
            ? static_cast<U32>(tActiveRenderFramePacket->camera.viewerFrame)
            : LLFrameTimer::getFrameCount();
    }

    U64 activeViewerFrameCount64() noexcept
    {
        return (tActiveRenderFramePacket != nullptr)
            ? tActiveRenderFramePacket->camera.viewerFrame
            : static_cast<U64>(LLFrameTimer::getFrameCount());
    }


    inline bool activeIsHeadlessClient() noexcept
    {
        return (tActiveRenderFramePacket != nullptr)
            ? tActiveRenderFramePacket->camera.headlessClient
            : gHeadlessClient;
    }


    inline bool activeIsFullscreenLogoutProgress(ID3D12Resource* swapChainBackBuffer) noexcept
    {
        if (swapChainBackBuffer == nullptr || activeIsSnapshot() || activeIsCubeSnapshot())
        {
            return false;
        }
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->camera.showProgress &&
                tActiveRenderFramePacket->camera.hasSavedFinalSnapshot;
        }
        return gViewerWindow && gViewerWindow->getShowProgress() &&
            LLAppViewer::instance() && LLAppViewer::instance()->hasSavedFinalSnapshot();
    }

    bool directNativeAsyncComputeEnabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12AsyncCompute;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_ASYNC_COMPUTE", true, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        if (gSavedSettings.controlExists("RenderD3D12AsyncCompute"))
        {
            return static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12AsyncCompute"));
        }
        return true;
    }

    bool alphaIndirectTrialEnabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12AlphaIndirect;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_ALPHA_INDIRECT", true, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        return gSavedSettings.controlExists("RenderD3D12AlphaIndirect")
            ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12AlphaIndirect"))
            : true;
    }

    inline bool isAlphaIndirectEnabled() noexcept
    {
        return alphaIndirectTrialEnabled();
    }

    bool hashedHairAlphaTrialEnabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12HashedHairAlpha;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_HASHED_HAIR_ALPHA", false, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        return gSavedSettings.controlExists("RenderD3D12HashedHairAlpha")
            ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12HashedHairAlpha"))
            : false;
    }

    bool wboitTrialEnabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12Wboit;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_WBOIT", false, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        return gSavedSettings.controlExists("RenderD3D12Wboit")
            ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12Wboit"))
            : false;
    }

    bool riggedAlphaWboitEnabled() noexcept
    {
        if (riggedAlphaOrderedTrialEnabled())
        {
            return false;
        }
        return readEnvBoolFlag("FIREDODO_D3D12_RIGGED_WBOIT", true);
    }

    bool exactRiggedOitEnabled() noexcept
    {
        if (riggedAlphaOrderedTrialEnabled())
        {
            return false;
        }
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12ExactRiggedOit;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_EXACT_RIGGED_OIT", true, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        return gSavedSettings.controlExists("RenderD3D12ExactRiggedOit")
            ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12ExactRiggedOit"))
            : true;
    }

    bool persistentGpuSceneEnabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12PersistentGpuScene;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_PERSISTENT_GPU_SCENE", true, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        return gSavedSettings.controlExists("RenderD3D12PersistentGpuScene")
            ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12PersistentGpuScene"))
            : true;
    }

    bool enhancedBarriersEnabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12EnhancedBarriers;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_ENHANCED_BARRIERS", true, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        return gSavedSettings.controlExists("RenderD3D12EnhancedBarriers")
            ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12EnhancedBarriers"))
            : true;
    }

    bool transientAliasingEnabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12TransientAliasing;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_TRANSIENT_ALIASING", true, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        return gSavedSettings.controlExists("RenderD3D12TransientAliasing")
            ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12TransientAliasing"))
            : true;
    }

    bool gpuBc7Enabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12GpuBc7;
        }
        bool explicitEnv = false;
        const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_GPU_BC7", true, &explicitEnv);
        if (explicitEnv)
        {
            return envVal;
        }
        return sGpuBc7EnabledAtomic.load(std::memory_order_relaxed);
    }

    bool gpuMipFeedbackEnabled() noexcept
    {
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderD3D12GpuMipFeedback;
        }
        struct GpuMipFeedbackEnvOverride
        {
            bool explicitEnv = false;
            bool envVal = true;
        };
        static const GpuMipFeedbackEnvOverride kEnvOverride = []() noexcept {
            GpuMipFeedbackEnvOverride r{};
            r.envVal = readEnvBoolFlag("FIREDODO_D3D12_GPU_MIP_FEEDBACK", true, &r.explicitEnv);
            return r;
        }();
        if (kEnvOverride.explicitEnv)
        {
            return kEnvOverride.envVal;
        }
        return sGpuMipFeedbackEnabledAtomic.load(std::memory_order_relaxed);
    }

    bool queryAdapterEnhancedBarriersSupported(ID3D12Device* dev) noexcept
    {
        if (!dev)
        {
            return false;
        }
        auto& ng = nextGenState();
        if (ng.enhancedBarriersChecked && ng.enhancedBarriersCheckedDevice == dev)
        {
            return ng.enhancedBarriersSupported;
        }
        ng.enhancedBarriersChecked = true;
        ng.enhancedBarriersCheckedDevice = dev;
        ng.enhancedBarriersSupported = firedodo_d3d12_render_graph::queryEnhancedBarriersSupported(dev);
        return ng.enhancedBarriersSupported;
    }

    bool isEnhancedBarriersActiveForDevice(ID3D12Device* dev) noexcept
    {
        return enhancedBarriersEnabled() && queryAdapterEnhancedBarriersSupported(dev);
    }


    bool staticCsmIndirectEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_STATIC_CSM_INDIRECT");
            return !(value && (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0));
        }();
        return enabled;
    }

    bool staticCsmIndirectProfilingEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_CSM_INDIRECT");
            return value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    U16 floatToFp16Bits(float val) noexcept
    {
        if (!(val > 0.0f))
        {
            return 0u;
        }
        if (val >= 65504.0f)
        {
            return 0x7BFFu;
        }
        U32 fbits = 0u;
        std::memcpy(&fbits, &val, sizeof(fbits));
        const S32 exp32 = static_cast<S32>((fbits >> 23u) & 0xFFu) - 127 + 15;
        U32 mant = fbits & 0x007FFFFFu;
        if (exp32 <= 0)
        {
            if (exp32 < -10)
            {
                return 0u;
            }
            mant |= 0x00800000u;
            const U32 shift = static_cast<U32>(14 - exp32);
            const U32 halfMant = (mant + (1u << (shift - 1u))) >> shift;
            return static_cast<U16>(std::min<U32>(halfMant, 0x03FFu));
        }
        if (exp32 >= 31)
        {
            return 0x7BFFu;
        }
        const U32 rounded = mant + 0x00001000u;
        if ((rounded & 0x00800000u) != 0u)
        {
            const S32 nextExp = exp32 + 1;
            return (nextExp >= 31)
                ? static_cast<U16>(0x7BFFu)
                : static_cast<U16>(static_cast<U32>(nextExp) << 10u);
        }
        return static_cast<U16>((static_cast<U32>(exp32) << 10u) | (rounded >> 13u));
    }

    bool worldBc5NormalEnabled() noexcept
    {
        static const bool enabled = []() noexcept {
            const char* value = std::getenv("FIREDODO_D3D12_BC5_NORMAL");
            return !(value && (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0));
        }();
        return enabled;
    }

    bool worldBc5TrialRawOnly() noexcept
    {
        static const bool rawOnly = []() noexcept {
            const char* value = std::getenv("FIREDODO_D3D12_BC5_NORMAL");
            return value != nullptr && std::strcmp(value, "scene64-raw") == 0;
        }();
        return rawOnly;
    }

    U32 worldBc5TrialSceneLimit() noexcept
    {
        static const U32 limit = []() noexcept -> U32 {
            const char* value = std::getenv("FIREDODO_D3D12_BC5_NORMAL");
            if (!value || !*value || std::strcmp(value, "1") == 0 ||
                std::strcmp(value, "on") == 0 || std::strcmp(value, "all") == 0)
            {
                return 0xFFFFFFFFu;
            }
            if (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0) return 0u;
            if (std::strcmp(value, "scene") == 0) return firedodo_d3d12_bc5::kSceneLimit;
            if (std::strcmp(value, "scene32") == 0) return firedodo_d3d12_bc5::kScene32Limit;
            if (std::strcmp(value, "scene64") == 0 || std::strcmp(value, "scene64-raw") == 0)
                return firedodo_d3d12_bc5::kScene64Limit;
            if (std::strcmp(value, "scene256") == 0 || std::strcmp(value, "scene256-early") == 0)
                return firedodo_d3d12_bc5::kScene256Limit;
            return 0u;
        }();
        return limit;
    }

    void clearWorldTexRoles() noexcept
    {
        std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
        sWorldTexRoles.clear();
        sWorldTexLegacyEmissiveDiffuseKeys.clear();
        sWorldTexBc7MaterialKeys.clear();
        sWorldTexBc7MaterialKeyCount.store(0u, std::memory_order_release);
        sWorldTexLinearDataKeys.clear();
        sWorldTexLinearDataKeyCount.store(0u, std::memory_order_release);
        sWorldTexNormalRoleCount.store(0u, std::memory_order_release);
        sNextWorldTexRoleSlotId = 0u;
        sWorldTexRolesMutationEpoch.fetch_add(1u, std::memory_order_release);
        invalidateAllWorldTexResidencySnap();
        bumpWorldTexResidencyMutationEpoch();
    }

    bool worldTexRequiresLegacyEmissiveRgb(U64 key) noexcept
    {
        std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
        return sWorldTexLegacyEmissiveDiffuseKeys.contains(key);
    }

    bool worldTexWantsBc7MaterialQuality(U64 key) noexcept
    {
        if (key == 0u || sWorldTexBc7MaterialKeyCount.load(std::memory_order_acquire) == 0u)
        {
            return false;
        }
        std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
        return sWorldTexBc7MaterialKeys.contains(key);
    }

    void noteWorldTexBc7MaterialQuality(U64 key) noexcept
    {
        if (key == 0u) return;
        try
        {
            std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
            if (sWorldTexBc7MaterialKeys.insert(key).second)
            {
                sWorldTexBc7MaterialKeyCount.store(
                    static_cast<U32>(sWorldTexBc7MaterialKeys.size()),
                    std::memory_order_release);
            }
        }
        catch (...)
        {
        }
    }

    bool worldTexIsLinearData(U64 key) noexcept
    {
        if (key == 0u || sWorldTexLinearDataKeyCount.load(std::memory_order_acquire) == 0u)
        {
            return false;
        }
        std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
        return sWorldTexLinearDataKeys.contains(key);
    }

    void noteWorldTexLinearData(U64 key) noexcept
    {
        if (key == 0u) return;
        try
        {
            std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
            if (sWorldTexLinearDataKeys.insert(key).second)
            {
                sWorldTexLinearDataKeyCount.store(
                    static_cast<U32>(sWorldTexLinearDataKeys.size()),
                    std::memory_order_release);
            }
        }
        catch (...)
        {
        }
    }

    WorldTexRole worldTexRoleOf(U64 key) noexcept
    {
        if (key == 0u) return WorldTexRole::Unknown;
        std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
        const auto it = sWorldTexRoles.find(key);
        return (it != sWorldTexRoles.end()) ? it->second.role : WorldTexRole::Unknown;
    }

    U32 worldTexRoleSlotOf(U64 key) noexcept
    {
        if (key == 0u) return 0xFFFFFFFFu;
        std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
        const auto it = sWorldTexRoles.find(key);
        return (it != sWorldTexRoles.end()) ? it->second.slotId : 0xFFFFFFFFu;
    }

    U32 worldTexTrackedRoleCount() noexcept
    {
        std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
        return static_cast<U32>(sWorldTexRoles.size());
    }

    bool worldBc5TrialWantsNormal(U64 key) noexcept
    {
        return key != 0u &&
               sWorldTexNormalRoleCount.load(std::memory_order_acquire) != 0u &&
               worldTexRoleOf(key) == WorldTexRole::NormalOnly &&
               worldBc5NormalEnabled();
    }

    U32 enrollWorldTexRole(U64 key, bool normalOnly, U32 limit, bool* outInserted) noexcept
    {
        if (outInserted) *outInserted = false;
        if (key == 0u || limit == 0u || !worldBc5NormalEnabled()) return 0xFFFFFFFFu;
        try
        {
            std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
            const auto it = sWorldTexRoles.find(key);
            if (it != sWorldTexRoles.end())
            {
                return it->second.slotId;
            }
            if (sWorldTexRoles.size() >= static_cast<std::size_t>(limit))
            {
                return 0xFFFFFFFFu;
            }
            const U32 assignedSlot = normalOnly ? ((sNextWorldTexRoleSlotId++) & 16383u) : 0xFFFFFFFFu;
            sWorldTexRoles.emplace(
                key,
                WorldTexRoleEntry{normalOnly ? WorldTexRole::NormalOnly : WorldTexRole::FullChannelsRequired, assignedSlot});
            if (normalOnly)
            {
                sWorldTexNormalRoleCount.fetch_add(1u, std::memory_order_release);
            }
            sWorldTexRolesMutationEpoch.fetch_add(1u, std::memory_order_release);
            bumpWorldTexResidencyMutationEpoch();
            if (outInserted) *outInserted = true;
            return assignedSlot;
        }
        catch (...)
        {
            return 0xFFFFFFFFu;
        }
    }

    bool markWorldTexFullChannelsRole(U64 key) noexcept
    {
        if (key == 0u) return false;
        try
        {
            std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
            const auto it = sWorldTexRoles.find(key);
            if (it != sWorldTexRoles.end())
            {
                if (it->second.role == WorldTexRole::FullChannelsRequired)
                {
                    return false;
                }
                const bool wasNormal = (it->second.role == WorldTexRole::NormalOnly);
                it->second.role = WorldTexRole::FullChannelsRequired;
                if (wasNormal)
                {
                    sWorldTexNormalRoleCount.fetch_sub(1u, std::memory_order_release);
                }
                sWorldTexRolesMutationEpoch.fetch_add(1u, std::memory_order_release);
                invalidateAllWorldTexResidencySnap();
                bumpWorldTexResidencyMutationEpoch();
                return wasNormal;
            }
            sWorldTexRoles.emplace(key, WorldTexRoleEntry{WorldTexRole::FullChannelsRequired, 0xFFFFFFFFu});
            sWorldTexRolesMutationEpoch.fetch_add(1u, std::memory_order_release);
            invalidateAllWorldTexResidencySnap();
            bumpWorldTexResidencyMutationEpoch();
            return false;
        }
        catch (...)
        {
            return false;
        }
    }

    void requireWorldBc5TrialColorLocked(FiredodoD3D12NativeCutoverState& st, U64 key) noexcept
    {
        if (key == 0u) return;
        const bool downgradedFromNormal = markWorldTexFullChannelsRole(key);

        const auto it = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(key));
        if (it != st.directPresentWorldTexKeyToSlotIdx.end())
        {
            const U32 wi = it->second;
            if (wi < kDirectNativeWorldTexSlotCount && st.directPresentWorldTexKey[wi] == key &&
                st.directPresentWorldTexDirty[wi] && st.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM)
            {
                // Keep the requested extent for same-slot recovery. The ready
                // resource and descriptor, if any, still describe the old upload.
                auto& bytes = st.directPresentWorldTexCpuStaging[wi];
                sWorldBc5CanceledStagingBytes += bytes.size();
                std::vector<std::uint8_t>().swap(bytes);
                clearWorldTexSlotDirtyLocked(st, wi);
            }
        }
        if (downgradedFromNormal)
        {
            ++sWorldBc5FullChannelsRequired;
            LL_INFOS("Firedodo") << "D3D12WorldBc5Trial stage=fullChannelsRequired key=" << key << LL_ENDL;
        }
    }


    WorldTextureTrace& worldTextureTrace() noexcept
    {
        static WorldTextureTrace trace;
        return trace;
    }

    void traceWorldTextureGpu(U64 key, const char* stage, S32 extent, S32 detail,
        bool retainValueChanges) noexcept
    {
        auto& trace = worldTextureTrace();
        if (!trace.matchesKey(key)) return;
        std::lock_guard<std::mutex> lock(trace.mutex);
        if (trace.matchesKey(key)) trace.note(stage, key, extent, detail, retainValueChanges);
    }

    void flushWorldTextureTrace() noexcept
    {
        auto& trace = worldTextureTrace();
        if (trace.digest.load(std::memory_order_relaxed) == 0u) return;
        LLUUID id;
        U32 serial = 0u;
        std::array<WorldTextureTraceEvent, 256> events;
        std::size_t count = 0u;
        bool capacityReached = false;
        bool expired = false;
        bool truncated = false;
        {
            std::lock_guard<std::mutex> lock(trace.mutex);
            id = trace.id;
            serial = trace.serial;
            count = trace.count - trace.logged;
            capacityReached = count != 0u && trace.count == trace.events.size();
            std::copy_n(trace.events.begin() + trace.logged, count, events.begin());
            trace.logged = trace.count;
            expired = trace.start != WorldTraceClock::time_point{} &&
                WorldTraceClock::now() - trace.start >= std::chrono::minutes(5);
            if (expired)
            {
                truncated = trace.truncated;
                trace.digest.store(0u, std::memory_order_relaxed);
                for (auto& key : trace.keys) key.store(0u, std::memory_order_relaxed);
            }
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& event = events[i];
            LL_INFOS("Firedodo") << "D3D12WorldTextureTrace session=" << serial
                << " asset=" << id << " ms=" << event.ms << " stage=" << event.stage
                << " key=" << event.key << " value=" << event.value << " detail=" << event.detail << LL_ENDL;
        }
        if (capacityReached)
            LL_INFOS("Firedodo") << "D3D12WorldTextureTrace session=" << serial
                << " asset=" << id << " stage=capacityReached" << LL_ENDL;
        if (expired)
            LL_INFOS("Firedodo") << "D3D12WorldTextureTrace session=" << serial
                << " asset=" << id << " stage=expired truncated=" << truncated << LL_ENDL;
    }
} // namespace firedodo_d3d12_cutover
using namespace firedodo_d3d12_cutover;

bool firedodoShouldTraceWorldTextureSelection() noexcept
{
    return worldTextureTrace().selectionMode;
}

bool firedodoD3D12WorldMipPressureEnabled() noexcept
{
    static const bool enabled = [] {
        const char* value = std::getenv("FIREDODO_D3D12_WORLD_MIP_PRESSURE");
        return !(value && std::strcmp(value, "0") == 0);
    }();
    return enabled;
}

bool firedodoHasWorldTextureTrace() noexcept
{
    return worldTextureTrace().digest.load(std::memory_order_relaxed) != 0u;
}

void firedodoTraceWorldTextureSelection(const LLUUID& id, U64 key, U32 localId, S32 faceIndex) noexcept
{
    auto& trace = worldTextureTrace();
    if (!trace.selectionMode || id.isNull() || key == 0u) return;
    std::lock_guard<std::mutex> lock(trace.mutex);
    // Keep following the asset after deselection. A different face's asset
    // starts a new timeline.
    if (trace.id != id) trace.arm(id);
    if (trace.digest.load(std::memory_order_relaxed) != 0u && trace.registerKey(key))
        trace.note("selectedFace", key, localId, faceIndex);
}

void firedodoTraceWorldTextureDemand(const LLUUID& id, U64 key, U32 slot) noexcept
{
    auto& trace = worldTextureTrace();
    if (!trace.matchesId(id)) return;
    std::lock_guard<std::mutex> lock(trace.mutex);
    if (!trace.matchesId(id) || trace.id != id || !trace.registerKey(key)) return;
    if (slot == UINT32_MAX)
        trace.note("sceneDemand", key, 0, 0);
    else if (firedodo_d3d12_cutover::firedodoIsWorldTexSrvSlot(slot))
        trace.note("sceneSlotCandidate", key, static_cast<S32>(slot), 0);
    else
        trace.note("sceneFallback", key, static_cast<S32>(slot), 0);
}

void firedodoTraceWorldTextureFetch(const LLUUID& id, const char* stage, S32 discard, S32 detail, U64 key) noexcept
{
    auto& trace = worldTextureTrace();
    if (!trace.matchesId(id)) return;
    std::lock_guard<std::mutex> lock(trace.mutex);
    if (trace.matchesId(id) && trace.id == id && (key == 0u || trace.registerKey(key)))
        trace.note(stage, key, discard, detail);
}

namespace
{
}

namespace firedodo_d3d12_cutover
{
    thread_local FiredodoLocalProbePublicationProof* sLocalProbePublicationProof = nullptr;
}

FiredodoLocalProbePublicationProof* firedodoExchangeLocalProbePublicationProofForTest(
    FiredodoLocalProbePublicationProof* proof) noexcept
{
    using firedodo_d3d12_cutover::sLocalProbePublicationProof; auto* previous = sLocalProbePublicationProof;
    sLocalProbePublicationProof = proof;
    return previous;
}

namespace firedodo_d3d12_cutover
{
    extern void firedodoPublishDirectPresentTargetDimsAtomic(U32 width, U32 height) noexcept;

    static bool nativeCpuPeaksEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_CPU_PEAKS");
            return value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    struct NativeCpuPeakSample
    {
        U64 submitFrame = 0u;
        U32 viewerFrame = 0u;
        bool freshHarvest = false;
        D3D12FramePerfStats perf;
    };

    struct NativeCpuPeakWindow
    {
        U64 lastHarvestGeneration = 0u;
        U32 submitSamples = 0u;
        U32 harvestSamples = 0u;
        std::optional<NativeCpuPeakSample> harvest;
        std::optional<NativeCpuPeakSample> record;
    };

    // Used only under the cutover mutex and only while the opt-in is enabled.
    static NativeCpuPeakWindow& nativeCpuPeakWindowLocked() noexcept
    {
        static NativeCpuPeakWindow window;
        return window;
    }

    void clearNativeCpuPeakWindowLocked() noexcept
    {
        if (nativeCpuPeaksEnabled()) nativeCpuPeakWindowLocked() = {};
    }

    static void recordNativeCpuPeaksLocked(const FiredodoD3D12NativeCutoverState& st,
        bool swapChainFrame, bool report) noexcept
    {
        if (!nativeCpuPeaksEnabled()) return;
        auto& window = nativeCpuPeakWindowLocked();
        if (!st.directPresentWorldStarted || activeIsDisconnected())
        {
            window = {};
            return;
        }

        const U32 viewerFrame = activeViewerFrameCount32();
        const bool freshHarvest = st.gbufferPassesRecorded != 0u &&
            st.gbufferPassesRecorded != window.lastHarvestGeneration && st.frameIndex == viewerFrame;
        // An offscreen/snapshot submission can use a scene packet, but it is not a world sample.
        // A retry of the same packet also must not count its harvest twice.
        window.lastHarvestGeneration = st.gbufferPassesRecorded;
        if (!swapChainFrame || activeIsSnapshot() || activeIsCubeSnapshot()) return;

        const auto& perf = st.lastFramePerfStats;
        ++window.submitSamples;
        if (freshHarvest)
        {
            ++window.harvestSamples;
            if (!window.harvest || perf.cpuSceneHarvestMs > window.harvest->perf.cpuSceneHarvestMs)
                window.harvest = NativeCpuPeakSample{st.directPresentFrameSerial, viewerFrame, true, perf};
        }
        if (!window.record || perf.cpuCommandRecordMs > window.record->perf.cpuCommandRecordMs)
            window.record = NativeCpuPeakSample{st.directPresentFrameSerial, viewerFrame, freshHarvest, perf};
        if (!report) return;

        const auto& record = *window.record;
        const auto* harvest = window.harvest ? &*window.harvest : nullptr;
        // Upload and fence-wait values are subspans of command recording; these fields are not additive.
        LL_INFOS("Firedodo") << "[D3D12NativeCpuPeaks] frame=" << st.directPresentFrameSerial
            << " submitSamples=" << window.submitSamples << " harvestSamples=" << window.harvestSamples
            << " harvestPeakFrame=" << (harvest ? harvest->submitFrame : 0u)
            << " harvestPeakViewerFrame=" << (harvest ? harvest->viewerFrame : 0u)
            << " harvestPeakMs=" << (harvest ? harvest->perf.cpuSceneHarvestMs : 0.0)
            << " harvestPeakStep2aMs=" << (harvest ? harvest->perf.cpuStep2aMs : 0.0)
            << " harvestPeakStep2bMs=" << (harvest ? harvest->perf.cpuStep2bMs : 0.0)
            << " harvestPeakStep2cMs=" << (harvest ? harvest->perf.cpuStep2cMs : 0.0)
            << " harvestPeakRecordMs=" << (harvest ? harvest->perf.cpuCommandRecordMs : 0.0)
            << " harvestPeakDrawsIdx=" << (harvest ? harvest->perf.drawIndexedCount : 0u)
            << " recordPeakFrame=" << record.submitFrame << " recordPeakViewerFrame=" << record.viewerFrame
            << " recordPeakMs=" << record.perf.cpuCommandRecordMs
            << " recordPeakVbUploadMs=" << record.perf.cpuVertexUploadMs
            << " recordPeakTexUploadMs=" << record.perf.cpuTexUploadRecordMs
            << " recordPeakFenceWaitMs=" << record.perf.cpuFenceWaitMs
            << " recordPeakHasFreshHarvest=" << record.freshHarvest
            << " recordPeakHarvestMs=" << (record.freshHarvest ? record.perf.cpuSceneHarvestMs : 0.0)
            << " recordPeakDrawsIdx=" << record.perf.drawIndexedCount
            << " recordPeakTextureBytes=" << record.perf.textureBytesUploaded
            << " recordPeakPureMs=" << record.perf.cpuRecordPureMs
            << LL_ENDL;
        const U64 lastHarvestGeneration = window.lastHarvestGeneration;
        window = {};
        window.lastHarvestGeneration = lastHarvestGeneration;
    }

    bool alphaGroupOrderTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_ALPHA_GROUP_ORDER");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool parsePbrOpaqueMapOrderEnv(const char* value) noexcept
    {
        return !(value && std::strcmp(value, "0") == 0);
    }

    bool pbrOpaqueMapOrderEnabled() noexcept
    {
        static const bool enabled =
            parsePbrOpaqueMapOrderEnv(std::getenv("FIREDODO_D3D12_PBR_OPAQUE_MAP_ORDER"));
        return enabled;
    }

    bool pbrBrdfLutTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_PBR_BRDF_LUT");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool pbrCapturedIblTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_PBR_CAPTURED_IBL");
            return !(value && std::strcmp(value, "0") == 0) && pbrBrdfLutTrialEnabled();
        }();
        return enabled;
    }

    bool pbrAuthoredMaskTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_PBR_AUTHORED_MASK");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool pbrRoleUvTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_PBR_ROLE_UV");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool hdrWorldColorEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_HDR_WORLD_COLOR");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool pbrSdrColorTrialRequested() noexcept
    {
        static const bool requested = []() {
            const char* value = std::getenv("FIREDODO_D3D12_PBR_SDR_COLOR");
            return value && std::strcmp(value, "1") == 0;
        }();
        return requested;
    }

    static bool supportsDirectPresentSdrColor(ID3D12Device* device, DXGI_FORMAT swapFormat) noexcept
    {
        if (!device || swapFormat != DXGI_FORMAT_R8G8B8A8_UNORM) return false;
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support = {};
        support.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        constexpr auto required = D3D12_FORMAT_SUPPORT1_RENDER_TARGET | D3D12_FORMAT_SUPPORT1_BLENDABLE;
        return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) &&
            (support.Support1 & required) == required;
    }


    D3D12_CPU_DESCRIPTOR_HANDLE directPresentWorldRtv(
        ID3D12Device* device, ID3D12DescriptorHeap* heap, bool separateWorldRtv) noexcept
    {
        auto handle = heap->GetCPUDescriptorHandleForHeapStart();
        if (separateWorldRtv)
        {
            handle.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE directPresentUiLayerRtv(
        ID3D12Device* device, ID3D12DescriptorHeap* heap) noexcept
    {
        auto handle = heap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += 2u * static_cast<SIZE_T>(device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV));
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE directPresentCompositeRtv(
        ID3D12Device* device, ID3D12DescriptorHeap* heap) noexcept
    {
        auto handle = heap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += 3u * static_cast<SIZE_T>(device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV));
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE directPresentWorldHdrUpscaledRtv(
        ID3D12Device* device, ID3D12DescriptorHeap* heap) noexcept
    {
        auto handle = heap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += 5u * static_cast<SIZE_T>(device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV));
        return handle;
    }

    static void writeDirectPresentColorRtvs(
        ID3D12Device* device,
        ID3D12Resource* target,
        ID3D12Resource* worldHdrTarget,
        ID3D12Resource* worldHdrUpscaledTarget,
        ID3D12Resource* uiLayerTarget,
        ID3D12Resource* compositeTarget,
        DXGI_FORMAT effDisplayFmt,
        ID3D12DescriptorHeap* heap,
        bool sdrWorldColor,
        bool hdrWorldColor) noexcept
    {
        const auto displayRtv = heap->GetCPUDescriptorHandleForHeapStart();
        if (hdrWorldColor && worldHdrTarget)
        {
            D3D12_RENDER_TARGET_VIEW_DESC dispView = {};
            dispView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            dispView.Format = effDisplayFmt;
            device->CreateRenderTargetView(target, &dispView, displayRtv);

            D3D12_RENDER_TARGET_VIEW_DESC hdrView = {};
            hdrView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            hdrView.Format = worldHdrTarget->GetDesc().Format;
            device->CreateRenderTargetView(worldHdrTarget, &hdrView, directPresentWorldRtv(device, heap, true));
            if (worldHdrUpscaledTarget)
            {
                // R116: Upscaled HDR uses DXGI_FORMAT_R11G11B10_FLOAT — RTV format must match the resource format
                // exactly or CreateRenderTargetView triggers immediate DXGI_ERROR_INVALID_CALL (0x887A0001)!
                D3D12_RENDER_TARGET_VIEW_DESC upHdrView = {};
                upHdrView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                upHdrView.Format = worldHdrUpscaledTarget->GetDesc().Format;
                device->CreateRenderTargetView(
                    worldHdrUpscaledTarget, &upHdrView, directPresentWorldHdrUpscaledRtv(device, heap));
            }
        }
        else if (sdrWorldColor)
        {
            D3D12_RENDER_TARGET_VIEW_DESC view = {};
            view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            device->CreateRenderTargetView(target, &view, displayRtv);
            view.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            device->CreateRenderTargetView(target, &view, directPresentWorldRtv(device, heap, true));
        }
        else
        {
            D3D12_RENDER_TARGET_VIEW_DESC dispView = {};
            dispView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            dispView.Format = effDisplayFmt;
            device->CreateRenderTargetView(target, &dispView, displayRtv);
        }

        if (uiLayerTarget)
        {
            D3D12_RENDER_TARGET_VIEW_DESC uiView = {};
            uiView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            uiView.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            device->CreateRenderTargetView(uiLayerTarget, &uiView, directPresentUiLayerRtv(device, heap));
        }
        if (compositeTarget)
        {
            D3D12_RENDER_TARGET_VIEW_DESC compView = {};
            compView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            compView.Format = effDisplayFmt;
            device->CreateRenderTargetView(compositeTarget, &compView, directPresentCompositeRtv(device, heap));
        }
    }

    // Dynamic resolution: everything that has the size of the world gets another one between two pictures. The pictures
    // that are still on their way keep the old surfaces until they are done. False: nothing of it can be used.
    static bool switchWorldSizeLocked(
        FiredodoD3D12NativeCutoverState& st, U32 w, U32 h, U32 slot, float clearDepth, DXGI_FORMAT displayFormat) noexcept
    {
        ID3D12Device* const dev = st.directPresentDevice;
        beginWorldSizeSwitchLocked(w, h);
        const auto remake = [&](ID3D12Resource*& surface, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE& clear,
                                U64 bytesPerPoint) noexcept {
            constexpr D3D12_HEAP_PROPERTIES kDefaultHeap = {
                D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1u, 1u};
            D3D12_RESOURCE_DESC desc = surface->GetDesc();
            try
            {
                st.deferredReleaseQueue.push_back(
                    {surface, st.directPresentFenceValue + 1u, desc.Width * desc.Height * bytesPerPoint});
            }
            catch (...) { surface->Release(); }
            surface = nullptr;
            desc.Width = w;
            desc.Height = h;
            if (FAILED(firedodo_d3d12_kept_surfaces::createWorldSurface(
                    dev, &kDefaultHeap, D3D12_HEAP_FLAG_NONE, &desc, state, &clear, &surface)) || !surface) return false;
            setD3D12PageableResidencyPriorityMaximum(dev, surface);
            return true;
        };
        D3D12_CLEAR_VALUE colorClear = {};
        colorClear.Format = st.directPresentWorldHdrD3D12->GetDesc().Format;
        std::copy_n(kDirectPresentHdrWorldClear, 4u, colorClear.Color);
        D3D12_CLEAR_VALUE depthClear = {};
        depthClear.Format = DXGI_FORMAT_D32_FLOAT;
        depthClear.DepthStencil.Depth = clearDepth;
        if (!remake(st.directPresentWorldHdrD3D12, D3D12_RESOURCE_STATE_RENDER_TARGET, colorClear, 8u) ||
            !remake(st.directPresentDepthD3D12, D3D12_RESOURCE_STATE_DEPTH_WRITE, depthClear, 4u)) return false;
        (void)st.directPresentWorldHdrD3D12->SetName(L"Firedodo_WorldHdrRT");
        (void)st.directPresentDepthD3D12->SetName(L"Firedodo_MainDepthDSV");

        writeDirectPresentColorRtvs(
            dev, st.directPresentTargetD3D12, st.directPresentWorldHdrD3D12, st.directPresentWorldHdrUpscaledD3D12,
            st.directPresentUiLayerD3D12, st.directPresentCompositeD3D12, displayFormat, st.directPresentRtvHeap, false, true);
        for (const U32 index : {0u, 6u}) // the second one only reads
        {
            D3D12_DEPTH_STENCIL_VIEW_DESC dsv = {};
            dsv.Format = DXGI_FORMAT_D32_FLOAT;
            dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dsv.Flags = index == 6u ? D3D12_DSV_FLAG_READ_ONLY_DEPTH : D3D12_DSV_FLAG_NONE;
            auto handle = st.directPresentDsvHeap->GetCPUDescriptorHandleForHeapStart();
            handle.ptr += static_cast<SIZE_T>(index) * st.directPresentDsvDescriptorSize;
            dev->CreateDepthStencilView(st.directPresentDepthD3D12, &dsv, handle);
        }
        if (st.directPresentSrvMasterHeap && st.directPresentSrvDescriptorSize > 0u)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
            srv.Format = DXGI_FORMAT_R32_FLOAT;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1u;
            auto handle = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            handle.ptr += static_cast<SIZE_T>(kDirectNativeSceneDepthSrvSlot) * st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(st.directPresentDepthD3D12, &srv, handle);
            markMasterSrvDescriptorDirtyLocked(kDirectNativeSceneDepthSrvSlot);
        }
        st.directPresentWorldRenderWidth = w;
        st.directPresentWorldRenderHeight = h;
        return finishWorldSizeSwitchLocked(st, w, h, slot);
    }

    bool pbrEmissiveRgbTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_PBR_EMISSIVE_RGB");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool nativeMainReverseZTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_NATIVE_MAIN_REVERSE_Z");
            return value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    // Protected by the cutover state mutex. The frame slots also own the GPU staging.
    std::optional<PendingDebugTextAtlas> sPendingDebugTextAtlas;
    std::array<DebugTextAtlasFrame, 3> sDebugTextAtlasFrames;
    firedodo_d3d12_debug_text::AtlasSamplePipeline sDebugTextAtlasSamplePipeline;

    // Preserve exact root-signature descriptor table offsets (+5/+6/+7) for signed DXIL PSO cache compatibility.
    firedodo_d3d12_brdf_lut::Lut sPbrBrdfLut;


    // Owned by the cutover state mutex. Pending identities do not survive a context reset.
    WorldBudgetEvictionHistory sWorldBudgetEvictionHistory;

    U32 sWorldBudgetSweepNextSlot = kDirectNativeWorldTexSlotCount;
    U64 sWorldBudgetSweepLastSerial = UINT64_MAX;
    U64 sWorldBudgetSweepPeakRetiredBytes = 0u;

    bool worldBudgetSweepPaced() noexcept
    {
        static const bool paced = [] {
            const char* value = std::getenv("FIREDODO_D3D12_BUDGET_SWEEP_PACED");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return paced;
    }

    U32 sD3D12MultiCoreWorkerCount = 0u;
    std::atomic<U64> sD3D12MultiCoreParallelJobsTotal{0u};
    U32 sD3D12MultiCoreMemoHitsLastFrame = 0u;
    U32 sD3D12GpuTransformsLastFrame = 0u;
    U32 sD3D12GpuSkinningDrawsLastFrame = 0u;
    std::unordered_map<U64, CachedLocalGeometryMemo> sLiveGeometryMemoByKey;

    FiredodoD3D12MultiCorePool& FiredodoD3D12MultiCorePool::instance() noexcept
    {
        static FiredodoD3D12MultiCorePool* const sPool = new FiredodoD3D12MultiCorePool();
        return *sPool;
    }

    namespace
    {
        static std::mutex sWarmUpShaderMutex;
        static std::size_t sWarmUpShaderNextSpec{0u};
        static std::uint32_t sWarmUpShaderNextStage{0u}; // 0=VS, 1=PS, 2=CS
        static std::uint32_t sWarmUpShaderCompiledTotal{0u};
        static std::size_t sWarmUpDiskCacheBefore{0u};
        static bool sWarmUpCacheBeforeCaptured{false};
        static bool sWarmUpShaderLoggedDone{false};
    }

    // Compiles up to maxEntryPoints DXIL/SM50 shader entrypoints from kWarmUpShaderSpecs.
    // Pure HLSL/DXIL compilation only — ZERO NGX, ZERO CUDA!
    U32 warmUpShaderLibraryStepInternal(
        FiredodoD3D12ShaderCompiler& compiler,
        U32 maxEntryPoints)
    {
        if (maxEntryPoints == 0u) return 0u;
        std::lock_guard<std::mutex> wlock(sWarmUpShaderMutex);
        if (sWarmUpShaderNextSpec >= kWarmUpShaderSpecCount)
        {
            return 0u;
        }

        const std::string cacheFilePath = ensureDiskPsoCacheLoadedOnce();
        if (!sWarmUpCacheBeforeCaptured)
        {
            sWarmUpDiskCacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            sWarmUpCacheBeforeCaptured = true;
        }

        const char* vsTarget = compiler.isDxcAvailable() ? "vs_6_6" : "vs_5_0";
        const char* psTarget = compiler.isDxcAvailable() ? "ps_6_6" : "ps_5_0";
        const char* csTarget = compiler.isDxcAvailable() ? "cs_6_6" : "cs_5_0";

        U32 stepBudgetUsed = 0u;
        while (sWarmUpShaderNextSpec < kWarmUpShaderSpecCount && stepBudgetUsed < maxEntryPoints)
        {
            const auto& spec = kWarmUpShaderSpecs[sWarmUpShaderNextSpec];
            std::string fullPath;
#ifdef LL_INFOS
            if (gDirUtilp)
            {
                fullPath = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "shaders_hlsl", spec.relPath);
            }
#endif
            if (fullPath.empty())
            {
                fullPath = std::string("app_settings/shaders_hlsl/") + spec.relPath;
            }

            std::ifstream ifs(fullPath, std::ios::binary);
            if (!ifs.is_open())
            {
                ++sWarmUpShaderNextSpec;
                sWarmUpShaderNextStage = 0u;
                continue;
            }
            std::string src((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            if (src.empty())
            {
                ++sWarmUpShaderNextSpec;
                sWarmUpShaderNextStage = 0u;
                continue;
            }

            std::vector<std::uint8_t> bytecode;
            while (sWarmUpShaderNextStage < 3u && stepBudgetUsed < maxEntryPoints)
            {
                const std::uint32_t stage = sWarmUpShaderNextStage++;
                if (stage == 0u && spec.vsEntry)
                {
                    ++stepBudgetUsed;
                    if (compiler.compileOrGetCached(spec.relPath, spec.vsEntry, vsTarget, src, 0ull, bytecode))
                    {
                        ++sWarmUpShaderCompiledTotal;
                    }
                }
                else if (stage == 1u && spec.psEntry)
                {
                    ++stepBudgetUsed;
                    if (compiler.compileOrGetCached(spec.relPath, spec.psEntry, psTarget, src, 0ull, bytecode))
                    {
                        ++sWarmUpShaderCompiledTotal;
                    }
                }
                else if (stage == 2u && spec.csEntry)
                {
                    ++stepBudgetUsed;
                    if (compiler.compileOrGetCached(spec.relPath, spec.csEntry, csTarget, src, 0ull, bytecode))
                    {
                        ++sWarmUpShaderCompiledTotal;
                    }
                }
            }
            if (sWarmUpShaderNextStage >= 3u)
            {
                ++sWarmUpShaderNextSpec;
                sWarmUpShaderNextStage = 0u;
            }
        }

        if (sWarmUpShaderNextSpec >= kWarmUpShaderSpecCount && !sWarmUpShaderLoggedDone)
        {
            sWarmUpShaderLoggedDone = true;
            if (sWarmUpShaderCompiledTotal > 0u)
            {
                saveDiskPsoCacheIfGrown(cacheFilePath, sWarmUpDiskCacheBefore);
#ifdef LL_INFOS
                LL_INFOS("Firedodo") << "FiredodoD3D12ShaderCompiler warmed up " << sWarmUpShaderCompiledTotal
                                     << " HLSL entrypoints (dxcAvailable=" << (compiler.isDxcAvailable() ? 1 : 0)
                                     << ", diskCacheEntries=" << FiredodoD3D12DiskPsoCache::instance().entryCount()
                                     << ", cacheHits=" << FiredodoD3D12DiskPsoCache::instance().hits()
                                     << ")" << LL_ENDL;
#endif
            }
        }
        return stepBudgetUsed;
    }

    void FiredodoD3D12ShaderCompiler::warmUpShaderLibraryOnce()
    {
        bool expected = false;
        if (!mWarmedUp.compare_exchange_strong(expected, true))
        {
            return;
        }
        (void)warmUpShaderLibraryStepInternal(*this, 1024u);
    }

    static std::atomic<bool> sNativeCutoverStateDestroyed{false};

    bool isNativeCutoverStateDestroyed() noexcept
    {
        return sNativeCutoverStateDestroyed.load(std::memory_order_acquire);
    }

    FiredodoD3D12NativeCutoverState& nativeCutoverState() noexcept
    {
        static FiredodoD3D12NativeCutoverState sState;
        struct DestroyGuard
        {
            ~DestroyGuard() noexcept
            {
                sNativeCutoverStateDestroyed.store(true, std::memory_order_release);
            }
        };
        static DestroyGuard sGuard;
        return sState;
    }



    U32 publishDirectNativePbrRoleUvLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        const std::vector<PbrRoleUvPair>* overridePairs = nullptr) noexcept
    {
        const auto& pairs = overridePairs ? *overridePairs : st.scenePbrRoleUvPairs;
        U32 publishedPairs = 0u;
        if (!pairs.empty() && pairs.size() <= kMaxPbrRoleUvPairs)
        {
            const U32 bytes = static_cast<U32>(pairs.size() * sizeof(PbrRoleUvPair));
            if (ensureDirectNativeUploadBuffer(st.directPresentDevice, bytes,
                    st.directPresentPbrRoleUvUpload[slot], st.directPresentPbrRoleUvUploadCapBytes[slot],
                    &st.directPresentPbrRoleUvMapped[slot]))
            {
                std::memcpy(st.directPresentPbrRoleUvMapped[slot], pairs.data(), bytes);
                publishedPairs = static_cast<U32>(pairs.size());
            }
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srv.Buffer.NumElements = publishedPairs ? publishedPairs * 2u : 2u;
        srv.Buffer.StructureByteStride = sizeof(PbrRoleUvTransform);
        auto descriptor = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
        descriptor.ptr += static_cast<SIZE_T>(kPbrRoleUvSrvSlot) * st.directPresentSrvDescriptorSize;
        st.directPresentDevice->CreateShaderResourceView(
            publishedPairs ? st.directPresentPbrRoleUvUpload[slot] : nullptr, &srv, descriptor);
        markMasterSrvDescriptorDirtyLocked(kPbrRoleUvSrvSlot);
        return publishedPairs;
    }



    void appendProceduralBoxMeshForPickable(
        const D3D12PickableObjectRecord& obj,
        std::vector<D3D12NativeSceneVertex>& ioVerts,
        std::vector<U32>& ioIndices,
        std::vector<D3D12NativeMeshDrawItem>& ioDraws,
        const std::array<float, 16>* customWorldMatrixCamRel)
    {
        std::array<float, 16> modelMat{};
        if (customWorldMatrixCamRel != nullptr && std::fabs((*customWorldMatrixCamRel)[15]) >= 1e-5f)
        {
            modelMat = *customWorldMatrixCamRel;
        }
        else
        {
            const float r = std::max(0.25f, obj.radius);
            modelMat = {
                r,    0.0f, 0.0f, obj.centerCamRel[0],
                0.0f, r,    0.0f, obj.centerCamRel[1],
                0.0f, 0.0f, r,    obj.centerCamRel[2],
                0.0f, 0.0f, 0.0f, 1.0f};
        }

        const S32 baseVert = static_cast<S32>(ioVerts.size());
        const U32 firstIdx = static_cast<U32>(ioIndices.size());

        struct FaceDef
        {
            float n[3];
            float v[4][3];
        };
        static constexpr FaceDef kBoxFaces[6] = {
            {{ 0.0f, -1.0f,  0.0f}, {{-0.5f, -0.5f, -0.5f}, { 0.5f, -0.5f, -0.5f}, { 0.5f, -0.5f,  0.5f}, {-0.5f, -0.5f,  0.5f}}},
            {{ 0.0f,  1.0f,  0.0f}, {{ 0.5f,  0.5f, -0.5f}, {-0.5f,  0.5f, -0.5f}, {-0.5f,  0.5f,  0.5f}, { 0.5f,  0.5f,  0.5f}}},
            {{-1.0f,  0.0f,  0.0f}, {{-0.5f,  0.5f, -0.5f}, {-0.5f, -0.5f, -0.5f}, {-0.5f, -0.5f,  0.5f}, {-0.5f,  0.5f,  0.5f}}},
            {{ 1.0f,  0.0f,  0.0f}, {{ 0.5f, -0.5f, -0.5f}, { 0.5f,  0.5f, -0.5f}, { 0.5f,  0.5f,  0.5f}, { 0.5f, -0.5f,  0.5f}}},
            {{ 0.0f,  0.0f,  1.0f}, {{-0.5f, -0.5f,  0.5f}, { 0.5f, -0.5f,  0.5f}, { 0.5f,  0.5f,  0.5f}, {-0.5f,  0.5f,  0.5f}}},
            {{ 0.0f,  0.0f, -1.0f}, {{-0.5f,  0.5f, -0.5f}, { 0.5f,  0.5f, -0.5f}, { 0.5f, -0.5f, -0.5f}, {-0.5f, -0.5f, -0.5f}}},
        };
        static constexpr float kFaceUvs[4][2] = {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}};

        for (U32 fi = 0u; fi < 6u; ++fi)
        {
            const U32 fBase = fi * 4u;
            for (U32 vi = 0u; vi < 4u; ++vi)
            {
                D3D12NativeSceneVertex sv{};
                sv.position[0] = kBoxFaces[fi].v[vi][0];
                sv.position[1] = kBoxFaces[fi].v[vi][1];
                sv.position[2] = kBoxFaces[fi].v[vi][2];
                sv.normal[0] = kBoxFaces[fi].n[0];
                sv.normal[1] = kBoxFaces[fi].n[1];
                sv.normal[2] = kBoxFaces[fi].n[2];
                sv.uv[0] = kFaceUvs[vi][0];
                sv.uv[1] = kFaceUvs[vi][1];
                sv.color[0] = 255u;
                sv.color[1] = 255u;
                sv.color[2] = 255u;
                sv.color[3] = 255u;
                ioVerts.push_back(sv);
            }
            ioIndices.push_back(fBase + 0u);
            ioIndices.push_back(fBase + 1u);
            ioIndices.push_back(fBase + 2u);
            ioIndices.push_back(fBase + 0u);
            ioIndices.push_back(fBase + 2u);
            ioIndices.push_back(fBase + 3u);
        }

        D3D12NativeMeshDrawItem item{};
        item.drawId = obj.drawId;
        item.firstIndex = firstIdx;
        item.indexCount = 36u;
        item.baseVertex = baseVert;
        item.textureSlot = 2u;
        item.pipelineKind = 0u;
        item.worldMatrixCamRel = modelMat;
        item.baseColor = {0.74f, 0.72f, 0.68f, 1.0f};
        item.materialParams = {0.55f, 0.08f, 0.0f, 0.0f};
        ioDraws.push_back(item);
    }


    U64 sWorldLowerExtentResultsSkippedTotal = 0u;
    U64 sWorldTextureStaleOwnerResultsSkippedTotal = 0u;


    std::array<WorldTextureMipRestoreDemand, kWorldTextureMipCohortLimit> sWorldTextureMipRestores{};
    WorldTextureMipRestoreDemand* sActiveWorldTextureMipRestore = nullptr;
    U64 sWorldTextureMipRestoreSerial = 0u;
    // Only the active texture needs to enter the renderer lock from updateFetch.
    std::atomic<U64> sWorldTextureMipRestoreKey{0u};


    std::atomic<U64> sWorldTextureMipCohortCandidateKey{0u};
    WorldTextureMipCohortCandidate sWorldTextureMipCohortCandidate;
    std::array<U64, kDirectNativeWorldTexSlotCount> sWorldTextureMipCohortUploadFrame{};
    std::array<WorldTextureMipNominationCooldown, kWorldTextureMipCohortLimit * 2u> sWorldTextureMipCohortCooldowns{};
    std::size_t sWorldTextureMipCohortCooldownCursor = 0u;
    U64 sWorldTextureMipCohortLastNominationBytes = 0u;
    U32 sWorldTextureMipCohortNominated = 0u;
    U32 sWorldTextureMipCohortSourceConfirmed = 0u;
    U32 sWorldTextureMipCohortTrimmed = 0u;
    U32 sWorldTextureMipCohortRestored = 0u;
    std::array<U64, kWorldTextureMipCohortLimit> sWorldTextureMipCohortTrimmedKeys{};
    U64 sWorldTextureMipCohortFence = 0u;

    void clearWorldTextureMipCohortCandidateLocked() noexcept
    {
        sWorldTextureMipCohortCandidateKey.store(0u, std::memory_order_relaxed);
        sWorldTextureMipCohortCandidate = {};
    }

    void releaseActiveWorldTextureMipRestoreLocked() noexcept
    {
        sWorldTextureMipRestoreKey.store(0u, std::memory_order_relaxed);
        sActiveWorldTextureMipRestore = nullptr;
    }


    DirectNativePresentTlsState& directNativePresentTlsState() noexcept
    {
        static DirectNativePresentTlsState* const sState = new DirectNativePresentTlsState();
        return *sState;
    }

    bool DirectNativePresentRecorder::wasWorldTexUploadRecorded(U32 wi) noexcept
    {
        return wi < kDirectNativeWorldTexSlotCount &&
            (recordedWorldTexUploadMask[wi / 64u] & (U64{1} << (wi % 64u))) != 0u;
    }

    void DirectNativePresentRecorder::noteWorldTexUploadReferencedForAsyncSync(U32 wi) noexcept
    {
        if (wi >= kDirectNativeWorldTexSlotCount) return;
        const U64 bit = U64{1} << (wi % 64u);
        const U32 word = wi / 64u;
        if ((asyncCopyWorldTexUploadMask[word] & bit) != 0u)
        {
            asyncCopyBatchReferencedByFrame.store(true, std::memory_order_relaxed);
        }
        if ((gpuBcnWorldTexUploadMask[word] & bit) != 0u)
        {
            gpuBcnBatchReferencedByFrame.store(true, std::memory_order_relaxed);
        }
    }

    D3D12_GPU_DESCRIPTOR_HANDLE DirectNativePresentRecorder::srvGpuHandle(U32 descriptorSlot)
    {
        D3D12_GPU_DESCRIPTOR_HANDLE h = st.directPresentSrvHeap->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<UINT64>(srvFrameDescriptorBase +
            std::min<U32>(descriptorSlot, kDirectNativeSrvHeapDescriptors - 1u)) *
            st.directPresentSrvDescriptorSize;
        return h;
    }

    U64 DirectNativePresentRecorder::frameWorldTexKeySnapAt(U32 wi) noexcept
    {
        return (wi < kDirectNativeWorldTexSlotCount && sFrameWorldTexSnapStamp[wi] == curWorldTexSnapEpoch)
            ? sFrameWorldTexKeySnap[wi]
            : 0u;
    }

    std::uintptr_t DirectNativePresentRecorder::frameWorldTexResSnapAt(U32 wi) noexcept
    {
        return (wi < kDirectNativeWorldTexSlotCount && sFrameWorldTexSnapStamp[wi] == curWorldTexSnapEpoch)
            ? sFrameWorldTexResSnap[wi]
            : 0u;
    }

    bool DirectNativePresentRecorder::drawPacketMatchesWorldTextureSlot(U32 srvSlot) noexcept
    {
        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
        if (wi >= kDirectNativeWorldTexSlotCount) return false;
        WorldTexRegistryLockGuard regLock(st);
        const bool matches =
            activeTextureKeyPacket->matchesWorldSlotKey(srvSlot, st.directPresentWorldTexKey[wi]) &&
            (!st.hasWorldMediaSlots || !st.worldMediaSlots[wi] || worldMediaOwnsSlot(st, wi));
        if (!matches) ++perf.textureKeyRejectChecks;
        return matches;
    }

    bool ensureAndRenderDirectNativePresentTargetLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        ID3D12Resource* swapChainBackBuffer,
        bool allowOffscreenNativeUi,
        const FiredodoDxrPrePostDispatch* prePostDxr,
        bool* outPrePostDispatched) noexcept
    {
        DirectNativePresentRecorder recorder(
            st, width, height, swapChainBackBuffer, allowOffscreenNativeUi, prePostDxr, outPrePostDispatched);
        return recorder.record();
    }

    void DirectNativePresentRecorder::rollbackPendingWorldTexAllocs() noexcept
    {
        std::vector<ID3D12Resource*> rollbackNewTexToRelease;
        rollbackNewTexToRelease.reserve(pendingWorldTexAllocs.size());
        {
            WorldTexRegistryLockGuard regLock(st);
            for (std::size_t ri = pendingWorldTexAllocs.size(); ri > 0u; --ri)
            {
                const auto& rec = pendingWorldTexAllocs[ri - 1u];
                const U32 wi = rec.wi;
                if (rec.newTex)
                {
                    rollbackNewTexToRelease.push_back(rec.newTex);
                }
                const U64 oldPhys = rec.oldTex
                    ? ((rec.oldAllocBytes != 0u && rec.oldAllocBytes != UINT64_MAX)
                        ? rec.oldAllocBytes
                        : rec.oldRetireBytes)
                    : 0u;
                st.residentWorldTexGpuBytes =
                    ((st.residentWorldTexGpuBytes >= rec.newPhysBytes)
                        ? (st.residentWorldTexGpuBytes - rec.newPhysBytes)
                        : 0u) + oldPhys;
                if (!rec.oldTex && st.residentWorldTexGpuCount > 0u)
                {
                    --st.residentWorldTexGpuCount;
                }
                st.directPresentWorldTexD3D12[wi] = rec.oldTex;
                syncWorldTexGpuBc5BitLocked(
                    wi, rec.oldTex != nullptr && rec.oldTex->GetDesc().Format == DXGI_FORMAT_BC5_UNORM);
                st.directPresentWorldTexAllocationBytes[wi] = rec.oldAllocBytes;
                st.directPresentWorldTexGpuBytes[wi] = rec.oldLogicalGpuBytes;
                st.directPresentWorldTexSubmittedExtent[wi] = rec.oldSubmittedExtent;
                if (rec.oldWidth != 0u) st.directPresentWorldTexWidth[wi] = rec.oldWidth;
                if (rec.oldHeight != 0u) st.directPresentWorldTexHeight[wi] = rec.oldHeight;
                if (rec.oldMipCount != 0u) st.directPresentWorldTexMipCount[wi] = rec.oldMipCount;
                if (rec.oldSrcExtent != 0u)
                {
                    st.directPresentWorldTexSrcExtent[wi] = rec.oldSrcExtent;
                    st.directPresentWorldTexSrcExtentAtomic[wi].store(rec.oldSrcExtent, std::memory_order_release);
                }
                st.directPresentWorldTexResourceInSrvState[wi] = rec.oldInSrvState;
                recordWorldTexDirtyResidencySlot(wi);
                bumpWorldTexResidencyMutationEpoch();
                if (!st.directPresentWorldTexCpuStaging[wi].empty())
                {
                    markWorldTexSlotDirtyLocked(st, wi);
                }
                if (st.directPresentDevice && st.directPresentSrvMasterHeap)
                {
                    ID3D12Resource* srvRes = rec.oldTex ? rec.oldTex : st.directPresentDefaultTexD3D12[0];
                    if (srvRes)
                    {
                        const U32 srvSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                        const D3D12_RESOURCE_DESC rDesc = srvRes->GetDesc();
                        D3D12_SHADER_RESOURCE_VIEW_DESC rSrv = {};
                        rSrv.Format = rDesc.Format;
                        rSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                        rSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                        rSrv.Texture2D.MostDetailedMip = 0u;
                        rSrv.Texture2D.MipLevels = rDesc.MipLevels;
                        D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv =
                            st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                        cpuSrv.ptr += static_cast<SIZE_T>(srvSlot) *
                            st.directPresentSrvDescriptorSize;
                        st.directPresentDevice->CreateShaderResourceView(srvRes, &rSrv, cpuSrv);
                        markMasterSrvDescriptorDirtyLocked(srvSlot);
                    }
                }
            }
            refreshDirtyWorldTexBacklogAtomicsLocked(st);
        }
        for (ID3D12Resource* rTex : rollbackNewTexToRelease)
        {
            if (rTex) rTex->Release();
        }
        pendingWorldTexAllocs.clear();
    }

    ID3D12GraphicsCommandList* DirectNativePresentRecorder::acquireWorkerSceneCmdList(U32 workerIdx) noexcept
    {
        if (slot >= 3u || workerIdx >= FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists || !st.directPresentDevice)
        {
            return nullptr;
        }
        auto*& wAlloc = st.directPresentWorkerCmdAlloc[slot][workerIdx];
        auto*& wList = st.directPresentWorkerCmdList[slot][workerIdx];
        if (!wAlloc)
        {
            if (FAILED(st.directPresentDevice->CreateCommandAllocator(
                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                    __uuidof(ID3D12CommandAllocator),
                    reinterpret_cast<void**>(&wAlloc))) || !wAlloc)
            {
                return nullptr;
            }
        }
        if (!wList)
        {
            if (FAILED(st.directPresentDevice->CreateCommandList(
                    0u,
                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                    wAlloc,
                    nullptr,
                    __uuidof(ID3D12GraphicsCommandList),
                    reinterpret_cast<void**>(&wList))) || !wList)
            {
                return nullptr;
            }
        }
        else
        {
            if (FAILED(wAlloc->Reset()) || FAILED(wList->Reset(wAlloc, nullptr)))
            {
                return nullptr;
            }
        }
        if (unsubmittedOpenWorkerCountPtr && unsubmittedOpenWorkerListsPtr &&
            *unsubmittedOpenWorkerCountPtr < FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists)
        {
            unsubmittedOpenWorkerListsPtr[(*unsubmittedOpenWorkerCountPtr)++] = wList;
        }
        bindUnifiedDescriptorHeaps(wList, st.directPresentSrvHeap, nextGenState().bindlessSamplerHeap, &perf);
        if (sceneProbe.opened) sceneProbe.opened(sceneProbe.context, wList);
        return wList;
    }

    static void querySlowFrameDxgiMemoryMB(
        ID3D12Device* dev,
        double& outLocUsedMB,
        double& outLocBudMB,
        double& outNonLocUsedMB) noexcept
    {
        outLocUsedMB = 0.0;
        outLocBudMB = 0.0;
        outNonLocUsedMB = 0.0;
        if (!dev) return;
        static Microsoft::WRL::ComPtr<IDXGIAdapter3> sSlowDxgiAdapter3;
        static LUID sSlowDxgiLuid{};
        const LUID luid = dev->GetAdapterLuid();
        if (!sSlowDxgiAdapter3 || sSlowDxgiLuid.LowPart != luid.LowPart || sSlowDxgiLuid.HighPart != luid.HighPart)
        {
            sSlowDxgiAdapter3.Reset();
            Microsoft::WRL::ComPtr<IDXGIFactory4> dxgiFac;
            if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFac))) && dxgiFac)
            {
                Microsoft::WRL::ComPtr<IDXGIAdapter1> ad1;
                if (SUCCEEDED(dxgiFac->EnumAdapterByLuid(luid, IID_PPV_ARGS(&ad1))) && ad1)
                {
                    (void)ad1.As(&sSlowDxgiAdapter3);
                    if (sSlowDxgiAdapter3) sSlowDxgiLuid = luid;
                }
            }
        }
        if (!sSlowDxgiAdapter3) return;
        DXGI_QUERY_VIDEO_MEMORY_INFO locInfo{};
        DXGI_QUERY_VIDEO_MEMORY_INFO nonLocInfo{};
        constexpr double kInvMiB = 1.0 / (1024.0 * 1024.0);
        const auto round1 = [](double v) noexcept { return std::round(v * 10.0) / 10.0; };
        if (SUCCEEDED(sSlowDxgiAdapter3->QueryVideoMemoryInfo(0u, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &locInfo)))
        {
            outLocUsedMB = round1(static_cast<double>(locInfo.CurrentUsage) * kInvMiB);
            outLocBudMB = round1(static_cast<double>(locInfo.Budget) * kInvMiB);
        }
        if (SUCCEEDED(sSlowDxgiAdapter3->QueryVideoMemoryInfo(0u, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocInfo)))
        {
            outNonLocUsedMB = round1(static_cast<double>(nonLocInfo.CurrentUsage) * kInvMiB);
        }
    }

    bool DirectNativePresentRecorder::record() noexcept
    {
        if (!st.directPresentDevice || !st.directPresentQueue || width == 0u || height == 0u)
        {
            return false;
        }
        if (isNativeD3D12DeviceRemoved(st.directPresentDevice, st.directPresentFence) ||
            st.directPresentFenceValue >= UINT64_MAX - 1u) return false;
        if (st.directPresentSubmissionUnfenced &&
            !drainDirectNativeQueueLocked(st, "frame-unfenced-recovery")) return false;
        if (st.directPresentFenceValue >= UINT64_MAX - 1u) return false;
        mainDepthClear = nativeMainReverseZTrialEnabled() ? 0.0f : 1.0f;
        tRecordStart = std::chrono::steady_clock::now();
        perf.cpuVertexUploadMs = 0.0;
        perf.cpuTexUploadRecordMs = 0.0;
        perf.cpuCommandRecordMs = 0.0;
        perf.cpuFenceWaitMs = 0.0;
        perf.cpuDxrCallbackMs = 0.0;
        perf.cpuRrEvalMs = 0.0;
        perf.cpuRecordPureMs = 0.0;
        perf.drawIndexedCount = 0u;
        perf.drawInstancedCount = 0u;
        perf.shadowDrawCount = 0u;
        perf.shadowCulledCount = 0u;
        perf.psoSwitchCount = 0u;
        perf.heapSwitchCount = 0u;
        perf.rootDescTableCalls = 0u;
        perf.redundantDescTableSkipped = 0u;
        perf.resourceBarrierCalls = 0u;
        perf.resourceTransitionsCount = 0u;
        perf.executeCommandListsCount = 0u;
        perf.cpuFenceWaitCount = 0u;
        perf.textureKeyRejectChecks = 0u;
        perf.staticDrawsFromArena = 0u;
        perf.dynamicDrawsUploaded = 0u;
        perf.gpuSkinSubJobsDispatched = 0u;
        perf.dynamicBytesUploaded = 0u;
        perf.staticArenaBytesUploaded = 0u;
        perf.riggedArenaBytesUploaded = 0u;
        perf.textureBytesUploaded = 0u;
        perf.indirectActiveThisFrame = false;
        perf.cpuEpilogueDlssMs = 0.0;
        perf.cpuEpiloguePostMs = 0.0;
        perf.cpuEpilogueUiReplayMs = 0.0;
        perf.cpuEpilogueUiScanMs = 0.0;
        perf.cpuEpilogueCompositeMs = 0.0;
        perf.clusteredLightsActive = false;
        perf.specularAaActive = false;
        perf.gpuTotalFrameMs = 0.0;
        perf.gpuCopyUploadMs = 0.0;
        perf.gpuShadowPassMs = 0.0;
        perf.gpuPlanarMirrorMs = 0.0;
        perf.gpuOpaquePassMs = 0.0;
        perf.gpuAlphaPassMs = 0.0;
        perf.gpuAlphaPrepMs = 0.0;
        perf.gpuAlphaDrawMs = 0.0;
        perf.gpuAlphaPpllFirstMs = 0.0;
        perf.gpuPrepassMs = 0.0;
        perf.gpuHiZCullMs = 0.0;
        perf.gpuGtaoMs = 0.0;
        perf.gpuOpaqueLitMs = 0.0;
        perf.gpuOpaqueLitPureMs = 0.0;
        perf.gpuOpaqueLitMaskMs = 0.0;
        perf.gpuOpaqueLitSkyMs = 0.0;
        perf.gpuWaterMs = 0.0;
        perf.gpuEpilogueMs = 0.0;
        perf.gpuEpiloguePostMs = 0.0;
        perf.gpuDxrRadCacheMs = 0.0;
        perf.gpuDxrWaterRtMs = 0.0;
        perf.gpuDxrRestirGiMs = 0.0;
        perf.gpuDxrHandDenoiseMs = 0.0;
        perf.gpuDxrCompositeMs = 0.0;
        perf.gpuClusterBuildMs = 0.0;
        perf.clusteredNonEmptyCount = 0u;
        perf.clusteredTotalLightRefs = 0u;
        perf.clusteredMaxPerCluster = 0u;

        const DXGI_FORMAT baseFmt = (st.directPresentTargetFormat != 0u)
            ? static_cast<DXGI_FORMAT>(st.directPresentTargetFormat)
            : DXGI_FORMAT_R8G8B8A8_UNORM;
        const DXGI_FORMAT scBackBufferFmt = swapChainBackBuffer
            ? swapChainBackBuffer->GetDesc().Format
            : DXGI_FORMAT_UNKNOWN;
        hdr10ActiveThisFrame = st.directPresentHdr10Active &&
            (!swapChainBackBuffer ||
             scBackBufferFmt == DXGI_FORMAT_R10G10B10A2_UNORM ||
             scBackBufferFmt == DXGI_FORMAT_R10G10B10A2_TYPELESS);
        fmt = hdr10ActiveThisFrame
            ? DXGI_FORMAT_R10G10B10A2_UNORM
            : ((swapChainBackBuffer &&
                (scBackBufferFmt == DXGI_FORMAT_R8G8B8A8_UNORM ||
                 scBackBufferFmt == DXGI_FORMAT_B8G8R8A8_UNORM ||
                 scBackBufferFmt == DXGI_FORMAT_R10G10B10A2_UNORM))
                ? scBackBufferFmt
                : baseFmt);

        const bool requestedSdrWorldColor = pbrSdrColorTrialRequested();
        sdrWorldColor = requestedSdrWorldColor &&
            !hdr10ActiveThisFrame &&
            fmt == DXGI_FORMAT_R8G8B8A8_UNORM &&
            st.directPresentTargetFormat == DXGI_FORMAT_R8G8B8A8_UNORM &&
            (st.directPresentTargetD3D12
                ? st.directPresentTargetD3D12->GetDesc().Format == DXGI_FORMAT_R8G8B8A8_TYPELESS
                : supportsDirectPresentSdrColor(st.directPresentDevice, fmt));
        hdrWorldColor = (hdrWorldColorEnabled() || hdr10ActiveThisFrame) && !sdrWorldColor;
        const DXGI_FORMAT expectedTargetResFmt = sdrWorldColor ? DXGI_FORMAT_R8G8B8A8_TYPELESS : fmt;

        activePktSlot = activeCutoverScenePacketSlot();
        pktSettingsFallback = {};
        const FiredodoRenderSettingsSnapshot& pktSettings = activeRenderSettings(pktSettingsFallback); pktSettingsPtr = &pktSettings;

        const auto& pktSceneVerts = activePktSlot ? activePktSlot->sceneVertices : st.sceneVertices; pktSceneVertsPtr = &pktSceneVerts;
        const auto& pktSceneIndices = activePktSlot ? activePktSlot->sceneIndices : st.sceneIndices; pktSceneIndicesPtr = &pktSceneIndices;
        const auto& pktSceneDraws = activePktSlot ? activePktSlot->sceneDraws : st.sceneDraws; pktSceneDrawsPtr = &pktSceneDraws;
        const auto& pktPickableObjs = activePktSlot ? activePktSlot->pickableObjects : st.pickableObjects; pktPickableObjsPtr = &pktPickableObjs;
        const auto& pktSceneTexPacket = activePktSlot ? activePktSlot->sceneTextureKeyPacket : st.sceneTextureKeyPacket; pktSceneTexPacketPtr = &pktSceneTexPacket;
        const auto& pktScenePbrRolePairs = activePktSlot ? activePktSlot->scenePbrRoleUvPairs : st.scenePbrRoleUvPairs; pktScenePbrRolePairsPtr = &pktScenePbrRolePairs;
        const auto& pktImpostorVerts = activePktSlot ? activePktSlot->impostorBakeVertices : st.impostorBakeVertices; pktImpostorVertsPtr = &pktImpostorVerts;
        const auto& pktImpostorIndices = activePktSlot ? activePktSlot->impostorBakeIndices : st.impostorBakeIndices; pktImpostorIndicesPtr = &pktImpostorIndices;
        const auto& pktImpostorDraws = activePktSlot ? activePktSlot->impostorBakeDraws : st.impostorBakeDraws; pktImpostorDrawsPtr = &pktImpostorDraws;
        const auto& pktImpostorJobs = activePktSlot ? activePktSlot->impostorBakeJobs : st.impostorBakeJobs; pktImpostorJobsPtr = &pktImpostorJobs;
        const auto& pktImpostorBillboards = activePktSlot ? activePktSlot->impostorBillboards : st.impostorBillboards; pktImpostorBillboardsPtr = &pktImpostorBillboards;
        const auto& pktProxyMaterialDraws = activePktSlot ? activePktSlot->proxyMaterialDraws : st.proxyMaterialDraws; pktProxyMaterialDrawsPtr = &pktProxyMaterialDraws;
        pktProxyMaterialDrawsAnyTexMatrix = activePktSlot ? activePktSlot->proxyMaterialDrawsAnyTexMatrix : st.proxyMaterialDrawsAnyTexMatrix;
        const auto& pktWaterExclVerts = activePktSlot ? activePktSlot->waterExclusionVertices : st.waterExclusionVertices; pktWaterExclVertsPtr = &pktWaterExclVerts;
        const auto& pktWaterExclIndices = activePktSlot ? activePktSlot->waterExclusionIndices : st.waterExclusionIndices; pktWaterExclIndicesPtr = &pktWaterExclIndices;
        const auto& pktWaterExclDraws = activePktSlot ? activePktSlot->waterExclusionDraws : st.waterExclusionDraws; pktWaterExclDrawsPtr = &pktWaterExclDraws;
        const auto& pktSelectionOutlineVerts = activePktSlot ? activePktSlot->selectionOutlineVertices : st.selectionOutlineVertices; pktSelectionOutlineVertsPtr = &pktSelectionOutlineVerts;
        const auto& pktSelectionFaceOverlay = activePktSlot ? activePktSlot->selectionFaceOverlay : st.selectionFaceOverlay; pktSelectionFaceOverlayPtr = &pktSelectionFaceOverlay;
        const auto& pktSelectionOutlines = activePktSlot ? activePktSlot->selectionOutlines : st.selectionOutlines; pktSelectionOutlinesPtr = &pktSelectionOutlines;
        const auto& pktSelectionMeshVerts = activePktSlot ? activePktSlot->selectionOutlineMeshVertices : st.selectionOutlineMeshVertices; pktSelectionMeshVertsPtr = &pktSelectionMeshVerts;
        const auto& pktSelectionMeshIndices = activePktSlot ? activePktSlot->selectionOutlineMeshIndices : st.selectionOutlineMeshIndices; pktSelectionMeshIndicesPtr = &pktSelectionMeshIndices;
        const auto& pktPunctualLights = activePktSlot ? activePktSlot->punctualLights : st.punctualLights; pktPunctualLightsPtr = &pktPunctualLights;
        const auto& pktTerrainRegions = activePktSlot ? activePktSlot->terrainRegions : st.terrainRegions; pktTerrainRegionsPtr = &pktTerrainRegions;
        const auto& pktRegionWaterEntries = activePktSlot ? activePktSlot->regionWaterEntries : st.regionWaterEntries; pktRegionWaterEntriesPtr = &pktRegionWaterEntries;
        pktProjectorShadowCount = activePktSlot ? activePktSlot->projectorShadowCount : st.projectorShadowCount;
        const auto& pktProjectorSpheres = activePktSlot ? activePktSlot->projectorShadowSphereCamRel : st.projectorShadowSphereCamRel; pktProjectorSpheresPtr = &pktProjectorSpheres;
        const auto& pktProjectorViewProjs = activePktSlot ? activePktSlot->projectorShadowViewProj : st.projectorShadowViewProj; pktProjectorViewProjsPtr = &pktProjectorViewProjs;
        const auto& pktViewMatrix = activePktSlot ? activePktSlot->viewMatrix : st.viewMatrix; pktViewMatrixPtr = &pktViewMatrix;
        const auto& pktProjMatrix = activePktSlot ? activePktSlot->projMatrix : st.projMatrix; pktProjMatrixPtr = &pktProjMatrix;
        const auto& pktViewProjMatrix = activePktSlot ? activePktSlot->viewProjMatrix : st.viewProjMatrix; pktViewProjMatrixPtr = &pktViewProjMatrix;
        const auto& pktInvViewProjMatrix = activePktSlot ? activePktSlot->invViewProjMatrix : st.invViewProjMatrix; pktInvViewProjMatrixPtr = &pktInvViewProjMatrix;
        const auto& pktCamOrigin = activePktSlot ? activePktSlot->cameraOrigin : st.cameraOrigin; pktCamOriginPtr = &pktCamOrigin;
        const auto& pktSunDir = activePktSlot ? activePktSlot->sunDirection : st.sunDirection; pktSunDirPtr = &pktSunDir;
        const auto& pktJitterPixels = activePktSlot ? activePktSlot->jitterPixels : st.jitterPixels; pktJitterPixelsPtr = &pktJitterPixels;
        const auto& pktEepSkyParams = activePktSlot ? activePktSlot->eepSkyParams : st.eepSkyParams; pktEepSkyParamsPtr = &pktEepSkyParams;
        pktEepSkyParamsReady = activePktSlot ? activePktSlot->eepSkyParamsReady : st.eepSkyParamsReady;
        const auto& pktEepSunColor = activePktSlot ? activePktSlot->eepSunColorAndIntensity : st.eepSunColorAndIntensity; pktEepSunColorPtr = &pktEepSunColor;
        const auto& pktEepAmbientColor = activePktSlot ? activePktSlot->eepAmbientColorAndProbeAmb : st.eepAmbientColorAndProbeAmb; pktEepAmbientColorPtr = &pktEepAmbientColor;
        const auto& pktEepZenithMoon = activePktSlot ? activePktSlot->eepSkyZenithAndMoon : st.eepSkyZenithAndMoon; pktEepZenithMoonPtr = &pktEepZenithMoon;
        const auto& pktEepHorizonHaze = activePktSlot ? activePktSlot->eepSkyHorizonAndHaze : st.eepSkyHorizonAndHaze; pktEepHorizonHazePtr = &pktEepHorizonHaze;
        const auto& pktEepCloudColor = activePktSlot ? activePktSlot->eepCloudColorAndDensity : st.eepCloudColorAndDensity; pktEepCloudColorPtr = &pktEepCloudColor;
        const auto& pktEepWaterFogColor = activePktSlot ? activePktSlot->eepWaterFogColorAndDensity : st.eepWaterFogColorAndDensity; pktEepWaterFogColorPtr = &pktEepWaterFogColor;
        const auto& pktPbrSkyLighting = activePktSlot ? activePktSlot->pbrSkyLighting : st.pbrSkyLighting; pktPbrSkyLightingPtr = &pktPbrSkyLighting;
        pktPbrSkyLightingFrame = activePktSlot ? activePktSlot->pbrSkyLightingFrame : st.pbrSkyLightingFrame;
        pktPbrSkyLightingReady = activePktSlot ? activePktSlot->pbrSkyLightingReady : st.pbrSkyLightingReady;
        pktWaterHeight = activePktSlot ? activePktSlot->waterHeight : st.waterHeight;
        pktSeaSurface = activePktSlot ? &activePktSlot->seaSurface : &st.seaSurface;
        pktWeatherDaylight = activePktSlot ? &activePktSlot->weatherDaylight : &st.weatherDaylight;
        pktCamInsideWaterExcl = activePktSlot ? activePktSlot->cameraInsideWaterExclusion : st.cameraInsideWaterExclusion;
        pktPlanarMirrorActive = activePktSlot ? activePktSlot->planarMirrorActive : st.planarMirrorActive;
        const auto& pktPlanarMirrorVp = activePktSlot ? activePktSlot->planarMirrorViewProj : st.planarMirrorViewProj; pktPlanarMirrorVpPtr = &pktPlanarMirrorVp;
        const auto& pktPlanarMirrorPlane = activePktSlot ? activePktSlot->planarMirrorPlaneWorld : st.planarMirrorPlaneWorld; pktPlanarMirrorPlanePtr = &pktPlanarMirrorPlane;
        pktPlanarMirrorIntensity = activePktSlot ? activePktSlot->planarMirrorIntensity : st.planarMirrorIntensity;
        const auto& pktCsmViewProj = activePktSlot ? activePktSlot->csmViewProj : st.csmViewProj;
        const auto& pktCsmSplits = activePktSlot ? activePktSlot->csmSplits : st.csmSplits;
        (void)pktCsmViewProj;
        (void)pktCsmSplits;
        pktCloudNoiseSlot = activePktSlot ? activePktSlot->cloudNoiseTexSlot : st.cloudNoiseTexSlot;
        pktSunSlot = activePktSlot ? activePktSlot->sunTexSlot : st.sunTexSlot;
        pktMoonSlot = activePktSlot ? activePktSlot->moonTexSlot : st.moonTexSlot;
        const auto& pktCloudScrollXY = activePktSlot ? activePktSlot->cloudScrollXY : st.cloudScrollXY; pktCloudScrollXYPtr = &pktCloudScrollXY;
        const auto& pktCloudScaleCoverageDensity = activePktSlot ? activePktSlot->cloudScaleCoverageDensity : st.cloudScaleCoverageDensity; pktCloudScaleCoverageDensityPtr = &pktCloudScaleCoverageDensity;
        const auto& pktMoonDirection = activePktSlot ? activePktSlot->moonDirection : st.moonDirection; pktMoonDirectionPtr = &pktMoonDirection;
        const auto& pktMoonPhaseAndBrightness = activePktSlot ? activePktSlot->moonPhaseAndBrightness : st.moonPhaseAndBrightness; pktMoonPhaseAndBrightnessPtr = &pktMoonPhaseAndBrightness;
        const auto& pktStarBrightnessAndTime = activePktSlot ? activePktSlot->starBrightnessAndTime : st.starBrightnessAndTime; pktStarBrightnessAndTimePtr = &pktStarBrightnessAndTime;
        const auto& pktSunBillboardUpAndScale = activePktSlot ? activePktSlot->sunBillboardUpAndScale : st.sunBillboardUpAndScale; pktSunBillboardUpAndScalePtr = &pktSunBillboardUpAndScale;
        const auto& pktMoonBillboardUpAndScale = activePktSlot ? activePktSlot->moonBillboardUpAndScale : st.moonBillboardUpAndScale; pktMoonBillboardUpAndScalePtr = &pktMoonBillboardUpAndScale;
        pktTimeSeconds = activePktSlot ? activePktSlot->timeSeconds : st.timeSeconds;
        pktFrameIndex = activePktSlot ? activePktSlot->frameIndex : st.frameIndex;
        pktLocalProbeCount = activePktSlot ? activePktSlot->localProbeCount : st.localProbeCount;
        const auto& pktLocalProbePosAndRadius = activePktSlot ? activePktSlot->localProbePosAndRadius : st.localProbePosAndRadius; pktLocalProbePosAndRadiusPtr = &pktLocalProbePosAndRadius;
        const auto& pktLocalProbeExtentsAndAmbiance = activePktSlot ? activePktSlot->localProbeExtentsAndAmbiance : st.localProbeExtentsAndAmbiance; pktLocalProbeExtentsAndAmbiancePtr = &pktLocalProbeExtentsAndAmbiance;
        const auto& pktLocalProbeKeys = activePktSlot ? activePktSlot->localProbeKeys : st.localProbeKeys; pktLocalProbeKeysPtr = &pktLocalProbeKeys;
        const auto& pktLocalProbeInvQuat = activePktSlot ? activePktSlot->localProbeInvQuat : st.localProbeInvQuat; pktLocalProbeInvQuatPtr = &pktLocalProbeInvQuat;
        pktLocalProbeSceneRegion = activePktSlot ? activePktSlot->localProbeSceneRegion : st.localProbeSceneRegion;
        pktGtaoEnabled = activePktSlot ? activePktSlot->gtaoEnabled : st.gtaoEnabled;
        pktSsaoFactor = activePktSlot ? activePktSlot->ssaoFactor : st.ssaoFactor;
        pktSsaoEffect = activePktSlot ? activePktSlot->ssaoEffect : st.ssaoEffect;
        pktGtaoRadiusMeters = activePktSlot ? activePktSlot->gtaoRadiusMeters : st.gtaoRadiusMeters;
        pktSsaoMaxScale = activePktSlot ? activePktSlot->ssaoMaxScale : st.ssaoMaxScale;
        const auto& pktDisplayPolicy = activePktSlot ? activePktSlot->displayAndExposurePolicy : st.displayAndExposurePolicy; pktDisplayPolicyPtr = &pktDisplayPolicy;
        pktDisplayPolicyReady = activePktSlot ? activePktSlot->displayAndExposurePolicyReady : st.displayAndExposurePolicyReady;
        pktNoPost = activePktSlot ? activePktSlot->noPost : st.noPost;
        pktBloomEnabled = activePktSlot ? activePktSlot->bloomEnabled : st.bloomEnabled;
        pktBloomIntensity = activePktSlot ? activePktSlot->bloomIntensity : st.bloomIntensity;
        pktBloomThreshold = activePktSlot ? activePktSlot->bloomThreshold : st.bloomThreshold;
        pktBloomKnee = activePktSlot ? activePktSlot->bloomKnee : st.bloomKnee;
        pktBloomIterations = activePktSlot ? activePktSlot->bloomIterations : st.bloomIterations;
        pktDofEnabled = activePktSlot ? activePktSlot->dofEnabled : st.dofEnabled;
        pktDofFocusDistance = activePktSlot ? activePktSlot->dofFocusDistance : st.dofFocusDistance;
        pktDofFNumber = activePktSlot ? activePktSlot->dofFNumber : st.dofFNumber;
        pktDofFocalLengthMm = activePktSlot ? activePktSlot->dofFocalLengthMm : st.dofFocalLengthMm;
        pktDofMaxCoCPixels = activePktSlot ? activePktSlot->dofMaxCoCPixels : st.dofMaxCoCPixels;
        pktDofFovRadians = activePktSlot ? activePktSlot->dofFovRadians : st.dofFovRadians;
        pktFsaaMode = activePktSlot ? activePktSlot->fsaaMode : st.fsaaMode;
        pktDebugAlphaActive = activePktSlot ? activePktSlot->debugAlphaActive : st.debugAlphaActive;
        pktStaticArenaGeneration = activePktSlot ? activePktSlot->staticArenaGeneration : st.staticArenaGeneration;
        frameSnapshotFlag = activeIsSnapshot();
        frameCubeSnapshotFlag = activeIsCubeSnapshot();
        const bool frameDisconnectedFlag = activeIsDisconnected();
        frameHeadlessFlag = activeIsHeadlessClient();

        zeroGlNativeUi = pktSettings.zeroGlModeActive;
        const bool fullscreenLogoutProgress = activeIsFullscreenLogoutProgress(swapChainBackBuffer);
        zeroGlStartupOrDisconnected = zeroGlNativeUi &&
            (!st.directPresentWorldStarted || frameDisconnectedFlag || fullscreenLogoutProgress);
        // Only the viewer's own interface is drawn, so nothing else has to be there.
        const bool startScreen = zeroGlStartupOrDisconnected && !st.directPresentWorldStarted;

        renderW = width;
        renderH = height;
        float dlssSharpness = 0.0f;
        bool dlssResetHistory = false;
        dlssPreparedThisFrame = false;
        fsr3PreparedThisFrame = false;
        if (swapChainBackBuffer != nullptr &&
            !frameSnapshotFlag &&
            !frameCubeSnapshotFlag &&
            !zeroGlStartupOrDisconnected &&
            st.directPresentWorldStarted &&
            hdrWorldColor)
        {
            std::uint32_t prepRenderW = width;
            std::uint32_t prepRenderH = height;
            float prepSharpness = 0.0f;
            bool prepReset = false;
            if (firedodoPrepareNativeD3D12DlssFrame(
                    width,
                    height,
                    &prepRenderW,
                    &prepRenderH,
                    &prepSharpness,
                    &prepReset,
                    nativeWorldPostEngine().currentExposureTexture() != nullptr) &&
                prepRenderW >= 64u &&
                prepRenderH >= 64u &&
                prepRenderW <= width &&
                prepRenderH <= height)
            {
                renderW = prepRenderW;
                renderH = prepRenderH;
                dlssSharpness = prepSharpness;
                dlssResetHistory = prepReset;
                dlssPreparedThisFrame = true;
            }
            else if ((pktSettings.renderFsaaType == 4u ||
                      (pktSettings.renderFsaaType == 3u && pktSettings.renderDlssMode > 0u)) &&
                     firedodo_fsr3::isUpscalerAvailable())
            {
                const bool isDlssFallbackToFsr3 = (pktSettings.renderFsaaType == 3u);
                firedodo_fsr3::UpscaleQualityMode fsrMode = firedodo_fsr3::UpscaleQualityMode::Quality;
                if (isDlssFallbackToFsr3)
                {
                    // Map DLSS mode (1=Quality..4=UltraPerf, 5=DLAA) to equivalent FSR 3.1 quality tier
                    // so a temporary or permanent DLSS fault never jumps render resolution 2.25x to 4K.
                    fsrMode = (pktSettings.renderDlssMode == 5u)
                        ? firedodo_fsr3::UpscaleQualityMode::NativeAA
                        : static_cast<firedodo_fsr3::UpscaleQualityMode>(
                              std::clamp<std::uint32_t>(pktSettings.renderDlssMode, 1u, 4u));
                }
                else
                {
                    fsrMode = static_cast<firedodo_fsr3::UpscaleQualityMode>(
                        std::min<std::uint32_t>(pktSettings.renderFsr3Mode, 4u));
                }
                std::uint32_t fsrW = width;
                std::uint32_t fsrH = height;
                if (firedodo_fsr3::queryOptimalRenderSize(width, height, fsrMode, &fsrW, &fsrH) &&
                    fsrW >= 64u && fsrH >= 64u && fsrW <= width && fsrH <= height)
                {
                    renderW = fsrW;
                    renderH = fsrH;
                    fsr3PreparedThisFrame = true;
                    if (isDlssFallbackToFsr3)
                    {
                        LL_WARNS_ONCE("Firedodo") << "[DLSSFallback] DLSS unavailable; falling back to AMD FSR 3.1 upscaling ("
                                                  << renderW << "x" << renderH << " -> " << width << "x" << height << ")." << LL_ENDL;
                    }
                }
            }
        }
        const bool dlssFallbackToNativeTaa =
            (pktSettings.renderFsaaType == 3u && pktSettings.renderDlssMode > 0u) &&
            !dlssPreparedThisFrame &&
            !fsr3PreparedThisFrame &&
            !nextGenState().nativeTaaInitFailed;
        if (dlssFallbackToNativeTaa)
        {
            LL_WARNS_ONCE("Firedodo") << "[DLSSFallback] DLSS and FSR 3.1 unavailable; falling back to Native TAA." << LL_ENDL;
        }
        const bool nativeTaaRequestedRaw =
            hdrWorldColor &&
            !zeroGlStartupOrDisconnected &&
            st.directPresentWorldStarted &&
            !frameSnapshotFlag &&
            !frameCubeSnapshotFlag &&
            swapChainBackBuffer != nullptr &&
            !dlssPreparedThisFrame &&
            !fsr3PreparedThisFrame &&
            (pktSettings.renderNativeTaa || dlssFallbackToNativeTaa);
        if (nativeTaaRequestedRaw)
        {
            const float rawScale = pktSettings.renderNativeRenderScale;
            const float clampedScale = std::isfinite(rawScale) ? std::clamp(rawScale, 0.50f, 1.00f) : 1.0f;
            if (clampedScale < 0.995f && width >= 128u && height >= 128u)
            {
                const U32 scaledW = std::clamp<U32>(
                    (static_cast<U32>(std::lround(static_cast<double>(width) * clampedScale)) & ~1u),
                    64u,
                    width);
                const U32 scaledH = std::clamp<U32>(
                    (static_cast<U32>(std::lround(static_cast<double>(height) * clampedScale)) & ~1u),
                    64u,
                    height);
                renderW = scaledW;
                renderH = scaledH;
            }
        }
        if (dlssPreparedThisFrame || fsr3PreparedThisFrame ||
            (nativeTaaRequestedRaw && !nextGenState().nativeTaaInitFailed))
        {
            applyDynamicResolutionLocked(
                pktSettings, dlssPreparedThisFrame, fsr3PreparedThisFrame, nativeTaaRequestedRaw,
                width, height, renderW, renderH);
        }
        else
        {
            sWorldSize.leaveAlone(frameSnapshotFlag || frameCubeSnapshotFlag);
        }
        sWorldCanShrink.store(sWorldSize.actsFirst(true), std::memory_order_relaxed);
        sWorldIsShrunk.store(sWorldSize.actsFirst(false), std::memory_order_relaxed);
        if (swapChainBackBuffer != nullptr && !frameSnapshotFlag && !frameCubeSnapshotFlag)
        {
            sActiveWorldRenderWidth.store(renderW, std::memory_order_relaxed);
            sActiveWorldRenderHeight.store(renderH, std::memory_order_relaxed);
            sActiveOutputWidth.store(width, std::memory_order_relaxed);
            sActiveOutputHeight.store(height, std::memory_order_relaxed);
        }
        const bool scaledWorldRender = (renderW != width || renderH != height);
        (void)scaledWorldRender;
        // R78 (C3): Do not activate/jitter Native TAA if TAA compute initialization previously failed.
        nativeTaaActiveThisFrame = nativeTaaRequestedRaw && !nextGenState().nativeTaaInitFailed;
        const bool wantNativeVrsThisFrame =
            hdrWorldColor &&
            !zeroGlStartupOrDisconnected &&
            st.directPresentWorldStarted &&
            !frameSnapshotFlag &&
            !frameCubeSnapshotFlag &&
            !pktSettings.renderDirectXRaytracing &&
            !(dlssPreparedThisFrame && pktSettings.renderDlssRayReconstruction) &&
            pktSettings.renderNativeVrs;

        const U32 desiredShadowDim = resolveDesiredDirectNativeShadowMapDim();
        // R125 (Granskning 3.7) + 4.4 Depth Snapshot: Do NOT alias UI depth onto world depth when
        // Frame Generation is enabled (FG tags world depth eValidUntilPresent) or during Snapshot
        // capture (UI HUD pass clears UI depth before depth readback).
        const bool wantSharedNativeUiDepth =
            !scaledWorldRender && (renderW == width) && (renderH == height) && !sWorldSize.room() &&
            !pktSettings.renderDlssFrameGen && !pktSettings.renderFsr3FrameGen &&
            !frameSnapshotFlag;
        const bool uiDepthIsCurrentlyShared =
            (st.directPresentUiDepthD3D12 != nullptr) &&
            (st.directPresentUiDepthD3D12 == st.directPresentDepthD3D12);
        // While dynamic resolution is on, the surfaces of the world lie in memory that is kept. Another size is then
        // taken care of further down, without a wait, and only the memory itself is a reason to rebuild everything.
        namespace kept = firedodo_d3d12_kept_surfaces;
        const firedodo_d3d12_dynamic_resolution::Size largest = sWorldSize.controller().ladder().at(0u);
        const bool oversizedSnapshot =
            (frameSnapshotFlag || frameCubeSnapshotFlag) &&
            (renderW > largest.w || renderH > largest.h);
        const bool keepSurfaces = sWorldSize.room() && hdrWorldColor && !oversizedSnapshot;
        const bool otherMemory = keepSurfaces ? !kept::store().fits(largest.w, largest.h) : kept::store().on();
        if (!st.directPresentTargetD3D12 ||
            !st.directPresentUiLayerD3D12 ||
            !st.directPresentCompositeD3D12 ||
            st.directPresentTargetD3D12->GetDesc().Format != expectedTargetResFmt ||
            st.directPresentCompositeD3D12->GetDesc().Format != fmt ||
            (hdrWorldColor && !st.directPresentWorldHdrD3D12) ||
            (!hdrWorldColor && st.directPresentWorldHdrD3D12) ||
            (hdrWorldColor && (dlssPreparedThisFrame || fsr3PreparedThisFrame || nativeTaaActiveThisFrame) &&
             (!st.directPresentWorldHdrUpscaledD3D12 ||
              st.directPresentWorldHdrUpscaledWidth != width ||
              st.directPresentWorldHdrUpscaledHeight != height)) ||
            (hdrWorldColor && !dlssPreparedThisFrame && !fsr3PreparedThisFrame && !scaledWorldRender && !nativeTaaActiveThisFrame &&
             !frameSnapshotFlag && !frameCubeSnapshotFlag && !zeroGlStartupOrDisconnected &&
             st.directPresentWorldStarted && st.directPresentWorldHdrUpscaledD3D12) ||
            (!hdrWorldColor && st.directPresentWorldHdrUpscaledD3D12) ||
            !st.directPresentUiDepthD3D12 ||
            (wantSharedNativeUiDepth != uiDepthIsCurrentlyShared) ||
            st.directPresentUiDepthWidth != width ||
            st.directPresentUiDepthHeight != height ||
            !st.directPresentDepthD3D12 ||
            !st.directPresentShadowDepthD3D12 ||
            st.directPresentShadowDepthD3D12->GetDesc().Width != desiredShadowDim ||
            st.directPresentShadowMapDim != desiredShadowDim ||
            st.directPresentTargetWidth != width ||
            st.directPresentTargetHeight != height ||
            otherMemory ||
            (!kept::store().on() &&
             (st.directPresentWorldRenderWidth != renderW || st.directPresentWorldRenderHeight != renderH)))
        {
            if (!drainDirectNativeQueueLocked(st, "core-resize"))
            {
                st.directPresentSubmissionUnfenced = true;
                return false;
            }
            if (st.directPresentFenceValue >= UINT64_MAX - 1u) return false;
            releaseDirectNativeNextGenTargetsLocked(st, true);
            nativeWorldPostEngine().invalidateSceneSrvs();
            if (st.directPresentDsvHeap) { st.directPresentDsvHeap->Release(); st.directPresentDsvHeap = nullptr; }
            if (st.directPresentUiDepthD3D12)
            {
                st.directPresentUiDepthD3D12->Release();
                st.directPresentUiDepthD3D12 = nullptr;
            }
            st.directPresentUiDepthWidth = 0u;
            st.directPresentUiDepthHeight = 0u;
            if (st.directPresentDepthD3D12)
            {
                if (st.directPresentDevice && st.directPresentSrvMasterHeap && st.directPresentSrvDescriptorSize > 0u)
                {
                    D3D12_SHADER_RESOURCE_VIEW_DESC depthNull = {};
                    depthNull.Format = DXGI_FORMAT_R32_FLOAT;
                    depthNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    depthNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    depthNull.Texture2D.MostDetailedMip = 0u;
                    depthNull.Texture2D.MipLevels = 1u;
                    D3D12_CPU_DESCRIPTOR_HANDLE hDepthNull =
                        st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                    hDepthNull.ptr +=
                        static_cast<SIZE_T>(kDirectNativeSceneDepthSrvSlot) * st.directPresentSrvDescriptorSize;
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &depthNull, hDepthNull);
                    markMasterSrvDescriptorDirtyLocked(kDirectNativeSceneDepthSrvSlot);
                }
                masterSrvCacheState().lastBoundWaterSceneDepth = nullptr;
                masterSrvCacheState().lastBoundWaterSceneDepthHeap = nullptr;
                st.directPresentDepthD3D12->Release();
                st.directPresentDepthD3D12 = nullptr;
            }
            if (st.directPresentRtvHeap) { st.directPresentRtvHeap->Release(); st.directPresentRtvHeap = nullptr; }
            if (st.directPresentWorldHdrUpscaledD3D12)
            {
                st.directPresentWorldHdrUpscaledD3D12->Release();
                st.directPresentWorldHdrUpscaledD3D12 = nullptr;
            }
            st.directPresentWorldHdrUpscaledWidth = 0u;
            st.directPresentWorldHdrUpscaledHeight = 0u;
            if (st.directPresentWorldHdrD3D12)
            {
                st.directPresentWorldHdrD3D12->Release();
                st.directPresentWorldHdrD3D12 = nullptr;
            }
            if (st.directPresentTargetD3D12) { st.directPresentTargetD3D12->Release(); st.directPresentTargetD3D12 = nullptr; }
            if (st.directPresentUiLayerD3D12)
            {
                if (firedodo_fsr3::isFrameGenSwapChainWrapped())
                {
                    firedodo_fsr3::waitForFrameGenPresents();
                    firedodo_fsr3::disableFrameGenForFrame(nullptr, nullptr);
                }
                firedodo_fsr3::setLastFrameDirectUiResource(nullptr);
                st.directPresentUiLayerD3D12->Release();
                st.directPresentUiLayerD3D12 = nullptr;
            }
            if (st.directPresentCompositeD3D12) { st.directPresentCompositeD3D12->Release(); st.directPresentCompositeD3D12 = nullptr; }

            if (!keepSurfaces)
            {
                kept::store().end();
            }
            else if (otherMemory)
            {
                kept::store().begin(st.directPresentDevice, st.directPresentQueue, largest.w, largest.h);
                if (!kept::store().on() || !prepareWorldSizeSwitchLocked(st.directPresentDevice))
                {
                    LL_WARNS("Firedodo") << "[D3D12DynRes] the world keeps one size: the memory for several sizes failed" << LL_ENDL;
                    sWorldSize.giveUp();
                }
                // These outlive a rebuild. Made anew they lie in the kept memory too, so nothing starts over at the
                // first change of size.
                FiredodoRenderBridge::getInstance().followWorldSize(0u, 0u, nullptr);
                for (ID3D12Resource*& history : nextGenState().weatherVolCloudsHistoryD3D12)
                {
                    if (history) history->Release();
                    history = nullptr;
                }
                nextGenState().phase2TargetsWidth = 0u; // made anew when they are next needed
            }
            kept::store().setSize(renderW, renderH);

            D3D12_HEAP_PROPERTIES heapProps = {};
            heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
            heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
            heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
            heapProps.CreationNodeMask = 1u;
            heapProps.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Alignment = 0u;
            texDesc.Width = width;
            texDesc.Height = height;
            texDesc.DepthOrArraySize = 1;
            texDesc.MipLevels = 1;
            texDesc.Format = expectedTargetResFmt;
            texDesc.SampleDesc.Count = 1;
            texDesc.SampleDesc.Quality = 0;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

            static constexpr float kStartupTargetClear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            D3D12_CLEAR_VALUE colorClear = {};
            colorClear.Format = fmt;
            std::copy_n(sdrWorldColor ? kDirectPresentSkyClear : kStartupTargetClear, 4u, colorClear.Color);
            ID3D12Resource* targetTex = nullptr;
            if (FAILED(st.directPresentDevice->CreateCommittedResource(
                    &heapProps,
                    D3D12_HEAP_FLAG_NONE,
                    &texDesc,
                    D3D12_RESOURCE_STATE_COMMON,
                    &colorClear,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&targetTex))) || !targetTex)
            {
                return false;
            }
            (void)targetTex->SetName(L"Firedodo_DirectPresentTarget");
            st.directPresentTargetD3D12 = targetTex;

            D3D12_RESOURCE_DESC uiLayerDesc = texDesc;
            uiLayerDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            D3D12_CLEAR_VALUE uiLayerClear = {};
            uiLayerClear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            ID3D12Resource* uiLayerTex = nullptr;
            if (FAILED(st.directPresentDevice->CreateCommittedResource(
                    &heapProps,
                    D3D12_HEAP_FLAG_NONE,
                    &uiLayerDesc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    &uiLayerClear,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&uiLayerTex))) || !uiLayerTex)
            {
                releaseDirectNativePresentTargetLocked(st);
                return false;
            }
            (void)uiLayerTex->SetName(L"Firedodo_UiLayerRT");
            st.directPresentUiLayerD3D12 = uiLayerTex;

            D3D12_RESOURCE_DESC compDesc = texDesc;
            compDesc.Format = fmt;
            D3D12_CLEAR_VALUE compClear = {};
            compClear.Format = fmt;
            std::copy_n(kStartupTargetClear, 4u, compClear.Color);
            ID3D12Resource* compTex = nullptr;
            if (FAILED(st.directPresentDevice->CreateCommittedResource(
                    &heapProps,
                    D3D12_HEAP_FLAG_NONE,
                    &compDesc,
                    D3D12_RESOURCE_STATE_COMMON,
                    &compClear,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&compTex))) || !compTex)
            {
                releaseDirectNativePresentTargetLocked(st);
                return false;
            }
            (void)compTex->SetName(L"Firedodo_CompositeRT");
            st.directPresentCompositeD3D12 = compTex;

            if (hdrWorldColor)
            {
                D3D12_RESOURCE_DESC hdrDesc = texDesc;
                hdrDesc.Width = renderW;
                hdrDesc.Height = renderH;
                hdrDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                hdrDesc.Flags =
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                D3D12_CLEAR_VALUE hdrClear = {};
                hdrClear.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                std::copy_n(kDirectPresentHdrWorldClear, 4u, hdrClear.Color);
                ID3D12Resource* worldHdrTex = nullptr;
                if (FAILED(kept::createWorldSurface(
                        st.directPresentDevice,
                        &heapProps,
                        D3D12_HEAP_FLAG_NONE,
                        &hdrDesc,
                        D3D12_RESOURCE_STATE_RENDER_TARGET,
                        &hdrClear,
                        &worldHdrTex,
                        &st.directPresentWorldHdrD3D12)) || !worldHdrTex)
                {
                    releaseDirectNativePresentTargetLocked(st);
                    return false;
                }
                (void)worldHdrTex->SetName(L"Firedodo_WorldHdrRT");
                st.directPresentWorldHdrD3D12 = worldHdrTex;

                if (dlssPreparedThisFrame || fsr3PreparedThisFrame || scaledWorldRender || nativeTaaActiveThisFrame)
                {
                    // R116 (Punkt 7): Upscaled HDR carries RGB only (glow mask reads native worldHdrTex.a);
                    // R11G11B10_FLOAT halves 4K upscaled HDR VRAM (-29.6 MiB) and is natively supported by
                    // DLSS SR/RR, Native TAA UAV store, and WorldPost SRV read.
                    D3D12_RESOURCE_DESC upscaledDesc = texDesc;
                    upscaledDesc.Width = width;
                    upscaledDesc.Height = height;
                    upscaledDesc.Format = DXGI_FORMAT_R11G11B10_FLOAT;
                    upscaledDesc.Flags =
                        D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                    D3D12_CLEAR_VALUE upscaledClear = hdrClear;
                    upscaledClear.Format = DXGI_FORMAT_R11G11B10_FLOAT;
                    ID3D12Resource* upscaledHdrTex = nullptr;
                    if (FAILED(st.directPresentDevice->CreateCommittedResource(
                            &heapProps,
                            D3D12_HEAP_FLAG_NONE,
                            &upscaledDesc,
                            D3D12_RESOURCE_STATE_RENDER_TARGET,
                            &upscaledClear,
                            __uuidof(ID3D12Resource),
                            reinterpret_cast<void**>(&upscaledHdrTex))) || !upscaledHdrTex)
                    {
                        releaseDirectNativePresentTargetLocked(st);
                        return false;
                    }
                    (void)upscaledHdrTex->SetName(L"Firedodo_WorldHdrUpscaledRT");
                    st.directPresentWorldHdrUpscaledD3D12 = upscaledHdrTex;
                    st.directPresentWorldHdrUpscaledWidth = width;
                    st.directPresentWorldHdrUpscaledHeight = height;
                }
            }

            D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
            rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvHeapDesc.NumDescriptors = 6u;
            rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            rtvHeapDesc.NodeMask = 0u;
            if (FAILED(st.directPresentDevice->CreateDescriptorHeap(
                    &rtvHeapDesc,
                    __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&st.directPresentRtvHeap))) || !st.directPresentRtvHeap)
            {
                releaseDirectNativePresentTargetLocked(st);
                return false;
            }
            (void)st.directPresentRtvHeap->SetName(L"Firedodo_MainRtvHeap");
            writeDirectPresentColorRtvs(
                st.directPresentDevice,
                st.directPresentTargetD3D12,
                st.directPresentWorldHdrD3D12,
                st.directPresentWorldHdrUpscaledD3D12,
                st.directPresentUiLayerD3D12,
                st.directPresentCompositeD3D12,
                fmt,
                st.directPresentRtvHeap,
                sdrWorldColor,
                hdrWorldColor);

            D3D12_RESOURCE_DESC depthDesc = texDesc;
            depthDesc.Width = renderW;
            depthDesc.Height = renderH;
            depthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

            D3D12_CLEAR_VALUE depthClear = {};
            depthClear.Format = DXGI_FORMAT_D32_FLOAT;
            depthClear.DepthStencil.Depth = mainDepthClear;
            depthClear.DepthStencil.Stencil = 0u;

            ID3D12Resource* depthTex = nullptr;
            if (FAILED(kept::createWorldSurface(
                    st.directPresentDevice,
                    &heapProps,
                    D3D12_HEAP_FLAG_NONE,
                    &depthDesc,
                    D3D12_RESOURCE_STATE_DEPTH_WRITE,
                    &depthClear,
                    &depthTex,
                    &st.directPresentDepthD3D12)) || !depthTex)
            {
                releaseDirectNativePresentTargetLocked(st);
                return false;
            }
            (void)depthTex->SetName(L"Firedodo_MainDepthDSV");
            st.directPresentDepthD3D12 = depthTex;

            // R116 + R125 (Granskning 3.7): At native resolution (renderW == width && renderH == height),
            // alias UI depth directly to the main world depth target (-29.6 MiB at 4K and zero depth copy),
            // EXCEPT when DLSS Frame Generation is enabled (FG needs unmodified world depth until Present),
            // and when dynamic resolution may give the world another size than the interface.
            if (wantSharedNativeUiDepth)
            {
                st.directPresentUiDepthD3D12 = st.directPresentDepthD3D12;
                st.directPresentUiDepthD3D12->AddRef();
                st.directPresentUiDepthWidth = width;
                st.directPresentUiDepthHeight = height;
            }
            if (!st.directPresentUiDepthD3D12)
            {
                D3D12_RESOURCE_DESC uiDepthDesc = depthDesc;
                uiDepthDesc.Width = width;
                uiDepthDesc.Height = height;
                ID3D12Resource* uiDepthTex = nullptr;
                if (FAILED(st.directPresentDevice->CreateCommittedResource(
                        &heapProps,
                        D3D12_HEAP_FLAG_NONE,
                        &uiDepthDesc,
                        D3D12_RESOURCE_STATE_DEPTH_WRITE,
                        &depthClear,
                        __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&uiDepthTex))) || !uiDepthTex)
                {
                    releaseDirectNativePresentTargetLocked(st);
                    return false;
                }
                (void)uiDepthTex->SetName(L"Firedodo_UiDepthDSV");
                st.directPresentUiDepthD3D12 = uiDepthTex;
                st.directPresentUiDepthWidth = width;
                st.directPresentUiDepthHeight = height;
            }

            if (!st.directPresentShadowDepthD3D12 ||
                st.directPresentShadowDepthD3D12->GetDesc().DepthOrArraySize != kDirectNativeCsmCascadeCount ||
                st.directPresentShadowDepthD3D12->GetDesc().Width != desiredShadowDim)
            {
                if (st.directPresentShadowDepthD3D12)
                {
                    st.directPresentShadowDepthD3D12->Release();
                    st.directPresentShadowDepthD3D12 = nullptr;
                    sStaticShadowCache.directShadowSliceStaticSeedMask = 0u;
                    sStaticShadowCache.directShadowSliceDirtyByDynamicMask = 0u;
                    updateDirectNativeShadowSrvLocked(st);
                }
                D3D12_RESOURCE_DESC shadowDepthDesc = depthDesc;
                shadowDepthDesc.Width = desiredShadowDim;
                shadowDepthDesc.Height = desiredShadowDim;
                shadowDepthDesc.DepthOrArraySize = static_cast<UINT16>(kDirectNativeCsmCascadeCount);
                shadowDepthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
                shadowDepthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

                D3D12_CLEAR_VALUE shadowClear = depthClear;
                shadowClear.DepthStencil.Depth = 1.0f;

                ID3D12Resource* shadowDepthTex = nullptr;
                if (FAILED(st.directPresentDevice->CreateCommittedResource(
                        &heapProps,
                        D3D12_HEAP_FLAG_NONE,
                        &shadowDepthDesc,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        &shadowClear,
                        __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&shadowDepthTex))) || !shadowDepthTex)
                {
                    releaseDirectNativePresentTargetLocked(st);
                    return false;
                }
                (void)shadowDepthTex->SetName(L"Firedodo_CsmShadowDepthArray");
                st.directPresentShadowDepthD3D12 = shadowDepthTex;
                st.directPresentShadowMapDim = desiredShadowDim;
                sStaticShadowCache.directShadowSliceStaticSeedMask = 0u;
                sStaticShadowCache.directShadowSliceDirtyByDynamicMask = 0u;
                updateDirectNativeShadowSrvLocked(st);
            }
            else
            {
                st.directPresentShadowMapDim = desiredShadowDim;
                updateDirectNativeShadowSrvLocked(st);
            }

            // Pin latency-critical RTs, DSVs, and active CSM shadow array at MAXIMUM residency priority
            // (strictly above HIGH mesh arenas and NORMAL world texture slabs) so WDDM never demotes
            // frame render targets or shadow/depth buffers to Non-Local PCIe RAM during DXR/club spikes.
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, st.directPresentTargetD3D12);
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, st.directPresentUiLayerD3D12);
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, st.directPresentCompositeD3D12);
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, st.directPresentWorldHdrD3D12);
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, st.directPresentWorldHdrUpscaledD3D12);
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, st.directPresentDepthD3D12);
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, st.directPresentUiDepthD3D12);
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, st.directPresentShadowDepthD3D12);
            setD3D12PageableResidencyPriorityHigh(st.directPresentDevice, st.directPresentSrvHeap);

            D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
            dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvHeapDesc.NumDescriptors = 7u; // [0]=main, [1]=csm0, [2]=ui, [3..5]=csm1..3, [6]=mainReadOnly
            dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            dsvHeapDesc.NodeMask = 0u;
            if (FAILED(st.directPresentDevice->CreateDescriptorHeap(
                    &dsvHeapDesc,
                    __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&st.directPresentDsvHeap))) || !st.directPresentDsvHeap)
            {
                releaseDirectNativePresentTargetLocked(st);
                return false;
            }
            (void)st.directPresentDsvHeap->SetName(L"Firedodo_MainDsvHeap");
            st.directPresentDsvDescriptorSize = st.directPresentDevice->GetDescriptorHandleIncrementSize(
                D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            D3D12_DEPTH_STENCIL_VIEW_DESC mainDsvDesc = {};
            mainDsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
            mainDsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            mainDsvDesc.Flags = D3D12_DSV_FLAG_NONE;
            mainDsvDesc.Texture2D.MipSlice = 0u;
            st.directPresentDevice->CreateDepthStencilView(
                st.directPresentDepthD3D12,
                &mainDsvDesc,
                st.directPresentDsvHeap->GetCPUDescriptorHandleForHeapStart());

            for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
            {
                D3D12_DEPTH_STENCIL_VIEW_DESC shadowDsvDesc = {};
                shadowDsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
                shadowDsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                shadowDsvDesc.Flags = D3D12_DSV_FLAG_NONE;
                shadowDsvDesc.Texture2DArray.MipSlice = 0u;
                shadowDsvDesc.Texture2DArray.FirstArraySlice = ci;
                shadowDsvDesc.Texture2DArray.ArraySize = 1u;
                D3D12_CPU_DESCRIPTOR_HANDLE shadowDsvHandle = st.directPresentDsvHeap->GetCPUDescriptorHandleForHeapStart();
                shadowDsvHandle.ptr += static_cast<SIZE_T>(shadowCascadeDsvSlotIndex(ci)) * st.directPresentDsvDescriptorSize;
                st.directPresentDevice->CreateDepthStencilView(
                    st.directPresentShadowDepthD3D12,
                    &shadowDsvDesc,
                    shadowDsvHandle);
            }

            if (st.directPresentUiDepthD3D12)
            {
                D3D12_CPU_DESCRIPTOR_HANDLE uiDsvHandle = st.directPresentDsvHeap->GetCPUDescriptorHandleForHeapStart();
                uiDsvHandle.ptr += static_cast<SIZE_T>(2u) * st.directPresentDsvDescriptorSize;
                st.directPresentDevice->CreateDepthStencilView(
                    st.directPresentUiDepthD3D12,
                    &mainDsvDesc,
                    uiDsvHandle);
            }

            {
                D3D12_DEPTH_STENCIL_VIEW_DESC roDsvDesc = mainDsvDesc;
                roDsvDesc.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
                D3D12_CPU_DESCRIPTOR_HANDLE roDsvHandle = st.directPresentDsvHeap->GetCPUDescriptorHandleForHeapStart();
                roDsvHandle.ptr += static_cast<SIZE_T>(6u) * st.directPresentDsvDescriptorSize;
                st.directPresentDevice->CreateDepthStencilView(
                    st.directPresentDepthD3D12,
                    &roDsvDesc,
                    roDsvHandle);
            }

            for (int i = 0; i < 3; ++i)
            {
                if (!st.directPresentCmdAlloc[i])
                {
                    if (FAILED(st.directPresentDevice->CreateCommandAllocator(
                            D3D12_COMMAND_LIST_TYPE_DIRECT,
                            __uuidof(ID3D12CommandAllocator),
                            reinterpret_cast<void**>(&st.directPresentCmdAlloc[i]))) || !st.directPresentCmdAlloc[i])
                    {
                        releaseDirectNativePresentTargetLocked(st);
                        return false;
                    }
                }
            }

            if (!st.directPresentCmdList)
            {
                if (FAILED(st.directPresentDevice->CreateCommandList(
                        0u,
                        D3D12_COMMAND_LIST_TYPE_DIRECT,
                        st.directPresentCmdAlloc[0],
                        nullptr,
                        __uuidof(ID3D12GraphicsCommandList),
                        reinterpret_cast<void**>(&st.directPresentCmdList))) || !st.directPresentCmdList)
                {
                    releaseDirectNativePresentTargetLocked(st);
                    return false;
                }
                (void)st.directPresentCmdList->Close();
            }

            if (!st.directPresentFence)
            {
                if (FAILED(st.directPresentDevice->CreateFence(
                        0u,
                        D3D12_FENCE_FLAG_NONE,
                        __uuidof(ID3D12Fence),
                        reinterpret_cast<void**>(&st.directPresentFence))) || !st.directPresentFence)
                {
                    releaseDirectNativePresentTargetLocked(st);
                    return false;
                }
                (void)st.directPresentFence->SetName(L"Firedodo_DirectPresentFence");
            }
            if (!st.directPresentFenceEvent)
            {
                st.directPresentFenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                if (!st.directPresentFenceEvent)
                {
                    releaseDirectNativePresentTargetLocked(st);
                    return false;
                }
            }

            if (!st.directPresentTimestampQueryHeap)
            {
                D3D12_QUERY_HEAP_DESC qhDesc = {};
                qhDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
                qhDesc.Count = 3u * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
                qhDesc.NodeMask = 0u;
                (void)st.directPresentDevice->CreateQueryHeap(
                    &qhDesc,
                    __uuidof(ID3D12QueryHeap),
                    reinterpret_cast<void**>(&st.directPresentTimestampQueryHeap));
                if (st.directPresentTimestampQueryHeap)
                {
                    (void)st.directPresentTimestampQueryHeap->SetName(L"Firedodo_TimestampQueryHeap");
                }
            }
            if (!st.directPresentTimestampReadback && st.directPresentTimestampQueryHeap)
            {
                st.directPresentTimestampValidMask = 0u;
                for (U32 tsSlot = 0u; tsSlot < 3u; ++tsSlot)
                {
                    resetDirectNativeTimestampSlotMasks(st, tsSlot);
                }
                D3D12_HEAP_PROPERTIES rbHeap = {};
                rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
                rbHeap.CreationNodeMask = 1u;
                rbHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC rbDesc = {};
                rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rbDesc.Width = 3u * static_cast<UINT64>(FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame) * sizeof(UINT64);
                rbDesc.Height = 1u;
                rbDesc.DepthOrArraySize = 1;
                rbDesc.MipLevels = 1;
                rbDesc.Format = DXGI_FORMAT_UNKNOWN;
                rbDesc.SampleDesc.Count = 1u;
                rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                (void)st.directPresentDevice->CreateCommittedResource(
                    &rbHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &rbDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&st.directPresentTimestampReadback));
                if (st.directPresentTimestampReadback)
                {
                    (void)st.directPresentTimestampReadback->SetName(L"Firedodo_TimestampReadback");
                }
            }
            if (!st.directPresentPipeStatsQueryHeap)
            {
                D3D12_QUERY_HEAP_DESC psDesc = {};
                psDesc.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS;
                psDesc.Count = 3u * FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame;
                psDesc.NodeMask = 0u;
                (void)st.directPresentDevice->CreateQueryHeap(
                    &psDesc,
                    __uuidof(ID3D12QueryHeap),
                    reinterpret_cast<void**>(&st.directPresentPipeStatsQueryHeap));
                if (st.directPresentPipeStatsQueryHeap)
                {
                    (void)st.directPresentPipeStatsQueryHeap->SetName(L"Firedodo_PipeStatsQueryHeap");
                }
            }
            if (!st.directPresentPipeStatsReadback && st.directPresentPipeStatsQueryHeap)
            {
                D3D12_HEAP_PROPERTIES psRbHeap = {};
                psRbHeap.Type = D3D12_HEAP_TYPE_READBACK;
                psRbHeap.CreationNodeMask = 1u;
                psRbHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC psRbDesc = {};
                psRbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                psRbDesc.Width = 3u *
                    static_cast<UINT64>(FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame) *
                    sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS);
                psRbDesc.Height = 1u;
                psRbDesc.DepthOrArraySize = 1;
                psRbDesc.MipLevels = 1;
                psRbDesc.Format = DXGI_FORMAT_UNKNOWN;
                psRbDesc.SampleDesc.Count = 1u;
                psRbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                (void)st.directPresentDevice->CreateCommittedResource(
                    &psRbHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &psRbDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&st.directPresentPipeStatsReadback));
                if (st.directPresentPipeStatsReadback)
                {
                    (void)st.directPresentPipeStatsReadback->SetName(L"Firedodo_PipeStatsReadback");
                }
            }
            if (st.directPresentQueue && st.directPresentGpuTimestampFreq == 0u)
            {
                UINT64 freq = 0u;
                if (SUCCEEDED(st.directPresentQueue->GetTimestampFrequency(&freq)) && freq > 0u)
                {
                    st.directPresentGpuTimestampFreq = freq;
                }
            }

            if (!ensureDirectNativePipelinesLocked(st, fmt, sdrWorldColor, hdrWorldColor, startScreen))
            {
                releaseDirectNativePresentTargetLocked(st);
                return false;
            }

            st.directPresentTargetWidth = width;
            st.directPresentTargetHeight = height;
            firedodoPublishDirectPresentTargetDimsAtomic(width, height);
            st.directPresentWorldRenderWidth = renderW;
            st.directPresentWorldRenderHeight = renderH;
            st.directPresentTargetFormat = static_cast<U32>(baseFmt);
            if (requestedSdrWorldColor)
            {
                LL_INFOS("Firedodo") << "D3D12PbrSdrColorTransfer active=" << sdrWorldColor
                    << " swapFormat=" << static_cast<U32>(fmt)
                    << " resourceFormat=" << static_cast<U32>(texDesc.Format) << LL_ENDL;
            }
        }

        if (!ensureDirectNativePipelinesLocked(st, fmt, sdrWorldColor, hdrWorldColor, startScreen))
        {
            return false;
        }
        if (!st.directPresentWorldStarted)
        {
            warmUpLoginShadersIncrementalLocked(st, 3u);
        }

        slot = static_cast<U32>(st.directPresentFrameSerial % 3u);
        const U64 completedSlotFence = st.directPresentFence
            ? st.directPresentFence->GetCompletedValue() : 0u;
        if (completedSlotFence == UINT64_MAX ||
            (st.directPresentSlotFenceValues[slot] > 0u &&
             completedSlotFence < st.directPresentSlotFenceValues[slot]))
        {
            const auto tWait0 = std::chrono::steady_clock::now();
            const bool completed = waitForDirectNativeFenceLocked(
                st.directPresentFence,
                st.directPresentFenceEvent,
                st.directPresentSlotFenceValues[slot],
                "frame-slot");
            const auto tWait1 = std::chrono::steady_clock::now();
            perf.cpuFenceWaitMs += std::chrono::duration<double, std::milli>(tWait1 - tWait0).count();
            ++perf.cpuFenceWaitCount;
            if (!completed)
            {
                return false;
            }
        }
        for (U32 harvestSlot = 0u; harvestSlot < 3u; ++harvestSlot)
        {
            harvestCompletedGpuBcnReadbacksLocked(st, harvestSlot);
        }
        harvestCompletedGpuMipFeedbackLocked(st);

        if (kept::store().on())
        {
            kept::store().setOtherQueue(ng.sceneComputeQueue);
            if (st.directPresentWorldRenderWidth != renderW || st.directPresentWorldRenderHeight != renderH)
            {
                const auto tSwitch = std::chrono::steady_clock::now();
                if (!switchWorldSizeLocked(st, renderW, renderH, slot, mainDepthClear, fmt))
                {
                    // The next picture rebuilds everything, and after that the world keeps the size the user has chosen.
                    LL_WARNS("Firedodo") << "[D3D12DynRes] the world keeps one size: the change to " << renderW << "x"
                        << renderH << " failed" << LL_ENDL;
                    kept::store().end();
                    sWorldSize.giveUp();
                    st.directPresentWorldRenderWidth = 0u;
                    st.directPresentWorldRenderHeight = 0u;
                    return false;
                }
                if (sWorldSize.changes() <= 40u)
                {
                    LL_INFOS("Firedodo") << "[D3D12DynRes] switched in "
                        << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tSwitch).count()
                        << " ms: surfaces=" << kept::store().latestTouched() << " histories=" << kept::store().latestCarried()
                        << " keptMiB=" << (kept::store().bytes() >> 20u) << " heaps=" << kept::store().memoryAsked() << LL_ENDL;
                }
            }
            else if (st.directPresentFrameSerial % 64u == 0u)
            {
                kept::store().giveBackUnused();
            }
        }

        // Reclaim idle DLSS SR/RR or AMD FSR 3.1 upscale VRAM after 4 consecutive normal world frames
        // (all 3 in-flight GPU frame slots have completed their fences above) so switching between
        // NVIDIA DLSS and AMD FSR never leaves 1+ GB of dead upscaler VRAM resident.
        static bool sLastWorldFrameEvaluatedDlssSr = false;
        if (!zeroGlStartupOrDisconnected && st.directPresentWorldStarted &&
            !frameSnapshotFlag && !frameCubeSnapshotFlag && swapChainBackBuffer != nullptr)
        {
            static U32 sIdleDlssSrFrames = 0u;
            static U32 sIdleDlssRrFrames = 0u;
            static U32 sIdleFsr3UpscaleFrames = 0u;

            // Reset the RR runtime fallback latch when DXR, RR, or DLSS is turned off, OR once an
            // armed transient Streamline RR retry cooldown has elapsed so RR recovers automatically.
            if (!pktSettings.renderDirectXRaytracing ||
                !pktSettings.renderDlssRayReconstruction ||
                !dlssPreparedThisFrame ||
                pktSettings.renderDlssMode == 0u ||
                (ng.dlssRrFallbackToHandDenoise &&
                 firedodo_streamline::hasDlssRrPendingRetryReady()))
            {
                ng.dlssRrFallbackToHandDenoise = false;
            }
            const bool dlssRrWanted =
                dlssPreparedThisFrame &&
                pktSettings.renderDirectXRaytracing &&
                pktSettings.renderDlssRayReconstruction &&
                firedodoIsStagedDlssRrRuntimeAvailable() &&
                !ng.dlssRrFallbackToHandDenoise;
            // Never free DLSS SR while the previous frame actually fell back to SR; otherwise SR is
            // destroyed and recreated from scratch every frame (40+ ms CPU stall in slEvaluateFeature).
            const bool dlssSrWanted =
                dlssPreparedThisFrame && (!dlssRrWanted || sLastWorldFrameEvaluatedDlssSr);

            sIdleDlssSrFrames = dlssSrWanted ? 0u : (sIdleDlssSrFrames + 1u);
            sIdleDlssRrFrames = dlssRrWanted ? 0u : (sIdleDlssRrFrames + 1u);
            sIdleFsr3UpscaleFrames = fsr3PreparedThisFrame ? 0u : (sIdleFsr3UpscaleFrames + 1u);

            if (sIdleDlssSrFrames >= 4u && firedodo_streamline::hasAllocatedDlssSrResources())
            {
                firedodo_streamline::disableDlssSr(true);
                LL_INFOS("Firedodo") << "[VRAM] Released idle NVIDIA DLSS SR resources." << LL_ENDL;
            }
            if (sIdleDlssRrFrames >= 4u && firedodo_streamline::hasAllocatedDlssRrResources())
            {
                firedodo_streamline::disableDlssRr(true);
                LL_INFOS("Firedodo") << "[VRAM] Released idle NVIDIA DLSS RR resources." << LL_ENDL;
            }
            if (sIdleFsr3UpscaleFrames >= 4u && firedodo_fsr3::hasUpscaleContext())
            {
                firedodo_fsr3::destroyUpscaleContext();
                LL_INFOS("Firedodo") << "[VRAM] Released idle AMD FSR 3.1 upscale context." << LL_ENDL;
            }

            // Automatic GDDR6X residency recovery after DXR ON -> OFF, post-teleport old-region
            // texture drain, or transient >=95% VRAM spike recovery so WDDM never leaves core
            // render targets / shadow maps / G-buffers / FSR 3.1 trapped in System RAM over PCIe.
            static bool sDxrEverActiveSinceRecovery = false;
            static U32 sDxrOffSettleFrames = 0u;
            static U64 sLastTeleportRecoveredCutoff = 0u;
            static bool sSawSevereVramSpike = false;
            static U32 sPostSpikeCalmFrames = 0u;
            static U64 sLastSpikeRecoveryFrame = 0u;

            const U64 curViewerFrameRec = activeViewerFrameCount64();
            const U64 dxrVramNow = firedodoQueryDxrGpuVramBytes();
            const bool dxrActiveNow =
                pktSettings.renderDirectXRaytracing || (dxrVramNow > (16ULL * 1024ULL * 1024ULL));
            const U64 dxgiBudgetNow = st.lastMemoryStats.dxgiLocalBudgetBytes;
            const U64 dxgiUsageNow = st.lastMemoryStats.dxgiLocalUsageBytes;
            const U32 vramGovLevelNow =
                sUnifiedVramGovernorAtomics.level.load(std::memory_order_relaxed);
            const bool vramGovDemoteNow =
                (sUnifiedVramGovernorAtomics.nonLocalDemote.load(std::memory_order_relaxed) != 0u);
            if (dxgiBudgetNow > 0u)
            {
                const U64 spikeTriggerPct = dxrActiveNow ? 90u : 93u;
                const U64 calmRecoverPct = dxrActiveNow ? 86u : 88u;
                if (dxgiUsageNow >= (dxgiBudgetNow * spikeTriggerPct) / 100u ||
                    vramGovLevelNow >= static_cast<U32>(firedodo_d3d12_vram_governor::VramGovernorLevel::Critical) ||
                    vramGovDemoteNow)
                {
                    sSawSevereVramSpike = true;
                    sPostSpikeCalmFrames = 0u;
                }
                else if (sSawSevereVramSpike &&
                         dxgiUsageNow <= (dxgiBudgetNow * calmRecoverPct) / 100u &&
                         vramGovLevelNow <= static_cast<U32>(firedodo_d3d12_vram_governor::VramGovernorLevel::Elevated))
                {
                    ++sPostSpikeCalmFrames;
                }
                else
                {
                    sPostSpikeCalmFrames = 0u;
                }
            }

            if (dxrActiveNow)
            {
                sDxrEverActiveSinceRecovery = true;
                sDxrOffSettleFrames = 0u;
            }
            else if (sDxrEverActiveSinceRecovery)
            {
                ++sDxrOffSettleFrames;
            }

            const U64 completedTpCutoff =
                sTeleportWorldTexDrainCompletedCutoff.load(std::memory_order_acquire);
            const U64 completedTpFrame =
                sTeleportWorldTexDrainCompletedFrame.load(std::memory_order_relaxed);
            const U64 completedTpBytes =
                sTeleportWorldTexDrainCompletedBytes.load(std::memory_order_relaxed);
            const bool teleportRecoveryReady =
                (completedTpCutoff != 0u) &&
                (completedTpCutoff != sLastTeleportRecoveredCutoff) &&
                (curViewerFrameRec >= completedTpFrame + 8u);

            const bool dxrOffRecoveryReady =
                !dxrActiveNow && sDxrEverActiveSinceRecovery && (sDxrOffSettleFrames >= 4u);
            const bool spikeRecoveryReady =
                sSawSevereVramSpike &&
                (sPostSpikeCalmFrames >= 30u) &&
                (curViewerFrameRec >= sLastSpikeRecoveryFrame + 900u);

            if (dxrOffRecoveryReady)
            {
                sDxrEverActiveSinceRecovery = false;
                sDxrOffSettleFrames = 0u;
                sSawSevereVramSpike = false;
                sPostSpikeCalmFrames = 0u;
                sLastSpikeRecoveryFrame = curViewerFrameRec;
                (void)recoverDirectNativeRenderTargetResidencyLocked(
                    st, "dxr-off-residency-recovery", true);
            }
            else if (teleportRecoveryReady)
            {
                sLastTeleportRecoveredCutoff = completedTpCutoff;
                if (completedTpBytes >= (256ULL * 1024ULL * 1024ULL) || sSawSevereVramSpike)
                {
                    sSawSevereVramSpike = false;
                    sPostSpikeCalmFrames = 0u;
                    sLastSpikeRecoveryFrame = curViewerFrameRec;
                    (void)recoverDirectNativeRenderTargetResidencyLocked(
                        st, "post-teleport-residency-recovery", !dxrActiveNow);
                }
            }
            else if (spikeRecoveryReady)
            {
                sSawSevereVramSpike = false;
                sPostSpikeCalmFrames = 0u;
                sLastSpikeRecoveryFrame = curViewerFrameRec;
                (void)recoverDirectNativeRenderTargetResidencyLocked(
                    st, "post-vram-spike-recovery", !dxrActiveNow);
            }
        }

        // Wave 1A Etapp 2.1 + Wave C Etapp 5.1A + R78 (B17): Compute active DLSS/DLAA (-0.35f),
        // AMD FSR 3.1 (-0.50f Native AA / log2(ratio) - 1.0f per AMD FidelityFX spec), or
        // Native TAA/TAAU negative MipLODBias and update ONLY the completed frame slot's bindless
        // sampler bank [slot * 16 .. slot * 16 + 15] so in-flight frames never observe descriptor mutation.
        const bool upscalerPrepared = dlssPreparedThisFrame || fsr3PreparedThisFrame;
        const bool dlaaActiveThisFrame = upscalerPrepared && renderW > 0u && renderW == width && renderH == height;
        const float dlssMipBias = dlaaActiveThisFrame
            ? (fsr3PreparedThisFrame ? -0.50f : -0.35f)
            : ((upscalerPrepared && renderW > 0u && renderW < width)
                   ? std::clamp(
                         std::log2(static_cast<float>(renderW) / static_cast<float>(width)) -
                             (fsr3PreparedThisFrame ? 1.0f : 0.5f),
                         -3.0f,
                         0.0f)
                   : ((nativeTaaActiveThisFrame && renderW > 0u && width > 0u)
                          ? std::clamp(std::log2(static_cast<float>(renderW) / static_cast<float>(width)) - 0.3f, -3.0f, 0.0f)
                          : 0.0f));
        const U32 activeSamplerBankIdx = slot % kDirectNativeSamplerBankCount;
        activeSamplerBankBase = activeSamplerBankIdx * kDirectNativeSamplerBankDescriptors;
        {
            auto& ngSamp = nextGenState();
            if (ngSamp.bindlessSamplerHeap != nullptr)
            {
                if (std::fabs(ngSamp.bindlessSamplerBankMipBias[activeSamplerBankIdx] - dlssMipBias) > 1e-5f)
                {
                    writeDirectNativeBindlessSamplerBank(
                        st.directPresentDevice,
                        ngSamp.bindlessSamplerHeap,
                        activeSamplerBankIdx,
                        dlssMipBias);
                    ngSamp.bindlessSamplerBankMipBias[activeSamplerBankIdx] = dlssMipBias;
                }
                D3D12_GPU_DESCRIPTOR_HANDLE bankGpu =
                    ngSamp.bindlessSamplerHeap->GetGPUDescriptorHandleForHeapStart();
                bankGpu.ptr += static_cast<UINT64>(activeSamplerBankBase) *
                    st.directPresentDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
                ngSamp.activeSamplerBankGpuHandlePtr.store(bankGpu.ptr, std::memory_order_relaxed);
            }
            ngSamp.activeDlssMipBias.store(dlssMipBias, std::memory_order_relaxed);
            ngSamp.activeSamplerBankIndex.store(activeSamplerBankIdx, std::memory_order_relaxed);
            ngSamp.wave3cDlaaActiveLastFrame.store(dlaaActiveThisFrame ? 1u : 0u, std::memory_order_relaxed);
        }

        auto& ngCompletedCluster = nextGenState();
        const bool completedClusterDispatchedOnSlot =
            ngCompletedCluster.clusterStatsSlotFenceValues[slot] > 0u &&
            st.directPresentSlotFenceValues[slot] >= ngCompletedCluster.clusterStatsSlotFenceValues[slot];

        // Read back GPU timestamps from the completed frame slot (3 frames ago, guaranteed complete above)
        UINT64 completedDirectStartTick = 0u;
        UINT64 completedDirectEndTick = 0u;
        const U32 completedSlotSkinVerts = (slot < 3u) ? st.directPresentSlotSkinVerts[slot] : 0u;
        if (st.directPresentTimestampReadback &&
            st.directPresentGpuTimestampFreq > 0u &&
            st.directPresentSlotFenceValues[slot] > 0u &&
            (st.directPresentTimestampValidMask & (1u << slot)) != 0u)
        {
            constexpr std::size_t kTsStride = FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
            const std::size_t byteOffset = static_cast<std::size_t>(slot) * kTsStride * sizeof(UINT64);
            const D3D12_RANGE readRange = {byteOffset, byteOffset + kTsStride * sizeof(UINT64)};
            void* mappedTs = nullptr;
            if (SUCCEEDED(st.directPresentTimestampReadback->Map(0u, &readRange, &mappedTs)) && mappedTs)
            {
                const auto* ts = reinterpret_cast<const UINT64*>(static_cast<const std::uint8_t*>(mappedTs) + byteOffset);
                const U32 slotTsMask = st.directPresentTimestampResolvedMasks[slot];
                auto tsValid = [&](U32 idx) noexcept -> bool {
                    return idx < FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame &&
                           (slotTsMask & (1u << idx)) != 0u;
                };
                const double invFreqMs = 1000.0 / static_cast<double>(st.directPresentGpuTimestampFreq);
                auto tsDiffMs = [&](U32 endIdx, U32 startIdx) noexcept -> double {
                    if (!tsValid(endIdx) || !tsValid(startIdx)) return 0.0;
                    const UINT64 a = ts[endIdx];
                    const UINT64 b = ts[startIdx];
                    return (a >= b && b > 0u) ? (static_cast<double>(a - b) * invFreqMs) : 0.0;
                };
                if (tsValid(5u) && tsValid(0u) && ts[5] >= ts[0] && ts[0] > 0u)
                {
                    completedDirectStartTick = ts[0];
                    completedDirectEndTick = ts[5];
                    perf.gpuTotalFrameMs = static_cast<double>(ts[5] - ts[0]) * invFreqMs;
                    sWorldSize.finished(slot, perf.gpuTotalFrameMs);
                    perf.gpuCopyUploadMs = tsDiffMs(1u, 0u);
                    perf.gpuShadowPassMs = tsValid(15u) ? tsDiffMs(15u, 1u) : tsDiffMs(2u, 1u);
                    perf.gpuPlanarMirrorMs = tsValid(15u) ? tsDiffMs(2u, 15u) : 0.0;
                    perf.gpuOpaquePassMs = tsDiffMs(3u, 2u);
                    perf.gpuAlphaPassMs  = tsDiffMs(4u, 3u);
                    perf.gpuAlphaPrepMs  = tsValid(27u) ? tsDiffMs(27u, 3u) : 0.0;
                    perf.gpuAlphaDrawMs  = tsValid(27u) ? tsDiffMs(4u, 27u) : perf.gpuAlphaPassMs;
                    perf.gpuAlphaPpllFirstMs = tsDiffMs(29u, 28u);
                    perf.gpuPrepassMs    = tsDiffMs(8u, 2u);
                    perf.gpuHiZCullMs    = tsDiffMs(9u, 8u);
                    perf.gpuGtaoMs       = tsDiffMs(10u, 9u);
                    perf.gpuOpaqueLitMs  = tsDiffMs(11u, 10u);
                    perf.gpuOpaqueLitPureMs = tsDiffMs(13u, 10u);
                    perf.gpuOpaqueLitMaskMs = tsDiffMs(14u, 13u);
                    perf.gpuOpaqueLitSkyMs  = tsDiffMs(11u, 14u);
                    perf.gpuWaterMs      = tsDiffMs(12u, 11u);
                    perf.gpuEpilogueMs   = tsDiffMs(5u, 4u);
                    perf.gpuEpiloguePostMs = tsDiffMs(5u, 30u);
                    perf.gpuSkinGfxMs    = tsDiffMs(17u, 16u);
                    perf.gpuImpostorBakeMs = tsDiffMs(19u, 18u);
                    perf.gpuDxrDenoiseMs = tsDiffMs(21u, 20u);
                    perf.gpuDxrHandDenoiseMs = tsDiffMs(25u, 24u);
                    perf.gpuDxrCompositeMs = tsDiffMs(21u, 26u);
                    const double dlssGpuMs = tsDiffMs(23u, 22u);
                    if (slot < 3u && st.directPresentSlotDlssWasRr[slot])
                    {
                        perf.gpuDlssRrMs = dlssGpuMs;
                        perf.gpuDlssSrMs = 0.0;
                    }
                    else
                    {
                        perf.gpuDlssRrMs = 0.0;
                        perf.gpuDlssSrMs = dlssGpuMs;
                    }
                }
                if (completedClusterDispatchedOnSlot && tsValid(7u) && tsValid(6u) && ts[7] >= ts[6] && ts[6] > 0u)
                {
                    perf.gpuClusterBuildMs = static_cast<double>(ts[7] - ts[6]) * invFreqMs;
                }
                const D3D12_RANGE emptyWrite = {0u, 0u};
                st.directPresentTimestampReadback->Unmap(0u, &emptyWrite);
            }
        }
        sWorldSize.begins(slot);
        // Paket A (ARCH C10): refresh queue clock calibrations periodically & read back compute/copy timestamps.
        {
            auto& ngTs = nextGenState();
            const bool periodicCalRefresh = ((st.directPresentFrameSerial % 300u) == 0u);
            if (st.directPresentQueue && st.directPresentGpuTimestampFreq > 0u &&
                (!ngTs.directClockCal.valid || periodicCalRefresh))
            {
                ngTs.directClockCal = firedodo_d3d12_caps::sampleQueueClockCalibration(
                    st.directPresentQueue, st.directPresentGpuTimestampFreq);
            }
            if (ngTs.sceneComputeQueue && ngTs.sceneComputeTsFreq > 0u &&
                (!ngTs.sceneComputeClockCal.valid || periodicCalRefresh))
            {
                ngTs.sceneComputeClockCal = firedodo_d3d12_caps::sampleQueueClockCalibration(
                    ngTs.sceneComputeQueue, ngTs.sceneComputeTsFreq);
            }
            if (ngTs.copyQueue && ngTs.copyTsFreq > 0u &&
                (!ngTs.copyClockCal.valid || periodicCalRefresh))
            {
                ngTs.copyClockCal = firedodo_d3d12_caps::sampleQueueClockCalibration(
                    ngTs.copyQueue, ngTs.copyTsFreq);
            }
            perf.gpuClockCalibrationValid = ngTs.directClockCal.valid && ngTs.sceneComputeClockCal.valid;
            perf.gpuCopyClockCalibrationValid = ngTs.directClockCal.valid && ngTs.copyClockCal.valid;

            double directStartCpuMs = 0.0;
            double directEndCpuMs = 0.0;
            const bool haveDirectCalWindow =
                ngTs.directClockCal.valid &&
                completedDirectStartTick > 0u &&
                completedDirectEndTick >= completedDirectStartTick &&
                firedodo_d3d12_caps::gpuTickToCpuTimelineMs(completedDirectStartTick, ngTs.directClockCal, directStartCpuMs) &&
                firedodo_d3d12_caps::gpuTickToCpuTimelineMs(completedDirectEndTick, ngTs.directClockCal, directEndCpuMs);

            if (ngTs.sceneComputeTsReadback &&
                ngTs.sceneComputeTsFreq > 0u &&
                ngTs.sceneComputeTsValidMask[slot] != 0u &&
                ngTs.sceneComputeFence != nullptr)
            {
                const U64 needFence = std::max(
                    ngTs.sceneComputeSlotFenceValues[slot],
                    ngTs.sceneComputeEpilogueSlotFenceValues[slot]);
                if (needFence > 0u && ngTs.sceneComputeFence->GetCompletedValue() >= needFence)
                {
                    constexpr std::size_t kCompStride = DirectNativeNextGenState::kSceneComputeTsSlotsPerFrame;
                    const std::size_t byteOffset = static_cast<std::size_t>(slot) * kCompStride * sizeof(UINT64);
                    const D3D12_RANGE rr = {byteOffset, byteOffset + kCompStride * sizeof(UINT64)};
                    void* mapped = nullptr;
                    if (SUCCEEDED(ngTs.sceneComputeTsReadback->Map(0u, &rr, &mapped)) && mapped)
                    {
                        const auto* cts = reinterpret_cast<const UINT64*>(
                            static_cast<const std::uint8_t*>(mapped) + byteOffset);
                        const double invCompMs = 1000.0 / static_cast<double>(ngTs.sceneComputeTsFreq);
                        const U8 vm = ngTs.sceneComputeTsValidMask[slot];
                        double overlapMs = 0.0;
                        if ((vm & 1u) != 0u && cts[1] >= cts[0] && cts[0] > 0u)
                        {
                            perf.gpuAsyncComputePreGfxMs = static_cast<double>(cts[1] - cts[0]) * invCompMs;
                            if (haveDirectCalWindow)
                            {
                                double cs0 = 0.0, cs1 = 0.0;
                                if (firedodo_d3d12_caps::gpuTickToCpuTimelineMs(cts[0], ngTs.sceneComputeClockCal, cs0) &&
                                    firedodo_d3d12_caps::gpuTickToCpuTimelineMs(cts[1], ngTs.sceneComputeClockCal, cs1))
                                {
                                    overlapMs += firedodo_d3d12_caps::computeTimelineOverlapMs(
                                        directStartCpuMs, directEndCpuMs, cs0, cs1);
                                }
                            }
                        }
                        if ((vm & 2u) != 0u && cts[3] >= cts[2] && cts[2] > 0u)
                        {
                            perf.gpuAsyncComputeEpilogueMs = static_cast<double>(cts[3] - cts[2]) * invCompMs;
                            if (haveDirectCalWindow)
                            {
                                double cs0 = 0.0, cs1 = 0.0;
                                if (firedodo_d3d12_caps::gpuTickToCpuTimelineMs(cts[2], ngTs.sceneComputeClockCal, cs0) &&
                                    firedodo_d3d12_caps::gpuTickToCpuTimelineMs(cts[3], ngTs.sceneComputeClockCal, cs1))
                                {
                                    overlapMs += firedodo_d3d12_caps::computeTimelineOverlapMs(
                                        directStartCpuMs, directEndCpuMs, cs0, cs1);
                                }
                            }
                        }
                        perf.gpuAsyncComputeDirectOverlapMs = overlapMs;
                        const D3D12_RANGE ew = {0u, 0u};
                        ngTs.sceneComputeTsReadback->Unmap(0u, &ew);
                    }
                    ngTs.sceneComputeTsValidMask[slot] = 0u;
                }
            }

            if (ngTs.copyTsReadback &&
                ngTs.copyTsFreq > 0u &&
                ngTs.copyTsValidMask[slot] != 0u &&
                ngTs.copyFence != nullptr &&
                ngTs.copySlotFenceValues[slot] > 0u &&
                ngTs.copyFence->GetCompletedValue() >= ngTs.copySlotFenceValues[slot])
            {
                constexpr std::size_t kCopyStride = DirectNativeNextGenState::kCopyTsSlotsPerFrame;
                const std::size_t byteOffset = static_cast<std::size_t>(slot) * kCopyStride * sizeof(UINT64);
                const D3D12_RANGE rr = {byteOffset, byteOffset + kCopyStride * sizeof(UINT64)};
                void* mapped = nullptr;
                if (SUCCEEDED(ngTs.copyTsReadback->Map(0u, &rr, &mapped)) && mapped)
                {
                    const auto* kts = reinterpret_cast<const UINT64*>(
                        static_cast<const std::uint8_t*>(mapped) + byteOffset);
                    if (kts[1] >= kts[0] && kts[0] > 0u)
                    {
                        perf.gpuAsyncCopyQueueMs =
                            static_cast<double>(kts[1] - kts[0]) *
                            (1000.0 / static_cast<double>(ngTs.copyTsFreq));
                        if (haveDirectCalWindow && perf.gpuCopyClockCalibrationValid)
                        {
                            double cpy0 = 0.0, cpy1 = 0.0;
                            if (firedodo_d3d12_caps::gpuTickToCpuTimelineMs(kts[0], ngTs.copyClockCal, cpy0) &&
                                firedodo_d3d12_caps::gpuTickToCpuTimelineMs(kts[1], ngTs.copyClockCal, cpy1))
                            {
                                perf.gpuAsyncCopyDirectOverlapMs =
                                    firedodo_d3d12_caps::computeTimelineOverlapMs(
                                        directStartCpuMs, directEndCpuMs, cpy0, cpy1);
                            }
                        }
                    }
                    const D3D12_RANGE ew = {0u, 0u};
                    ngTs.copyTsReadback->Unmap(0u, &ew);
                }
                ngTs.copyTsValidMask[slot] = 0u;
            }
        }
        resetDirectNativeTimestampSlotMasks(st, slot);
        firedodoQueryLastDxrGpuTimesMs(&perf.gpuDxrAsMs, &perf.gpuDxrTraceMs, &perf.gpuDxrRestirMs);
        firedodoQueryLastDxrSubGpuTimesMs(&perf.gpuDxrRadCacheMs, &perf.gpuDxrWaterRtMs, &perf.gpuDxrRestirGiMs);
        // Wildfire R156 (PT Steg 6): Update adaptive Path Tracing quality tier (0..3) once per frame
        // BEFORE opaque light upload, DXR scene harvest, and raytracing dispatch so raster & DXR agree 1:1.
        // Skip snapshot frames so offscreen multi-pass PT snapshot capture never skews live Auto tier EMA.
        if (!frameSnapshotFlag && !frameCubeSnapshotFlag)
        {
            static thread_local std::vector<U32> sFrameRiggedAvatarIds;
            sFrameRiggedAvatarIds.clear();
            U32 lastAvId = 0u;
            for (const auto& d : pktSceneDraws)
            {
                if (d.riggedAvatarId != 0u && !d.isHudAttachment && d.riggedAvatarId != lastAvId)
                {
                    lastAvId = d.riggedAvatarId;
                    if (std::find(sFrameRiggedAvatarIds.begin(), sFrameRiggedAvatarIds.end(), lastAvId) ==
                        sFrameRiggedAvatarIds.end())
                    {
                        sFrameRiggedAvatarIds.push_back(lastAvId);
                    }
                }
            }
            const double lastDxrBaseMs =
                std::max(0.0, perf.gpuDxrAsMs) +
                std::max(0.0, perf.gpuDxrTraceMs) +
                std::max(0.0, perf.gpuDxrRestirMs) +
                std::max(0.0, perf.gpuDxrRestirGiMs);
            // I10: Count only incremental RR-minus-SR cost (not full RR time, since raster also pays SR),
            // track denoise-only vs RR separately, and feed full GPU frame time to QualityTierController.
            static double sObservedDlssSrBaselineMs = 1.4;
            const bool rrTimedLastFrame = (perf.gpuDlssRrMs > 0.01);
            if (!rrTimedLastFrame && perf.gpuDlssSrMs > 0.1 && perf.gpuDlssSrMs < 10.0)
            {
                sObservedDlssSrBaselineMs = sObservedDlssSrBaselineMs * 0.90 + perf.gpuDlssSrMs * 0.10;
            }
            const double rrIncrementalMs = rrTimedLastFrame
                ? std::max(0.0, perf.gpuDlssRrMs - sObservedDlssSrBaselineMs)
                : 0.0;
            const double lastDxrOverheadMs =
                std::max(0.0, perf.gpuDxrDenoiseMs) + rrIncrementalMs;
            const double lastDxrTotalMs = lastDxrBaseMs + lastDxrOverheadMs;
            const bool includesDxrOverhead = (lastDxrOverheadMs > 0.01);
            const double lastFrameTotalGpuMs = std::max(0.0, perf.gpuTotalFrameMs);
            // Wildfire R158: Detect region arrival / large teleport before updating the DXR quality tier
            // so Auto mode immediately enters Tier 1 (Hybrid RT Only) during club streaming warmup.
            static U32 sDxrTeleportWarmupFramesRemaining = 0u;
            static U32 sDxrTeleportBlasBurstFramesRemaining = 0u;
            bool teleportDetectedNow = false;
            if (st.directPresentWorldStarted)
            {
                const bool regionChangedEarly =
                    (sLastObservedWorldRegion != 0u) &&
                    (pktLocalProbeSceneRegion != 0u) &&
                    (pktLocalProbeSceneRegion != sLastObservedWorldRegion);
                float earlyShiftX = 0.0f;
                float earlyShiftY = 0.0f;
                const bool seamlessCrossingEarly =
                    regionChangedEarly &&
                    sHasObservedWorldCameraOrigin &&
                    isSeamlessRegionCrossing(
                        sLastObservedWorldRegion,
                        pktLocalProbeSceneRegion,
                        sLastObservedWorldCameraOrigin,
                        pktCamOrigin,
                        earlyShiftX,
                        earlyShiftY);
                bool largeJumpEarly = false;
                if (sHasObservedWorldCameraOrigin && !seamlessCrossingEarly)
                {
                    const float jdx = pktCamOrigin[0] - sLastObservedWorldCameraOrigin[0];
                    const float jdy = pktCamOrigin[1] - sLastObservedWorldCameraOrigin[1];
                    const float jdz = pktCamOrigin[2] - sLastObservedWorldCameraOrigin[2];
                    if (std::isfinite(jdx) && std::isfinite(jdy) && std::isfinite(jdz))
                    {
                        largeJumpEarly = ((jdx * jdx + jdy * jdy + jdz * jdz) >= (128.0f * 128.0f));
                    }
                }
                if ((regionChangedEarly && !seamlessCrossingEarly) || largeJumpEarly)
                {
                    teleportDetectedNow = true;
                    sDxrTeleportWarmupFramesRemaining = 240u;
                    sDxrTeleportBlasBurstFramesRemaining = 30u;
                }
            }
            else
            {
                sDxrTeleportWarmupFramesRemaining = 0u;
                sDxrTeleportBlasBurstFramesRemaining = 0u;
            }
            const bool dxrTeleportWarmupActive = teleportDetectedNow || (sDxrTeleportWarmupFramesRemaining > 0u);
            const bool dxrTeleportBlasBurstActive = teleportDetectedNow || (sDxrTeleportBlasBurstFramesRemaining > 0u);
            firedodoSetDxrTeleportBlasBurstActive(dxrTeleportBlasBurstActive);
            if (!teleportDetectedNow && sDxrTeleportWarmupFramesRemaining > 0u)
            {
                --sDxrTeleportWarmupFramesRemaining;
            }
            if (!teleportDetectedNow && sDxrTeleportBlasBurstFramesRemaining > 0u)
            {
                --sDxrTeleportBlasBurstFramesRemaining;
            }
            // Wildfire R159: Peak-hold the club avatar count over ~240 frames (decaying smoothly only
            // after sustained absence, reset immediately on teleport) so rotating the camera away from
            // a 60-avatar dance floor for a few seconds does not oscillate between Tier 1 and Tier 2.
            static U32 sDxrCrowdPeakAvatars = 0u;
            static U32 sDxrCrowdPeakHoldFrames = 0u;
            const U32 rawFrameAvatars = static_cast<U32>(sFrameRiggedAvatarIds.size());
            if (teleportDetectedNow || !st.directPresentWorldStarted || !sHasObservedWorldCameraOrigin)
            {
                sDxrCrowdPeakAvatars = rawFrameAvatars;
                sDxrCrowdPeakHoldFrames = (rawFrameAvatars > 0u) ? 240u : 0u;
            }
            else if (rawFrameAvatars >= sDxrCrowdPeakAvatars)
            {
                sDxrCrowdPeakAvatars = rawFrameAvatars;
                sDxrCrowdPeakHoldFrames = 240u;
            }
            else if (sDxrCrowdPeakHoldFrames > 0u)
            {
                --sDxrCrowdPeakHoldFrames;
            }
            else if (sDxrCrowdPeakAvatars > rawFrameAvatars)
            {
                --sDxrCrowdPeakAvatars;
            }
            const std::uint32_t effectiveCrowdAvatars = std::max(rawFrameAvatars, sDxrCrowdPeakAvatars);
            firedodoUpdateDxrQualityTierForFrame(
                pktSettings.renderDxrPathTracingQuality,
                pktSettings.renderDirectXRaytracing && FiredodoRenderBridge::getInstance().isDXREnabled(),
                firedodoIsNativeRtxBudgetSuppressed(),
                pktSettings.renderDxrRestirDi && firedodoQueryDirectNativeDxrRestirDiEnabled(),
                pktSettings.renderRtxIndirectLighting && pktSettings.renderDxrMultiBounceGi &&
                    firedodoQueryDirectNativeDxrMultiBounceGiEnabled(),
                lastDxrTotalMs,
                effectiveCrowdAvatars,
                firedodoIsNativePtVramSoftPressure(),
                dxrTeleportWarmupActive,
                includesDxrOverhead,
                lastFrameTotalGpuMs,
                rrTimedLastFrame,
                pktSettings.renderDxrAutoReduceQuality);
        }
        // Round 46: read back completed sparse pipeline statistics (3 frames after capture, fence done).
        if (st.directPresentPipeStatsReadback &&
            st.directPresentSlotFenceValues[slot] > 0u &&
            st.directPresentPipeStatsResolvedMasks[slot] != 0u)
        {
            constexpr std::size_t kPsStride = FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame;
            const std::size_t byteOffset =
                static_cast<std::size_t>(slot) * kPsStride * sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS);
            const D3D12_RANGE readRange = {
                byteOffset,
                byteOffset + kPsStride * sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS)};
            void* mappedPs = nullptr;
            if (SUCCEEDED(st.directPresentPipeStatsReadback->Map(0u, &readRange, &mappedPs)) && mappedPs)
            {
                const auto* ps = reinterpret_cast<const D3D12_QUERY_DATA_PIPELINE_STATISTICS*>(
                    static_cast<const std::uint8_t*>(mappedPs) + byteOffset);
                const U32 resMask = st.directPresentPipeStatsResolvedMasks[slot];
                for (U32 qi = 0u; qi < kPsStride; ++qi)
                {
                    if ((resMask & (1u << qi)) != 0u)
                    {
                        st.lastPipeStats[qi] = ps[qi];
                    }
                }
                st.lastPipeStatsMask = resMask;
                const D3D12_RANGE emptyWrite = {0u, 0u};
                st.directPresentPipeStatsReadback->Unmap(0u, &emptyWrite);
            }
        }
        st.directPresentPipeStatsWrittenMasks[slot].store(0u, std::memory_order_relaxed);
        st.directPresentPipeStatsResolvedMasks[slot] = 0u;
        st.directPresentPipeStatsCaptureThisFrame =
            st.directPresentPipeStatsQueryHeap != nullptr &&
            st.directPresentPipeStatsReadback != nullptr &&
            ((((st.directPresentFrameSerial + 3u) % 300u) == 0u) || st.directPresentFrameSerial == 27u);
        {
            U64 gpuBits = 0u;
            U64 rasterGpuBits = 0u;
            U64 harvBits = 0u;
            U64 avHarvBits = 0u;
            const double gpuVal = perf.gpuTotalFrameMs;
            const double rasterGpuVal =
                std::max(0.0, perf.gpuCopyUploadMs) +
                std::max(0.0, perf.gpuShadowPassMs) +
                std::max(0.0, perf.gpuPlanarMirrorMs) +
                std::max(0.0, perf.gpuOpaquePassMs) +
                std::max(0.0, perf.gpuAlphaPassMs);
            const double harvVal = perf.cpuSceneHarvestMs;
            const double avHarvVal = perf.cpuStep2bAvatarMs;
            std::memcpy(&gpuBits, &gpuVal, sizeof(gpuBits));
            std::memcpy(&rasterGpuBits, &rasterGpuVal, sizeof(rasterGpuBits));
            std::memcpy(&harvBits, &harvVal, sizeof(harvBits));
            std::memcpy(&avHarvBits, &avHarvVal, sizeof(avHarvBits));
            st.lastGpuTotalFrameMsBits.store(gpuBits, std::memory_order_relaxed);
            st.lastGpuRasterFrameMsBits.store(rasterGpuBits, std::memory_order_relaxed);
            st.lastCpuHarvestMsBits.store(harvBits, std::memory_order_relaxed);
            st.lastCpuAvatarHarvestMsBits.store(avHarvBits, std::memory_order_relaxed);
        }
        pollRiggedCompactGpuTimestampsLocked(st);
        if (completedClusterDispatchedOnSlot && ngCompletedCluster.clusterStatsReadback[slot])
        {
            const D3D12_RANGE statsRange = {0u, 16u};
            void* mappedStats = nullptr;
            if (SUCCEEDED(ngCompletedCluster.clusterStatsReadback[slot]->Map(0u, &statsRange, &mappedStats)) && mappedStats)
            {
                const auto* cs = reinterpret_cast<const U32*>(mappedStats);
                const U32 nonEmpty = cs[1];
                const U32 totalRefs = cs[2];
                const U32 maxPerCluster = cs[3];
                const D3D12_RANGE emptyWrite = {0u, 0u};
                ngCompletedCluster.clusterStatsReadback[slot]->Unmap(0u, &emptyWrite);
                ngCompletedCluster.wave3cClusterNonEmptyLastFrame.store(nonEmpty, std::memory_order_relaxed);
                ngCompletedCluster.wave3cClusterTotalRefsLastFrame.store(totalRefs, std::memory_order_relaxed);
                ngCompletedCluster.wave3cClusterMaxPerClusterLastFrame.store(maxPerCluster, std::memory_order_relaxed);
                perf.clusteredNonEmptyCount = nonEmpty;
                perf.clusteredTotalLightRefs = totalRefs;
                perf.clusteredMaxPerCluster = maxPerCluster;
            }
            ngCompletedCluster.clusterStatsSlotFenceValues[slot] = 0u;
        }

        sNativeDeviceLiveForDeferredRelease.store(
            st.directPresentDevice != nullptr, std::memory_order_release);
        sLatestKnownFenceTargetAtomic.store(
            st.directPresentFenceValue + 1u, std::memory_order_release);
        textureSlabAllocator().noteFrameSerial(st.directPresentFrameSerial);

        U64 completedFenceVal = 0u;
        if (st.directPresentFence)
        {
            completedFenceVal = st.directPresentFence->GetCompletedValue();
            retireDirectNativeDeferredResourcesLocked(st, completedFenceVal);
            retireNativeD3D12UiEngineCompletedResources(completedFenceVal);
            const bool ramSeverePressure = isSystemRamUnderSeverePressure60FrameCached();
            if ((st.directPresentFrameSerial % 60u) == 0u || st.worldTexResidencyPressure != 0u ||
                (ramSeverePressure && (st.directPresentFrameSerial % 15u) == 0u))
            {
                (void)firedodoTrimEmptyD3D12TextureSlabs();
            }
            if ((st.directPresentFrameSerial % 30u) == 0u ||
                (ramSeverePressure && (st.directPresentFrameSerial % 15u) == 0u))
            {
                (void)firedodoReclaimUploadedUiCpuStagingBytes();
            }
            if (pbrBrdfLutTrialEnabled() && sPbrBrdfLut.retire(completedFenceVal))
            {
                auto brdfSrv = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                brdfSrv.ptr += static_cast<SIZE_T>(kPbrBrdfLutSrvSlot) * st.directPresentSrvDescriptorSize;
                firedodo_d3d12_brdf_lut::writeSrv(st.directPresentDevice, sPbrBrdfLut.resident(), brdfSrv);
                markMasterSrvDescriptorDirtyLocked(kPbrBrdfLutSrvSlot);
                LL_INFOS("Firedodo") << "D3D12PbrBrdfLut stage=ready extent=512 bytes=1048576" << LL_ENDL;
            }
            if (st.directPresentDefaultTexUploaded &&
                st.directPresentDefaultTexUploadFence > 0u &&
                st.directPresentDefaultTexUploadFence <= completedFenceVal)
            {
                for (U32 ti = 0u; ti < 4u; ++ti)
                {
                    if (st.directPresentDefaultTexUpload[ti])
                    {
                        st.directPresentDefaultTexUpload[ti]->Release();
                        st.directPresentDefaultTexUpload[ti] = nullptr;
                    }
                }
                st.directPresentDefaultTexUploadFence = 0u;
            }
        }
        // R123 (Granskning 3.5): Capture the deferred-release queue watermark at frame start so
        // every resource retired during this frame is guaranteed to wait for the real end-of-frame
        // ExecuteCommandLists fence (sigVal), even if any mid-frame code ever increments a fence.
        const std::size_t frameStartDeferredReleaseIdx = st.deferredReleaseQueue.size();

        if (!resetDirectNativeCommandListLocked(st, slot)) return false;
        cmdList = st.directPresentCmdList;
        bindUnifiedDescriptorHeaps(cmdList, st.directPresentSrvHeap, nextGenState().bindlessSamplerHeap, &perf);

        // Track logout / region-change / large camera teleports to cancel stale queued BCn encodes.
        // Skip during cubeSnapshot captures so off-camera probe/mirror origins never trigger a
        // false main-camera teleport or overwrite sLastObservedWorldCameraOrigin.
        worldTeleportedThisFrame = false;
        if (!frameCubeSnapshotFlag)
        {
            if (sLastObservedWorldStarted && !st.directPresentWorldStarted)
            {
                sAsyncWorldTexGlobalEpoch.fetch_add(1u, std::memory_order_acq_rel);
                serviceGpuBcnRawTrial(false, false);
                sStaticShadowCache.invalidate();
                sStaticProjectorShadowCache.invalidate();
                sStaticCasterMotionTracker.clear();
                sLastObservedWorldRegion = 0u;
                sHasObservedWorldCameraOrigin = false;
            }
            if (st.directPresentWorldStarted)
            {
                float camJumpSq = 0.0f;
                if (sHasObservedWorldCameraOrigin)
                {
                    const float dx = pktCamOrigin[0] - sLastObservedWorldCameraOrigin[0];
                    const float dy = pktCamOrigin[1] - sLastObservedWorldCameraOrigin[1];
                    const float dz = pktCamOrigin[2] - sLastObservedWorldCameraOrigin[2];
                    if (std::isfinite(dx) && std::isfinite(dy) && std::isfinite(dz))
                    {
                        camJumpSq = dx * dx + dy * dy + dz * dz;
                    }
                }
                const bool regionChanged =
                    (sLastObservedWorldRegion != 0u) &&
                    (pktLocalProbeSceneRegion != 0u) &&
                    (pktLocalProbeSceneRegion != sLastObservedWorldRegion);
                float regionShiftX = 0.0f;
                float regionShiftY = 0.0f;
                const bool seamlessRegionCrossing =
                    regionChanged &&
                    sHasObservedWorldCameraOrigin &&
                    isSeamlessRegionCrossing(
                        sLastObservedWorldRegion,
                        pktLocalProbeSceneRegion,
                        sLastObservedWorldCameraOrigin,
                        pktCamOrigin,
                        regionShiftX,
                        regionShiftY);
                const bool largeTeleport =
                    sHasObservedWorldCameraOrigin && !seamlessRegionCrossing && (camJumpSq >= (128.0f * 128.0f));
                if (seamlessRegionCrossing)
                {
                    // Seamless sim-border crossing: shift region-local temporal anchors by (-shiftX, -shiftY)
                    // instead of wiping snow trails, ocean foam, shelter map, clouds, or TAA/DLSS/DXR history.
                    auto& ngCross = nextGenState();
                    if (ngCross.hasPrevCameraHistory && ngCross.prevWorldRegion == sLastObservedWorldRegion)
                    {
                        ngCross.prevCameraOrigin[0] -= regionShiftX;
                        ngCross.prevCameraOrigin[1] -= regionShiftY;
                        ngCross.prevWorldRegion = pktLocalProbeSceneRegion;
                    }
                    if (ngCross.weatherSnowTrailValid)
                    {
                        ngCross.weatherSnowTrailOriginXY[0] -= regionShiftX;
                        ngCross.weatherSnowTrailOriginXY[1] -= regionShiftY;
                    }
                    // The foam of the sea is kept in places of the whole grid (stepOceanSim), so it needs no shift.
                    if (ngCross.weatherShelterValid)
                    {
                        ngCross.weatherShelterAnchorWorld[0] -= regionShiftX;
                        ngCross.weatherShelterAnchorWorld[1] -= regionShiftY;
                    }
                    if (ngCross.weatherShelterMergeValid)
                    {
                        ngCross.weatherShelterPrevAnchorWorld[0] -= regionShiftX;
                        ngCross.weatherShelterPrevAnchorWorld[1] -= regionShiftY;
                    }
                    ngCross.weatherRoofsAround.moveRegion(regionShiftX, regionShiftY);
                    if (ngCross.weatherCloudMapValid)
                    {
                        ngCross.weatherCloudMapOriginXY[0] -= regionShiftX;
                        ngCross.weatherCloudMapOriginXY[1] -= regionShiftY;
                    }
                    // V3: Shift local fog bank & coastal squall origins seamlessly across 256m region borders.
                    firedodo_weather::globalWeatherDirector().shiftLocalZonesForRegionCrossing(
                        regionShiftX, regionShiftY);
                    sStaticShadowCache.invalidate();
                    sStaticProjectorShadowCache.invalidate();
                    sStaticCasterMotionTracker.clear();
                }
                else if (regionChanged || largeTeleport)
                {
                    worldTeleportedThisFrame = true;
                    const U64 curViewerFrame = activeViewerFrameCount64();
                    sAsyncWorldTexTeleportCutoffFrame.store(
                        curViewerFrame > 0u ? (curViewerFrame - 1u) : 0u,
                        std::memory_order_release);
                    sStaticShadowCache.invalidate();
                    sStaticProjectorShadowCache.invalidate();
                    sStaticCasterMotionTracker.clear();
                    nativeWorldPostEngine().resetHistory();
                    invalidateReflectionProbeCachesOnTeleportLocked(st);
                    // The roofs of the place that was left are not those of this one. The pass that draws them does not
                    // run in every frame, so it cannot be left to find out by itself.
                    auto& ngLeft = nextGenState();
                    ngLeft.weatherShelterValid = false;
                    ngLeft.weatherShelterMergeValid = false;
                    firedodo_weather::globalWeatherDirector().clearLocalZoneShifts();
                    ngLeft.weatherSkyOpennessValid = false;
                    ngLeft.weatherRoofsAround.clear();
                }
                if (pktLocalProbeSceneRegion != 0u)
                {
                    sLastObservedWorldRegion = pktLocalProbeSceneRegion;
                }
                sLastObservedWorldCameraOrigin = pktCamOrigin;
                sHasObservedWorldCameraOrigin = true;
            }
            sLastObservedWorldStarted = st.directPresentWorldStarted;
        }

        pendingWorldTexAllocs.clear(); auto rollbackPendingWorldTexAllocsFn = [&]() noexcept { this->rollbackPendingWorldTexAllocs(); };

        probeScene = swapChainBackBuffer && st.directPresentWorldStarted &&
            !zeroGlStartupOrDisconnected && !frameSnapshotFlag && !frameCubeSnapshotFlag;
        sceneProbe = probeScene ? tSceneListsProbe : FiredodoNativeSceneListsProbe{};
        constexpr std::size_t kPeriodicCpuProbeCount = static_cast<std::size_t>(NativeSceneCpuPhase::Count);
        struct LivePeriodicCpuProbe
        {
            DWORD ownerTid = 0u;
            bool collect = false; // Round 27: times every live frame
            bool active = false;  // the 300th-frame report and its extra epilogue timing
            std::array<U64, kPeriodicCpuProbeCount> startNs{};
            std::array<U64, kPeriodicCpuProbeCount> totalNs{};
            std::array<U32, kPeriodicCpuProbeCount> depth{};

            static void onPhase(void* ctx, NativeSceneCpuPhase ph, bool begin) noexcept
            {
                auto* self = static_cast<LivePeriodicCpuProbe*>(ctx);
                const std::size_t idx = static_cast<std::size_t>(ph);
                if (!self || !self->collect || idx >= kPeriodicCpuProbeCount || GetCurrentThreadId() != self->ownerTid)
                {
                    return;
                }
                const U64 nowNs = static_cast<U64>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
                if (begin)
                {
                    if (self->depth[idx]++ == 0u)
                    {
                        self->startNs[idx] = nowNs;
                    }
                }
                else if (self->depth[idx] > 0u && --self->depth[idx] == 0u)
                {
                    if (nowNs >= self->startNs[idx])
                    {
                        self->totalNs[idx] += (nowNs - self->startNs[idx]);
                    }
                }
            }

            double ms(NativeSceneCpuPhase ph) const noexcept
            {
                const std::size_t idx = static_cast<std::size_t>(ph);
                return (idx < kPeriodicCpuProbeCount) ? (static_cast<double>(totalNs[idx]) * 1e-6) : 0.0;
            }
        } periodicCollector{};
        frameCpuProbe = probeScene ? tNativeSceneCpuProbe : NativeSceneCpuProbe{};
        // Round 27: the phases are timed on every live frame (two clock reads per phase scope) so a
        // slow frame can log where its time went ([D3D12RecordSlowPhases]). The phase table and the
        // extra epilogue timing (active) stay on every 300th frame.
        if (probeScene && frameCpuProbe.phase == nullptr)
        {
            periodicCollector.ownerTid = GetCurrentThreadId();
            periodicCollector.collect = true;
            periodicCollector.active = ((st.directPresentFrameSerial + 1u) % 300u) == 0u;
            frameCpuProbe.phase = &LivePeriodicCpuProbe::onPhase;
            frameCpuProbe.context = &periodicCollector;
            frameCpuProbe.captureDxrCpu = true;
        }
        cpuProbe = frameCpuProbe.phase ? &frameCpuProbe : nullptr; periodicCollectorActive = periodicCollector.active;
        const auto* detailedCpuProbe = frameCpuProbe.captureDxrCpu ? cpuProbe : nullptr;
        struct FrameUnsubmittedGuard
        {
            FiredodoD3D12NativeCutoverState& stRef;
            U32 slotIdx = 0u;
            ID3D12GraphicsCommandList* list = nullptr;
            std::array<ID3D12GraphicsCommandList*, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists> openWorkerLists{};
            U32 openWorkerCount = 0u;
            decltype(rollbackPendingWorldTexAllocsFn)& rollbackWorldTex;
            const FiredodoNativeSceneListsProbe& probe;
            bool committed = false;
            bool closed = false;
            bool earlyCopySubmitted = false;
            bool earlyBcnSubmitted = false;
            bool earlyPreGfxComputeSubmitted = false;
            bool uiOverlapSubmitted = false;

            HRESULT close(ID3D12GraphicsCommandList* recorded) const noexcept
            {
                if (probe.closing) probe.closing(probe.context, recorded);
                return recorded->Close();
            }

            ~FrameUnsubmittedGuard() noexcept
            {
                if (committed) return;
                if (list && !closed)
                {
                    (void)close(list);
                }
                for (U32 wi = 0u; wi < openWorkerCount; ++wi)
                {
                    if (openWorkerLists[wi])
                    {
                        (void)close(openWorkerLists[wi]);
                        openWorkerLists[wi] = nullptr;
                    }
                }
                openWorkerCount = 0u;
                sDirectNativeCmdListOpen = false;
                auto& ngGuard = nextGenState();
                if (ngGuard.copyCmdListOpen && ngGuard.copyCmdList)
                {
                    (void)ngGuard.copyCmdList->Close();
                }
                ngGuard.copyCmdListOpen = false;
                if (ngGuard.bcnComputeCmdListOpen && ngGuard.bcnComputeCmdList)
                {
                    (void)ngGuard.bcnComputeCmdList->Close();
                }
                ngGuard.bcnComputeCmdListOpen = false;
                if (ngGuard.sceneComputeCmdListOpen && ngGuard.sceneComputeCmdList)
                {
                    (void)ngGuard.sceneComputeCmdList->Close();
                }
                ngGuard.sceneComputeCmdListOpen = false;
                if (ngGuard.sceneComputeEpilogueCmdListOpen && ngGuard.sceneComputeEpilogueCmdList)
                {
                    (void)ngGuard.sceneComputeEpilogueCmdList->Close();
                }
                ngGuard.sceneComputeEpilogueCmdListOpen = false;
                if (earlyCopySubmitted)
                {
                    (void)drainDirectNativeAsyncCopyQueueLocked(stRef, "abort-early-copy", true);
                }
                if (earlyBcnSubmitted)
                {
                    (void)drainDirectNativeGpuBcnQueueLocked(stRef, "abort-early-bcn", true);
                }
                if (earlyPreGfxComputeSubmitted)
                {
                    (void)drainDirectNativeSceneComputeQueueLocked(stRef, "abort-pregfx-compute", true);
                    ngGuard.skinnedCurrInCommon = true;
                    ngGuard.skinnedPrevInCommon = true;
                    ngGuard.skinInputDefaultInSrvState = false;
                    ngGuard.gpuCullBoundsDefaultInSrvState = false;
                    ngGuard.gpuSceneCullBoundsInSrvState = false;
                    ngGuard.gpuSceneLodTableInSrvState = false;
                    ngGuard.indirectVisFlagsInSrvState[0] = false;
                    ngGuard.indirectGroupCountsInSrvState = false;
                    ngGuard.indirectGroupOffsetsInSrvState = false;
                    ngGuard.indirectBucketCountsInArgState = false;
                    ngGuard.indirectArgsInArgState = false;
                    if (slotIdx < 3u)
                    {
                        ngGuard.clusterDataState[slotIdx] = D3D12_RESOURCE_STATE_COMMON;
                        ngGuard.clusterStatsState[slotIdx] = D3D12_RESOURCE_STATE_COMMON;
                    }
                }
                ngGuard.persistentSceneAllocator.forceRescatterAllSlots();
                nativeWorldPostEngine().rollbackUnsubmittedState();
                rollbackWorldTex();
                if (uiOverlapSubmitted)
                {
                    // uiOverlapDirectList was already executed on stRef.directPresentQueue;
                    // commit its UI state transitions instead of rolling back already-submitted GPU work.
                    commitNativeD3D12UiEngineSubmissionFence(stRef.directPresentFenceValue + 1u);
                }
                else
                {
                    rollbackUnsubmittedNativeD3D12UiEngineReplay();
                }
            }
        } unsubmittedGuard{st, slot, cmdList, {}, 0u, rollbackPendingWorldTexAllocsFn, sceneProbe}; earlyPreGfxComputeSubmittedPtr = &unsubmittedGuard.earlyPreGfxComputeSubmitted; earlyCopySubmittedPtr = &unsubmittedGuard.earlyCopySubmitted; earlyBcnSubmittedPtr = &unsubmittedGuard.earlyBcnSubmitted; unsubmittedOpenWorkerListsPtr = unsubmittedGuard.openWorkerLists.data(); unsubmittedOpenWorkerCountPtr = &unsubmittedGuard.openWorkerCount;
        if (sceneProbe.opened) sceneProbe.opened(sceneProbe.context, cmdList);
        using CpuPhase = NativeSceneCpuPhase;
        NativeSceneCpuPhaseScope stage1Cpu(cpuProbe, CpuPhase::Stage1);
        NativeSceneCpuPhaseScope initialSetupCpu(cpuProbe, CpuPhase::InitialSetup);
        NativeSceneCpuPhaseScope debugAtlasCpu(detailedCpuProbe, CpuPhase::SetupDebugAtlas);
        auto& debugAtlasFrame = sDebugTextAtlasFrames[slot];
        if (debugAtlasFrame.sample.submitted)
        {
            const auto& plan = debugAtlasFrame.sample.plan;
            const auto pages = debugAtlasFrame.uploads.pageCount;
            std::size_t mismatches = 0u;
            const HRESULT hr = debugAtlasFrame.sample.inspect(mismatches);
            const char* status = "pass";
            if (FAILED(hr)) status = "readback-failed";
            else if (mismatches != 0u) status = "mismatch";
            else if (plan.pointPages != pages || plan.wrapPages != pages) status = "partial";
            LL_INFOS("Firedodo") << "D3D12DebugTextAtlasSample status=" << status
                                 << " pages=" << pages << " samples=" << plan.count
                                 << " pointPages=" << plan.pointPages << " wrapPages=" << plan.wrapPages
                                 << " mismatches=" << mismatches << " hr=" << hr << LL_ENDL;
        }
        if (debugAtlasFrame.uploads.pageCount != 0u)
        {
            debugAtlasFrame = {};
        }
        debugAtlasCpu.finish();

        NativeSceneCpuPhaseScope textureTracingCpu(detailedCpuProbe, CpuPhase::SetupTextureTracing);
        tracedWorldKeys = {
            textureTrace.keys[0].load(std::memory_order_relaxed),
            textureTrace.keys[1].load(std::memory_order_relaxed)};
        traceWorldDraws = tracedWorldKeys[0] != 0u || tracedWorldKeys[1] != 0u;
        tracedWorldDrawSlots = {};
        bc5TrialNormalDrawSlot = 0u;

        // The RAM report samples the main command list; opt-in age tracking also
        // records submissions between reports.
        // Dedicated probe capture holds its source textures on a separate list.
        static LLFrameTimer memoryReportTimer;
        sampleWorldTextureMemory = memoryReportTimer.getElapsedTimeF32() >= 10.f;
        const bool worldMipCohort = worldTextureMipCohortEnabled();
        const bool trackWorldTextureDrawAge = worldTextureDrawAgeEnabled() || worldMipCohort ||
            firedodoD3D12WorldMipPressureEnabled();
        submittedWorldTextures.reset();
        if (sampleWorldTextureMemory || trackWorldTextureDrawAge) submittedWorldTextures.emplace();
        textureTracingCpu.finish();

        // Capture reads committed world textures on this queue before this
        // frame can replace them. The slot fence above retired its old cube.
        NativeSceneCpuPhaseScope localProbeCpu(detailedCpuProbe, CpuPhase::SetupLocalProbe);
        updateLocalProbeLocked(st, detailedCpuProbe);
        auto& frameProbe = st.directPresentLocalProbeFrames[slot];
        frameProbe.reset();
        if (st.directPresentWorldStarted && st.directPresentLocalProbe)
        {
            const auto& publication = st.directPresentLocalProbe->publication;
            if (publication && publication->region == pktLocalProbeSceneRegion)
                frameProbe = publication;
        }
        localProbeCpu.finish();
        NativeSceneCpuPhaseScope multiProbesCpu(detailedCpuProbe, CpuPhase::SetupMultiProbes);
        updateMultiProbesLocked(st, slot, detailedCpuProbe);
        multiProbesCpu.finish();

        NativeSceneCpuPhaseScope frameQueriesCpu(detailedCpuProbe, CpuPhase::SetupFrameQueries);
        D3D12ScopedPixEvent pixFrameScope(cmdList, L"Firedodo_D3D12_Frame");
        if (st.directPresentTimestampQueryHeap)
        {
            const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
            cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 0u);
            cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 6u);
            cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 7u);
            noteDirectNativeTimestampMask(st, slot, (1u << 0u) | (1u << 6u) | (1u << 7u));
        }
        frameQueriesCpu.finish();

        NativeSceneCpuPhaseScope uploadBookkeepingCpu(detailedCpuProbe, CpuPhase::SetupUploadBookkeeping);
        recordedWorldTexUploadMask = {};
        recordedWorldTexUploadCount = 0u;
        recordedMediaRefreshes.reset();
        const auto finishMediaRefreshes = [&](U64 fence) noexcept {
            if (recordedMediaRefreshes)
            {
                WorldTexRegistryLockGuard regLock(st);
                finishGpuBcnMediaRefreshesLocked(st, *recordedMediaRefreshes, fence);
                recordedMediaRefreshes.reset();
            }
        };
        worldMipRestore = {};
        recordedDefaultTexUpload = false;
        recordedPbrBrdfLutUpload = false;
        asyncComputeEnabledThisFrame = directNativeAsyncComputeEnabled();
        alphaIndirectEnabledThisFrame = alphaIndirectTrialEnabled();
        asyncCopyWorldTexUploadMask = {};
        gpuBcnWorldTexUploadMask = {};
        deferredAsyncTexToSrvMask = {};
        asyncCopyBatchReferencedByFrame.store(false, std::memory_order_relaxed);
        gpuBcnBatchReferencedByFrame.store(false, std::memory_order_relaxed);
        sAsyncCopyToSrvItems.clear();
        sBcnComputeToSrvItems.clear();
        asyncCopySubmittedEarly = false;
        earlyAsyncCopySigVal = 0u;
        bcnComputeSubmittedEarly = false;
        earlyBcnComputeSigVal = 0u;
        preGfxComputeSubmitted = false;
        preGfxComputeSigVal = 0u;
        asyncSkinThisFrame = false;
        asyncClusterThisFrame = false;
        asyncStage1CullThisFrame = false;
        bool ranAsyncEpilogueSplit = false;
        asyncCopyRecordedCount = 0u;
        asyncCopyRecordedBytes = 0u;
        gpuBcnComputeRecordedCount = 0u;
        gpuBcnBatchTotalCount = 0u;
        gpuBcnBc7BatchCount = 0u;
        sStagedGpuBcnReadbacks.clear();
        uploadBookkeepingCpu.finish();
        initialSetupCpu.finish();
        if (!runWorldTextureUploadAndAsyncDispatch()) return false;
        if (!runFrameConstantsTargetsAndVertexUpload()) return false;
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch; (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        if (!runGpuSkinningBatch()) return false;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto tVbUpload1 = std::chrono::steady_clock::now();
        perf.cpuVertexUploadMs = std::chrono::duration<double, std::milli>(tVbUpload1 - tVbUpload0).count();
        if (vertexUploadCpuStorage) { vertexUploadCpuStorage->finish(); vertexUploadCpuStorage.reset(); }
        NativeSceneCpuPhaseScope drawPreparationCpu(cpuProbe, CpuPhase::DrawPreparation);
        prepareSceneDrawListsAndSort();
        prepareShadowCastersAndRtvSetup();
        // Sort shadow caster draw lists on main thread prior to bindless packet staging & parallel recording fan-out.
        finalizeShadowAndAlphaDrawLists();
        drawPreparationCpu.finish();
        if (!runPrepassTargetPrepBindlessPacketsAndImpostorBakes()) return false;
        evaluateStaticShadowCacheAndProjectorMasks();

        const float frameSunAndCamTmp[8] = {
            pktSunDir[0], pktSunDir[1], pktSunDir[2], 1.25f,
            pktCamOrigin[0], pktCamOrigin[1], pktCamOrigin[2], timeSec
        };
        std::memcpy(frameSunAndCamConsts, frameSunAndCamTmp, sizeof(frameSunAndCamConsts));
        vrsReadyForOpaqueDraws = false;
        const bool dxrWantedForPrepass = pktSettings.renderDirectXRaytracing;
        allowCoarsePrepassVrs =
            !dlssPreparedThisFrame &&
            !fsr3PreparedThisFrame &&
            !nativeTaaActiveThisFrame &&
            !gtaoPassReadyThisFrame &&
            !dxrWantedForPrepass;


        const auto weatherSnapForStage1 = firedodo_weather::readGlobalWeatherSnapshot();
        const float weatherWindSqStage1 =
            weatherSnapForStage1.windXY[0] * weatherSnapForStage1.windXY[0] +
            weatherSnapForStage1.windXY[1] * weatherSnapForStage1.windXY[1];
        const bool weatherAudioNeedsShelter =
            weatherSnapForStage1.hasWeatherAudio() && (weatherWindSqStage1 > 1.44f);
        // The sea mirrors the open sky, but under a roof it mirrors what is around the camera (the automatic probe, 24 m).
        const bool seaNeedsRoofs =
            weatherSnapForStage1.hasEnhancedWater() &&
            weatherSnapForStage1.waterWaveStrength > 1e-3f &&
            sceneDrawViews.waterDrawIndicesCount > 0u &&
            std::fabs(pktCamOrigin[2] - pktWaterHeight) < 32.0f;
        // The fog has to know where there is a room. With path tracing the grid of traced light tells about the haze and the
        // lamps (whether it ran in the last frame will do), but the fog of the weather needs the roofs of glass too.
        const bool fogNeedsRoofs =
            weatherSnapForStage1.hasWeatherFog() ||
            (((pktSettings.renderVolumetricFog && pktSettings.renderVolumetricFogDensity > 1e-3f) ||
              (pktSettings.renderIndoorDust && pktSettings.renderIndoorDustIntensity > 1e-3f) ||
              weatherSnapForStage1.hasAnyVolFogFeature()) &&
             !ng.ptReplaceIndirectActiveThisFrame);
        const bool runWeatherShelterThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
            weatherSnapForStage1.shelterOcclusionEnabled &&
            ((weatherSnapForStage1.active &&
              (weatherSnapForStage1.hasPrecipitation() || weatherSnapForStage1.hasSurfaceWeather() ||
               weatherSnapForStage1.hasAtmoFx() || weatherAudioNeedsShelter)) ||
             ((weatherSnapForStage1.hasOvercastLight() || seaNeedsRoofs || fogNeedsRoofs) && bindlessActiveThisFrame)) &&
            sceneBuffersReady && !activeDrawsRef.empty();
        const bool runWeatherCloudMapThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
            weatherSnapForStage1.hasCloudMap() &&
            st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u;

        hasSortedAlphaForReactive =
            ((sceneDrawViews.sortedAlphaPtr != nullptr &&
              sceneDrawViews.sortedAlphaCount > 0u &&
              (bindlessActiveThisFrame ? (ng.bindlessAlphaPso != nullptr) : (st.directPresentAlphaPso != nullptr))) ||
             (sceneDrawViews.waterDrawIndicesPtr != nullptr &&
              sceneDrawViews.waterDrawIndicesCount > 0u &&
              (bindlessActiveThisFrame ? (ng.bindlessWaterPso != nullptr) : (st.directPresentWaterPso != nullptr))));
        // R81 (B6 / DXR 6.3 / B16): Build the pre-alpha HDR snapshot and alpha/water/particle overlay
        // mask for Native TAA, DXR, SSR, SSGI, and Contact Shadows in addition to DLSS so screen-space
        // and DXR lighting never overwrites foreground alpha/water/particles and TAA avoids alpha ghosting.
        const bool anyAlphaMaskConsumer =
            dlssPreparedThisFrame ||
            fsr3PreparedThisFrame ||
            nativeTaaActiveThisFrame ||
            pktSettings.renderDirectXRaytracing ||
            pktSettings.renderScreenSpaceReflections ||
            pktSettings.renderUseSsgi ||
            pktSettings.renderContactShadows ||
            (pktSettings.renderUseSss && pktSettings.renderUseScreenSpaceSss) ||
            weatherSnapForStage1.hasVolumetricClouds();
        wantDlssReactiveMask =
            anyAlphaMaskConsumer &&
            hdrWorldColor &&
            !zeroGlStartupOrDisconnected &&
            st.directPresentWorldHdrD3D12 != nullptr &&
            st.directPresentDepthD3D12 != nullptr &&
            prepassTargetsReadyThisFrame &&
            ng.directPresentVelocityD3D12 != nullptr &&
            ensureDirectNativeDlssReactiveMaskTargetsLocked(st, renderW, renderH);
        preAlphaHdrSnapshotRecorded.store(false, std::memory_order_relaxed);

        prepareWaterAndAlphaIndirectPlan();


        totalIndirectBucketsDrawnThisFrame = 0u;
        totalWaveBAdditiveAlphaDrawsThisFrame = 0u;
        totalWaveBWaterExclusionDrawsThisFrame = 0u;
        totalWaveBWaterPreAlphaCopiesThisFrame = 0u;
        totalWaveBPlanarMirrorRenderedThisFrame = 0u;
        totalWaveCGtaoExecutedThisFrame = 0u;
        totalWaveCDebugAlphaDrawsThisFrame = 0u;
        totalFas19PreWaterBodyDepthDrawsThisFrame = 0u;
        totalFas19CsmDynamicOverlayDrawsThisFrame = 0u;
        totalCsmStaticIndirectBatchesThisFrame = 0u;
        totalCsmStaticIndirectDrawsThisFrame = 0u;
        totalCsmDrawRecordMs = 0.0;
        totalFas19ShoreDepthSavedThisFrame = false;
        parallelSceneWorkersUsedThisFrame = 1u;

        submitSceneLists = {};
        submitSceneListCount = 0u;
        submitSceneLists[submitSceneListCount++] = cmdList;
        epilogueCmdList = cmdList;

        bool mipFeedbackRecordedThisFrame = false;
        {
            DirectNativeVrsAndMipFeedbackContext vrsFbCtx{
                st, ng, perf, cmdList, slot, renderW, renderH, srvFrameDescriptorBase,
                mainImpostorBillboardCount, pktFrameIndex, wantNativeVrsThisFrame,
                sceneBuffersReady, hasValidPrevCamRelHistory, bindlessActiveThisFrame,
                zeroGlStartupOrDisconnected, frameSnapshotFlag, frameCubeSnapshotFlag,
                vrsReadyForOpaqueDraws, mipFeedbackRecordedThisFrame};
            recordDirectNativeVrsBuildAndMipFeedbackClearLocked(vrsFbCtx);
        }

        // Weather Phase 2/3: Update 512x512 top-down orthographic roof shelter heightmap BEFORE Z-Prepass /
        // ThinGBuffer / Opaques so PBR wetness/snow, RR guides, and Post-DLSS precipitation share the exact
        // same shelter map (SRV slot 8252u) and freshly snapped anchor bounds on frame 0.
        const DirectNativeWeatherShelterContext fromAboveCtx{
            st, ng, perf, cmdList,
            pktCamOrigin, unjitteredViewProj,
            activeDrawsRef.data(), activeDrawsRef.size(),
            static_cast<std::size_t>(staticArenaBatch.plannedIndices),
            activeIndicesRef.size(),
            staticVbv, staticIbv, dynamicVbv, dynamicIbv,
            staticBuffersReady, dynamicBuffersReady,
            worldTeleportedThisFrame, pktFrameIndex, slot};
        if (runWeatherShelterThisFrame)
        {
            if (recordDirectNativeWeatherShelterPassLocked(fromAboveCtx) &&
                ng.weatherShelterValid &&
                st.directPresentFrameCbvMapped[slot] != nullptr)
            {
                auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
                const U32 curSurfFlags =
                    ((weatherSnapForStage1.active && weatherSnapForStage1.shelterOcclusionEnabled) ? 1u : 0u) |
                    (ng.weatherSkyOpennessValid ? 8u : 0u) |
                    (weatherSnapForStage1.coastalFrontActive ? 2u : 0u) |
                    (weatherSnapForStage1.avatarWeatherEnabled ? 4u : 0u);
                mappedCb->weatherSurfaceParams[3] = static_cast<float>(curSurfFlags);
                mappedCb->weatherShelterBounds = {
                    ng.weatherShelterAnchorWorld[0],
                    ng.weatherShelterAnchorWorld[1],
                    ng.weatherShelterAnchorWorld[2] + 96.0f,
                    192.0f};
            }
        }

        // Weather Phase 5: Update persistent world-anchored RGBA16_FLOAT Snow Trail Map (SRV 8199u)
        // immediately after Roof Shelter Map so all opaque/alpha snow POM & footprints share frame-0 trails.
        if (hdrWorldColor && !zeroGlStartupOrDisconnected && bindlessActiveThisFrame && !frameCubeSnapshotFlag &&
            weatherSnapForStage1.hasSnowTrails())
        {
            const bool trailShelterValid =
                weatherSnapForStage1.shelterOcclusionEnabled &&
                ng.weatherShelterValid &&
                (ng.weatherShelterDepthD3D12 != nullptr);
            const std::array<float, 4> trailShelterBounds = {
                ng.weatherShelterAnchorWorld[0],
                ng.weatherShelterAnchorWorld[1],
                ng.weatherShelterAnchorWorld[2] + 96.0f,
                trailShelterValid ? 192.0f : 0.0f};
            const DirectNativeWeatherSnowTrailContext snowTrailCtx{
                st, ng, perf, cmdList, slot, pktCamOrigin, weatherSnapForStage1,
                trailShelterValid, trailShelterBounds, worldTeleportedThisFrame};
            if (recordDirectNativeWeatherSnowTrailPassLocked(snowTrailCtx) &&
                ng.weatherSnowTrailValid &&
                ng.weatherSnowTrailSpanM > 1.0f &&
                st.directPresentFrameCbvMapped[slot] != nullptr)
            {
                auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
                const bool flowRainOn = weatherSnapForStage1.flowingRainEnabled &&
                    (weatherSnapForStage1.flowingRainStrength > 1e-3f);
                const bool glassRainOn = flowRainOn && weatherSnapForStage1.windowRainDropsEnabled;
                const bool terrainLiftOn = weatherSnapForStage1.terrainSnowLiftEnabled;
                const U32 phase5Flags =
                    1u | 2u |
                    (flowRainOn ? 4u : 0u) |
                    (glassRainOn ? 8u : 0u) |
                    (terrainLiftOn ? 16u : 0u);
                mappedCb->weatherFrontTiming[3] = ng.weatherSnowTrailRefZ;
                mappedCb->weatherSnowTrailParams = {
                    ng.weatherSnowTrailOriginXY[0],
                    ng.weatherSnowTrailOriginXY[1],
                    1.0f / ng.weatherSnowTrailSpanM,
                    std::clamp(weatherSnapForStage1.snowDepthCm * 0.01f, 0.0f, 0.30f)};
                mappedCb->weatherFlowRainParams = {
                    flowRainOn ? std::clamp(weatherSnapForStage1.flowingRainStrength, 0.0f, 1.5f) : 0.0f,
                    glassRainOn ? std::clamp(weatherSnapForStage1.flowingRainStrength, 0.0f, 1.5f) : 0.0f,
                    std::clamp(static_cast<float>(ng.weatherSnowTrailFrameCount) * 0.25f, 0.25f, 1.0f),
                    static_cast<float>(phase5Flags)};
            }
        }
        snowBlanket3DActiveThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected && bindlessActiveThisFrame && !frameCubeSnapshotFlag &&
            weatherSnapForStage1.hasSnowTrails() &&
            weatherSnapForStage1.terrainSnowLiftEnabled &&
            weatherSnapForStage1.shelterOcclusionEnabled &&
            ng.weatherShelterValid && (ng.weatherShelterDepthD3D12 != nullptr) &&
            (weatherSnapForStage1.snowDepthCm > 0.3f) &&
            (weatherSnapForStage1.snowCover > 0.04f) &&
            (st.directPresentFrameCbvMapped[slot] != nullptr);
        if (snowBlanket3DActiveThisFrame)
        {
            const auto* mappedCb = static_cast<const D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
            const DirectNativeWeatherSnowBlanketBakeContext bakeCtx{
                st, ng, perf, cmdList, slot, pktCamOrigin, *mappedCb};
            if (!recordDirectNativeWeatherSnowBlanketBakePassLocked(bakeCtx))
            {
                snowBlanket3DActiveThisFrame = false;
            }
        }

        // Weather Phase 4 (Section 5D): Update 256x256 world-space 2D Cloud Coverage Map (SRV 8253u) BEFORE
        // Opaques / Sky / Water / VolFog / VolClouds so all shadows, reflections, and 3D clouds share frame-0 data.
        if (runWeatherCloudMapThisFrame)
        {
            const float eepCovStage1 = pktEepSkyParamsReady
                ? std::clamp(pktEepSkyParams.cloudShadow, 0.0f, 1.0f)
                : std::clamp(pktEepCloudColor[3], 0.0f, 1.0f);
            const std::array<float, 2> eepScrollStage1 = pktEepSkyParamsReady
                ? pktEepSkyParams.cloudScrollXY
                : std::array<float, 2>{0.0f, 0.0f};
            const DirectNativeWeatherCloudMapContext cloudMapCtx{
                st, ng, perf, cmdList, slot, pktCamOrigin, weatherSnapForStage1,
                eepCovStage1, eepScrollStage1, pktLocalProbeSceneRegion};
            if (recordDirectNativeWeatherCloudMapPassLocked(cloudMapCtx) &&
                ng.weatherCloudMapValid &&
                st.directPresentFrameCbvMapped[slot] != nullptr)
            {
                auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
                const bool stage1WeatherClearOnly =
                    weatherSnapForStage1.active &&
                    (weatherSnapForStage1.targetPreset == firedodo_weather::WeatherPresetId::Clear) &&
                    !weatherSnapForStage1.coastalFrontActive;
                // Avoid double-scaling Enhanced EEP cloud shadows (shader already modulates by enhStr)
                // and let Clear Weather clear weather cloud shadows instead of locking onto EEP coverage.
                const float cmWeight = weatherSnapForStage1.active
                    ? (stage1WeatherClearOnly
                        ? std::clamp(weatherSnapForStage1.cloudCoverage * weatherSnapForStage1.cloudBlendWeight, 0.0f, 1.0f)
                        : std::clamp(std::max(weatherSnapForStage1.cloudCoverage * weatherSnapForStage1.cloudBlendWeight, eepCovStage1), 0.0f, 1.0f))
                    : std::clamp(eepCovStage1, 0.0f, 1.0f);
                mappedCb->punctualAndWaveBCounts[3] |= kWaveDFlagWeatherCloudMapActive;
                mappedCb->weatherCloudMapParams = {
                    ng.weatherCloudMapOriginXY[0],
                    ng.weatherCloudMapOriginXY[1],
                    1.0f / 2048.0f,
                    cmWeight};
            }
        }

        // Skip compute dispatches completely when zero water geometry is visible (skyboxes, clubs, inland).
        const bool seaIsUpThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected && bindlessActiveThisFrame && !frameCubeSnapshotFlag &&
            (sceneDrawViews.waterDrawIndicesCount > 0u) &&
            weatherSnapForStage1.hasEnhancedWater() &&
            (weatherSnapForStage1.waterWaveStrength > 1e-3f || weatherSnapForStage1.hasWaterWakes());
        // The land around the camera (SRV 8255u), which stops the waves of the weather. Where its two maps lie is only
        // told to the shaders once they are on the graphics card.
        std::array<std::array<float, 3>, 2> seaLandPlaces{};
        if (hdrWorldColor && !zeroGlStartupOrDisconnected &&
            weatherSnapForStage1.hasEnhancedWater() &&
            syncDirectNativeWaterTerrainHeightLocked(st, ng, perf, cmdList, pktSeaSurface->land, seaLandPlaces) &&
            st.directPresentFrameCbvMapped[slot] != nullptr)
        {
            const auto textureOf = [&](U32 textureSlot)
            {
                return srvGpuHandle(resolveReadyWorldTexSlotLocal(textureSlot, 2u, true, bindlessPrepStats));
            };
            ID3D12Resource* const land = seaIsUpThisFrame
                ? recordDirectNativeSeaBedPassLocked(fromAboveCtx, pktWaterHeight, pktSeaSurface->land, textureOf)
                : ng.waterTerrainHeightD3D12;
            bindDirectNativeWaterLandLocked(st, ng, slot, land);
            auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
            std::copy_n(seaLandPlaces[0].begin(), 3u, mappedCb->waterTerrainHeightParams.begin());
            std::copy_n(seaLandPlaces[1].begin(), 3u, mappedCb->waterFarLand.begin());
        }
        // Region Water AAA Foam: Lazily upload 512x512 mipmapped RGBA8_UNORM multi-channel lacy sea-foam PNG (SRV 8220u).
        if (!zeroGlStartupOrDisconnected)
        {
            (void)ensureAndSyncDirectNativeWaterFoamLocked(st, ng, perf, cmdList, slot);
        }
        // The waves of the region water (SRV 8192u) and their foam (SRV 8193u), see firedodo_d3d12_water_ocean.h.
        ng.waterSprayThisFrame = false;
        if (seaIsUpThisFrame)
        {
            const bool surfaceMoves = pktSeaSurface->moves &&
                weatherSnapForStage1.waterWaveStrength > 1e-3f &&
                weatherSnapForStage1.waterGeoWaveScale > 1e-3f;
            const DirectNativeWaterOceanSimContext oceanCtx{
                st, ng, perf, cmdList, slot, pktCamOrigin, weatherSnapForStage1,
                pktWaterHeight, surfaceMoves, seaLandPlaces,
                worldTeleportedThisFrame,
                pktLocalProbeSceneRegion};
            if (recordDirectNativeWaterOceanSimPassLocked(oceanCtx) &&
                ng.waterFftAtlasValid &&
                st.directPresentFrameCbvMapped[slot] != nullptr)
            {
                auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
                const firedodo_weather::RegionSeaState& sea = ng.waterSeaDrawn;
                const firedodo_weather::SeaSpectrum& spectrum = ng.waterSeaSpectrum;
                const float phaseTimeSec = mappedCb->waterSeaLook[0];
                mappedCb->waterGlintAndFftParams[2] = 1.0f;
                mappedCb->waterSeaShape = {
                    sea.heightM, firedodo_weather::kSeaTroughScale, sea.leanM, spectrum.foldSigma};
                mappedCb->waterSeaLook = {phaseTimeSec, sea.foamShare, sea.streaks * ng.waterFoamView.streakSeen, sea.spray};
                mappedCb->waterFoamMiddle = ng.waterFoamView.middle;
                mappedCb->waterStreakAxisAndShift = ng.waterFoamView.streakAxisAndShift;
                mappedCb->waterSeaDirAndFoamShift = {
                    ng.waterSeaDrawnDir[0],
                    ng.waterSeaDrawnDir[1],
                    ng.waterFoamView.placeShift[0],
                    ng.waterFoamView.placeShift[1]};
                mappedCb->waterHiddenSlope = {{
                    {spectrum.hiddenSlope[0], spectrum.hiddenSlope[1], spectrum.hiddenSlope[2], spectrum.hiddenSlope[3]},
                    {spectrum.hiddenSlope[4], spectrum.hiddenSlope[5], spectrum.hiddenSlope[6], spectrum.hiddenSlope[7]}}};
            }
        }

        // Phase 2 (F1/F2/F7): Reset per-frame opaque-depth & Phase-2 UAV validity, allocate & clear
        // alpha optical-depth (R32_UINT, slot 8223u) and PT indirect-split UAVs (slots 8208u/8209u)
        // strictly before opaque/alpha/water scene recording begins.
        st.waterOpaqueShoreDepthValidThisFrame = false;
        ng.alphaOpticalDepthValidThisFrame = false;
        ng.indirectSplitValidThisFrame = false;
        ng.ptReplaceIndirectActiveThisFrame = false;
        ng.waterRtTargetsValidThisFrame = false;
        ng.waterRtDrawnThisFrame = false;
        ng.skinDirectSpecValidThisFrame = false;
        firedodoSetCurrentFramePtReplaceIndirectActive(false);
        firedodoSetCurrentFrameIndirectSplitValid(false);
        firedodoSetCurrentFrameWaterRtHalfValid(false);
        const bool wantPhase2DxrThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
            bindlessActiveThisFrame &&
            pktSettings.renderDirectXRaytracing &&
            !firedodoIsNativeRtxBudgetSuppressed() &&
            FiredodoRenderBridge::getInstance().isDXREnabled() &&
            (firedodoGetActiveDxrQualityTier() >= 1u);
        if (wantPhase2DxrThisFrame)
        {
            const bool wantPtReplaceIndirect =
                (firedodoGetActiveDxrQualityTier() >= 2u) &&
                firedodoQueryDirectNativeDxrIndirectBounceEnabled();
            // I2: Allocate and populate raster indirect split targets in ALL active DXR tiers (Hybrid + PT)
            // so Hybrid replaces raster specular IBL via exact signed delta with zero double-reflection or
            // brightness jumps when Auto transitions between Hybrid and PT tiers.
            const bool wantIndirectSplit = true;
            if (ensureDirectNativePhase2TargetsReadyLocked(st, renderW, renderH, wantIndirectSplit) &&
                ng.phase2ClearCpuHeap != nullptr &&
                st.directPresentSrvHeap != nullptr &&
                st.directPresentSrvDescriptorSize != 0u)
            {
                const U32 frameDescBase = slot * kDirectNativeSrvHeapDescriptors;
                auto frameCpuAt = [&](U32 logicalSlot) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                    D3D12_CPU_DESCRIPTOR_HANDLE h = st.directPresentSrvHeap->GetCPUDescriptorHandleForHeapStart();
                    h.ptr += static_cast<SIZE_T>(frameDescBase + logicalSlot) * st.directPresentSrvDescriptorSize;
                    return h;
                };
                auto frameGpuAt = [&](U32 logicalSlot) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
                    D3D12_GPU_DESCRIPTOR_HANDLE h = st.directPresentSrvHeap->GetGPUDescriptorHandleForHeapStart();
                    h.ptr += static_cast<UINT64>(frameDescBase + logicalSlot) * st.directPresentSrvDescriptorSize;
                    return h;
                };
                auto clearCpuAt = [&](U32 idx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                    D3D12_CPU_DESCRIPTOR_HANDLE h = ng.phase2ClearCpuHeap->GetCPUDescriptorHandleForHeapStart();
                    h.ptr += static_cast<SIZE_T>(idx) * st.directPresentSrvDescriptorSize;
                    return h;
                };
                bindUnifiedDescriptorHeaps(cmdList, st.directPresentSrvHeap, ng.bindlessSamplerHeap, &perf);

                D3D12_RESOURCE_BARRIER p2Bars[5] = {};
                UINT p2Count = 0u;
                if (ng.alphaOpticalDepthD3D12)
                {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
                    uav.Format = DXGI_FORMAT_R32_UINT;
                    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                    st.directPresentDevice->CreateUnorderedAccessView(
                        ng.alphaOpticalDepthD3D12, nullptr, &uav, frameCpuAt(kDirectNativeAlphaOpticalDepthUavSlot));
                    p2Bars[p2Count].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    p2Bars[p2Count].Transition = {
                        ng.alphaOpticalDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                    ++p2Count;
                }
                const bool canWaterRtNow =
                    (ng.waterRtSurfD3D12 != nullptr) &&
                    (ng.waterRtPrevReflD3D12 != nullptr) &&
                    (ng.waterRtHalfReflD3D12 != nullptr) &&
                    (firedodoGetActiveDxrQualityTier() >= 2u);
                if (canWaterRtNow)
                {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC wUav = {};
                    wUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    wUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                    st.directPresentDevice->CreateUnorderedAccessView(
                        ng.waterRtSurfD3D12, nullptr, &wUav, frameCpuAt(kDirectNativeWaterRtSurfUavSlot));
                    st.directPresentDevice->CreateUnorderedAccessView(
                        ng.waterRtPrevReflD3D12, nullptr, &wUav, frameCpuAt(kDirectNativeWaterRtPrevReflUavSlot));
                    p2Bars[p2Count].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    p2Bars[p2Count].Transition = {
                        ng.waterRtSurfD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                    ++p2Count;
                    p2Bars[p2Count].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    p2Bars[p2Count].Transition = {
                        ng.waterRtPrevReflD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                    ++p2Count;
                }
                const bool canSplitNow =
                    wantIndirectSplit &&
                    (ng.rasterDiffAmbD3D12 != nullptr) &&
                    (ng.rasterSpecIblD3D12 != nullptr);
                if (canSplitNow)
                {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC fUav = {};
                    fUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    fUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                    st.directPresentDevice->CreateUnorderedAccessView(
                        ng.rasterDiffAmbD3D12, nullptr, &fUav, frameCpuAt(kDirectNativeRasterDiffAmbUavSlot));
                    st.directPresentDevice->CreateUnorderedAccessView(
                        ng.rasterSpecIblD3D12, nullptr, &fUav, frameCpuAt(kDirectNativeRasterSpecIblUavSlot));
                    p2Bars[p2Count].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    p2Bars[p2Count].Transition = {
                        ng.rasterDiffAmbD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                    ++p2Count;
                    p2Bars[p2Count].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    p2Bars[p2Count].Transition = {
                        ng.rasterSpecIblD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                    ++p2Count;
                }
                if (p2Count > 0u)
                {
                    cmdList->ResourceBarrier(p2Count, p2Bars);
                    ++perf.resourceBarrierCalls;
                    perf.resourceTransitionsCount += p2Count;
                }
                if (ng.alphaOpticalDepthD3D12)
                {
                    const UINT zeroU[4] = {0u, 0u, 0u, 0u};
                    cmdList->ClearUnorderedAccessViewUint(
                        frameGpuAt(kDirectNativeAlphaOpticalDepthUavSlot), clearCpuAt(0u),
                        ng.alphaOpticalDepthD3D12, zeroU, 0u, nullptr);
                    ng.alphaOpticalDepthValidThisFrame = true;
                }
                if (canSplitNow)
                {
                    const float zeroF[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    cmdList->ClearUnorderedAccessViewFloat(
                        frameGpuAt(kDirectNativeRasterDiffAmbUavSlot), clearCpuAt(1u),
                        ng.rasterDiffAmbD3D12, zeroF, 0u, nullptr);
                    cmdList->ClearUnorderedAccessViewFloat(
                        frameGpuAt(kDirectNativeRasterSpecIblUavSlot), clearCpuAt(2u),
                        ng.rasterSpecIblD3D12, zeroF, 0u, nullptr);
                    ng.indirectSplitValidThisFrame = true;
                    ng.ptReplaceIndirectActiveThisFrame = wantPtReplaceIndirect;
                    firedodoSetCurrentFrameIndirectSplitValid(true);
                    firedodoSetCurrentFramePtReplaceIndirectActive(wantPtReplaceIndirect);
                }
                if (canWaterRtNow)
                {
                    const float zeroF[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    cmdList->ClearUnorderedAccessViewFloat(
                        frameGpuAt(kDirectNativeWaterRtSurfUavSlot), clearCpuAt(3u),
                        ng.waterRtSurfD3D12, zeroF, 0u, nullptr);
                    cmdList->ClearUnorderedAccessViewFloat(
                        frameGpuAt(kDirectNativeWaterRtPrevReflUavSlot), clearCpuAt(4u),
                        ng.waterRtPrevReflD3D12, zeroF, 0u, nullptr);
                    ng.waterRtTargetsValidThisFrame = true;
                }
            }
        }
        // Skin Steg 4: Allocate & clear the R11G11B10_FLOAT direct-only skin specular+fuzz UAV
        // whenever SSSS + RenderSkinDirectSpecLayer are active (independent of DXR so pure raster gets it too).
        const bool wantSkinDirectSpecThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
            bindlessActiveThisFrame &&
            pktSettings.renderUseSss && pktSettings.renderUseScreenSpaceSss &&
            pktSettings.renderSkinDirectSpecLayer &&
            pktSettings.skinScatterStrength() > 1e-3f;
        if (wantSkinDirectSpecThisFrame &&
            ensureDirectNativeSkinDirectSpecTargetLocked(st, renderW, renderH) &&
            ng.skinDirectSpecOverlayD3D12 != nullptr &&
            ng.skinDirectSpecClearCpuHeap != nullptr &&
            st.directPresentSrvHeap != nullptr &&
            st.directPresentSrvDescriptorSize != 0u)
        {
            bindUnifiedDescriptorHeaps(cmdList, st.directPresentSrvHeap, ng.bindlessSamplerHeap, &perf);
            const U32 skinSpecSlotIdx = slot * kDirectNativeSrvHeapDescriptors + kDirectNativeSkinDirectSpecUavSlot;
            D3D12_CPU_DESCRIPTOR_HANDLE skinSpecCpu = st.directPresentSrvHeap->GetCPUDescriptorHandleForHeapStart();
            skinSpecCpu.ptr += static_cast<SIZE_T>(skinSpecSlotIdx) * st.directPresentSrvDescriptorSize;
            D3D12_GPU_DESCRIPTOR_HANDLE skinSpecGpu = st.directPresentSrvHeap->GetGPUDescriptorHandleForHeapStart();
            skinSpecGpu.ptr += static_cast<UINT64>(skinSpecSlotIdx) * st.directPresentSrvDescriptorSize;
            D3D12_UNORDERED_ACCESS_VIEW_DESC skinSpecUav = {};
            skinSpecUav.Format = DXGI_FORMAT_R11G11B10_FLOAT;
            skinSpecUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(
                ng.skinDirectSpecOverlayD3D12, nullptr, &skinSpecUav, skinSpecCpu);
            D3D12_RESOURCE_BARRIER skinSpecPreBar = {};
            skinSpecPreBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            skinSpecPreBar.Transition = {
                ng.skinDirectSpecOverlayD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
            cmdList->ResourceBarrier(1u, &skinSpecPreBar);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
            const float zeroF[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            cmdList->ClearUnorderedAccessViewFloat(
                skinSpecGpu,
                ng.skinDirectSpecClearCpuHeap->GetCPUDescriptorHandleForHeapStart(),
                ng.skinDirectSpecOverlayD3D12, zeroF, 0u, nullptr);
            ng.skinDirectSpecValidThisFrame = true;
        }
        else if (!wantSkinDirectSpecThisFrame && hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
                 ng.skinDirectSpecOverlayD3D12 != nullptr)
        {
            retireDirectNativeSkinDirectSpecTargetLocked(st);
        }
        if (st.directPresentFrameCbvMapped[slot] != nullptr)
        {
            auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
            // dxrPhase2Params.x: 0 = off, 1 = split targets active (Hybrid specular delta), 2 = full PT indirect replacement
            // dxrPhase2Params.z: kDirectNativeSkinDirectSpecUavSlot when Skin Steg 4 overlay is active, else 0
            mappedCb->dxrPhase2Params = {
                ng.ptReplaceIndirectActiveThisFrame ? 2.0f : (ng.indirectSplitValidThisFrame ? 1.0f : 0.0f),
                ng.alphaOpticalDepthValidThisFrame ? 1.0f : 0.0f,
                ng.skinDirectSpecValidThisFrame ? static_cast<float>(kDirectNativeSkinDirectSpecUavSlot) : 0.0f,
                ng.waterRtTargetsValidThisFrame ? 1.0f : 0.0f};
            mappedCb->airLightParams = {};
            firedodo_dxr_air_light::View airView{};
            ID3D12Resource* const airGrid = ng.ptReplaceIndirectActiveThisFrame ? firedodoGetDxrAirLight(airView) : nullptr;
            if (airGrid != nullptr && st.directPresentSrvHeap != nullptr && st.directPresentSrvDescriptorSize != 0u &&
                firedodo_dxr_air_light::cameraStayedNear(airView, pktCamOrigin[0], pktCamOrigin[1], pktCamOrigin[2]))
            {
                const U32 airSlot = kUnifiedPostPassesBase + kUnifiedDxrAirLightOffset;
                D3D12_CPU_DESCRIPTOR_HANDLE airHandle = st.directPresentSrvHeap->GetCPUDescriptorHandleForHeapStart();
                airHandle.ptr += static_cast<SIZE_T>(slot * kDirectNativeSrvHeapDescriptors + airSlot) * st.directPresentSrvDescriptorSize;
                D3D12_SHADER_RESOURCE_VIEW_DESC airSrv = {};
                airSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                airSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                airSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                airSrv.Texture3D.MipLevels = 1u;
                st.directPresentDevice->CreateShaderResourceView(airGrid, &airSrv, airHandle);
                mappedCb->airLightRows = firedodo_dxr_air_light::rowsForCamera(
                    airView, pktCamOrigin[0], pktCamOrigin[1], pktCamOrigin[2]);
                mappedCb->airLightParams = {
                    firedodoQueryDirectNativeDxrRoomLightEnough(), static_cast<float>(airSlot),
                    firedodoQueryDirectNativeDxrMinSkyLightShare(), firedodoQueryDirectNativeDxrRoomLightLevel()};
            }
        }

        if (preDrawSetupCpuStorage) { preDrawSetupCpuStorage->finish(); preDrawSetupCpuStorage.reset(); }
        phase1ASubmittedLists = {};
        phase1ASubmittedListCount = 0u;
        U64 phase1ABcnComputeSigVal = 0u;
        splitDxrSunShadowThisFrame =
            prePostDxr != nullptr &&
            prePostDxr->preLitCallback != nullptr &&
            !zeroGlStartupOrDisconnected &&
            prepassTargetsReadyThisFrame &&
            screenShadowPassReadyThisFrame &&
            st.directPresentWorldStarted &&
            (swapChainBackBuffer != nullptr || frameSnapshotFlag) &&
            !frameCubeSnapshotFlag &&
            pktSettings.renderDirectXRaytracing &&
            pktSettings.renderDxrTraceShadowMask &&
            (sceneBuffersReady || mainImpostorBillboardCount > 0u) &&
            st.directPresentFence != nullptr &&
            st.directPresentFenceValue < UINT64_MAX - 4u;
        if (!splitDxrSunShadowThisFrame)
        {
            recordMultiClAndSerialScene();
        }
        else
        {
            if (!recordMultiClAndSerialScenePhase1A())
            {
                return false;
            }
            // Wait early async-copy / GPU-BCn / scene-compute queues and emit pending SRV transitions on Phase 1A cmdList.
            {
                if (asyncCopySubmittedEarly || bcnComputeSubmittedEarly)
                {
                    if (frameWorldMediaSrvSlotSnap != 0u && st.worldMedia.slot < kDirectNativeWorldTexSlotCount)
                    {
                        noteWorldTexUploadReferencedForAsyncSync(st.worldMedia.slot);
                    }
                    if (pktSelectionFaceOverlay.indexCount != 0u && pktSelectionFaceOverlay.textureSlot != 0u)
                    {
                        noteWorldTexUploadReferencedForAsyncSync(
                            firedodoWorldTexSrvSlotToPoolIdx(pktSelectionFaceOverlay.textureSlot));
                    }
                    if (recordedMediaRefreshes)
                    {
                        asyncCopyBatchReferencedByFrame.store(true, std::memory_order_relaxed);
                        gpuBcnBatchReferencedByFrame.store(true, std::memory_order_relaxed);
                    }
                }
                bool waitEarlyCopyOnQueue = false;
                bool waitEarlyBcnOnQueue = false;
                static thread_local std::vector<D3D12_RESOURCE_BARRIER> sPhase1AAsyncToSrvBars;
                sPhase1AAsyncToSrvBars.clear();
                if (asyncCopySubmittedEarly && !sAsyncCopyToSrvItems.empty())
                {
                    const bool copyDone = (ng.copyFence && ng.copyFence->GetCompletedValue() >= earlyAsyncCopySigVal);
                    const bool copyRef = asyncCopyBatchReferencedByFrame.load(std::memory_order_relaxed);
                    if (copyRef || copyDone)
                    {
                        waitEarlyCopyOnQueue = (copyRef && !copyDone);
                        for (const auto& item : sAsyncCopyToSrvItems)
                        {
                            D3D12_RESOURCE_BARRIER toSrv = {};
                            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            toSrv.Transition = {item.resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                            sPhase1AAsyncToSrvBars.push_back(toSrv);
                        }
                    }
                    else
                    {
                        for (const auto& item : sAsyncCopyToSrvItems)
                        {
                            if (item.wi < kDirectNativeWorldTexSlotCount)
                            {
                                deferredAsyncTexToSrvMask[item.wi / 64u] |= U64{1} << (item.wi % 64u);
                                try { ng.deferredAsyncTexToSrvBarriers.push_back({item.wi, item.resource, earlyAsyncCopySigVal, false}); }
                                catch (...) { waitEarlyCopyOnQueue = true; }
                            }
                        }
                    }
                }
                if (bcnComputeSubmittedEarly && !sBcnComputeToSrvItems.empty())
                {
                    const bool bcnDone = (ng.bcnComputeFence && ng.bcnComputeFence->GetCompletedValue() >= earlyBcnComputeSigVal);
                    const bool bcnRef = gpuBcnBatchReferencedByFrame.load(std::memory_order_relaxed);
                    if (bcnRef || bcnDone)
                    {
                        waitEarlyBcnOnQueue = (bcnRef && !bcnDone);
                        for (const auto& item : sBcnComputeToSrvItems)
                        {
                            D3D12_RESOURCE_BARRIER toSrv = {};
                            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            toSrv.Transition = {item.resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                            sPhase1AAsyncToSrvBars.push_back(toSrv);
                        }
                    }
                    else
                    {
                        for (const auto& item : sBcnComputeToSrvItems)
                        {
                            if (item.wi < kDirectNativeWorldTexSlotCount)
                            {
                                deferredAsyncTexToSrvMask[item.wi / 64u] |= U64{1} << (item.wi % 64u);
                                try { ng.deferredAsyncTexToSrvBarriers.push_back({item.wi, item.resource, earlyBcnComputeSigVal, true}); }
                                catch (...) { waitEarlyBcnOnQueue = true; }
                            }
                        }
                    }
                }
                if (!sPhase1AAsyncToSrvBars.empty())
                {
                    cmdList->ResourceBarrier(static_cast<UINT>(sPhase1AAsyncToSrvBars.size()), sPhase1AAsyncToSrvBars.data());
                    ++perf.resourceBarrierCalls;
                    perf.resourceTransitionsCount += static_cast<U32>(sPhase1AAsyncToSrvBars.size());
                }
                HRESULT p1aCloseHr = unsubmittedGuard.close(cmdList);
                unsubmittedGuard.closed = true;
                sDirectNativeCmdListOpen = false;
                for (U32 wi = 0u; wi < unsubmittedGuard.openWorkerCount; ++wi)
                {
                    if (unsubmittedGuard.openWorkerLists[wi])
                    {
                        const HRESULT wHr = unsubmittedGuard.close(unsubmittedGuard.openWorkerLists[wi]);
                        if (SUCCEEDED(p1aCloseHr) && FAILED(wHr)) p1aCloseHr = wHr;
                        unsubmittedGuard.openWorkerLists[wi] = nullptr;
                    }
                }
                unsubmittedGuard.openWorkerCount = 0u;
                HRESULT copyCloseHr = S_OK;
                if (!asyncCopySubmittedEarly && ng.copyCmdListOpen && ng.copyCmdList)
                {
                    copyCloseHr = ng.copyCmdList->Close();
                    ng.copyCmdListOpen = false;
                }
                HRESULT bcnCloseHr = S_OK;
                if (!bcnComputeSubmittedEarly && ng.bcnComputeCmdListOpen && ng.bcnComputeCmdList)
                {
                    bcnCloseHr = ng.bcnComputeCmdList->Close();
                    ng.bcnComputeCmdListOpen = false;
                }
                if (FAILED(p1aCloseHr) ||
                    (!asyncCopySubmittedEarly && asyncCopyRecordedCount > 0u && FAILED(copyCloseHr)) ||
                    (!bcnComputeSubmittedEarly && gpuBcnComputeRecordedCount > 0u && FAILED(bcnCloseHr)))
                {
                    return false;
                }
                if (asyncCopySubmittedEarly)
                {
                    if (waitEarlyCopyOnQueue && ng.copyFence && ng.copyFence->GetCompletedValue() < earlyAsyncCopySigVal &&
                        FAILED(st.directPresentQueue->Wait(ng.copyFence, earlyAsyncCopySigVal)))
                    {
                        (void)drainDirectNativeAsyncCopyQueueLocked(st, "p1a-early-copy-wait-fail", true);
                        return false;
                    }
                }
                else if (asyncCopyRecordedCount > 0u)
                {
                    ID3D12CommandList* copyLists[] = {ng.copyCmdList};
                    ng.copyQueue->ExecuteCommandLists(1u, copyLists);
                    const U64 copySigVal = ++ng.copyFenceValue;
                    ng.copySlotFenceValues[slot] = copySigVal;
                    if (FAILED(ng.copyQueue->Signal(ng.copyFence, copySigVal)) ||
                        FAILED(st.directPresentQueue->Wait(ng.copyFence, copySigVal)))
                    {
                        (void)drainDirectNativeAsyncCopyQueueLocked(st, "p1a-copy-sync-fail", true);
                        return false;
                    }
                    ng.asyncCopyTexturesUploaded += asyncCopyRecordedCount;
                    ng.asyncCopyBytesUploaded += asyncCopyRecordedBytes;
                    ++perf.executeCommandListsCount;
                }
                if (bcnComputeSubmittedEarly)
                {
                    phase1ABcnComputeSigVal = earlyBcnComputeSigVal;
                    if (waitEarlyBcnOnQueue && ng.bcnComputeFence && ng.bcnComputeFence->GetCompletedValue() < earlyBcnComputeSigVal &&
                        FAILED(st.directPresentQueue->Wait(ng.bcnComputeFence, earlyBcnComputeSigVal)))
                    {
                        (void)drainDirectNativeGpuBcnQueueLocked(st, "p1a-early-bcn-wait-fail", true);
                        return false;
                    }
                }
                else if (gpuBcnComputeRecordedCount > 0u)
                {
                    ID3D12CommandList* bcnLists[] = {ng.bcnComputeCmdList};
                    ng.bcnComputeQueue->ExecuteCommandLists(1u, bcnLists);
                    phase1ABcnComputeSigVal = ++ng.bcnComputeFenceValue;
                    ng.bcnComputeSlotFenceValues[slot] = phase1ABcnComputeSigVal;
                    ng.bcnLastSubmitFrame = activeViewerFrameCount64();
                    ng.bcnLastSubmitTime = std::chrono::steady_clock::now();
                    if (FAILED(ng.bcnComputeQueue->Signal(ng.bcnComputeFence, phase1ABcnComputeSigVal)) ||
                        FAILED(st.directPresentQueue->Wait(ng.bcnComputeFence, phase1ABcnComputeSigVal)))
                    {
                        (void)drainDirectNativeGpuBcnQueueLocked(st, "p1a-bcn-sync-fail", true);
                        return false;
                    }
                    ++perf.executeCommandListsCount;
                }
                if (preGfxComputeSubmitted && ng.sceneComputeFence && preGfxComputeSigVal > 0u)
                {
                    if (ng.sceneComputeFence->GetCompletedValue() < preGfxComputeSigVal &&
                        FAILED(st.directPresentQueue->Wait(ng.sceneComputeFence, preGfxComputeSigVal)))
                    {
                        (void)drainDirectNativeSceneComputeQueueLocked(st, "p1a-pregfx-wait-fail", true);
                        return false;
                    }
                }
                asyncCopyRecordedCount = 0u;
                gpuBcnComputeRecordedCount = 0u;
                asyncCopySubmittedEarly = false;
                bcnComputeSubmittedEarly = false;
                preGfxComputeSubmitted = false;
                unsubmittedGuard.earlyCopySubmitted = false;
                unsubmittedGuard.earlyBcnSubmitted = false;
                unsubmittedGuard.earlyPreGfxComputeSubmitted = false;
                sAsyncCopyToSrvItems.clear();
                sBcnComputeToSrvItems.clear();

                std::array<ID3D12CommandList*, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists + 1u> p1aExec{};
                for (U32 li = 0u; li < submitSceneListCount; ++li)
                {
                    p1aExec[li] = submitSceneLists[li];
                    phase1ASubmittedLists[li] = submitSceneLists[li];
                }
                phase1ASubmittedListCount = submitSceneListCount;
                st.directPresentQueue->ExecuteCommandLists(submitSceneListCount, p1aExec.data());
                ++perf.executeCommandListsCount;
                const U64 phase1AFence = ++st.directPresentFenceValue;
                if (FAILED(st.directPresentQueue->Signal(st.directPresentFence, phase1AFence)))
                {
                    return false;
                }
                ng.dxrInstanceCountSlot[slot] = preparedDxrInstanceCount;
                ng.dxrSlotInvViewProj[slot] = rasterInvViewProj;
                ng.dxrSlotViewProj[slot] = rasterViewProj;
                const U64 preLitTargetSerial = st.directPresentFrameSerial + 1u;
                publishSubmittedDxrStaticSnapshot(preLitTargetSerial, phase1AFence);
                st.dxrPrePostActiveSlotValid = true;
                st.dxrPrePostActiveSlot = slot;
                st.dxrPrePostTargetSerial = preLitTargetSerial;
                ID3D12Resource* curDxrSunShadowTex = nullptr;
                {
                    const auto tPreLit0 = std::chrono::steady_clock::now();
                    prePostDxr->preLitCallback(prePostDxr->context, preLitTargetSerial, &curDxrSunShadowTex);
                    const auto tPreLit1 = std::chrono::steady_clock::now();
                    perf.cpuDxrCallbackMs += std::chrono::duration<double, std::milli>(tPreLit1 - tPreLit0).count();
                }
                st.dxrPrePostActiveSlotValid = false;

                ID3D12Resource* validCurSunTex = nullptr;
                if (curDxrSunShadowTex != nullptr)
                {
                    const D3D12_RESOURCE_DESC sunDesc = curDxrSunShadowTex->GetDesc();
                    if (sunDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                        sunDesc.Width == static_cast<UINT64>(renderW) &&
                        sunDesc.Height == renderH)
                    {
                        validCurSunTex = curDxrSunShadowTex;
                    }
                }
                D3D12_SHADER_RESOURCE_VIEW_DESC preSunSrv = {};
                preSunSrv.Format = (validCurSunTex != nullptr)
                    ? validCurSunTex->GetDesc().Format
                    : DXGI_FORMAT_R16G16_FLOAT;
                preSunSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                preSunSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                preSunSrv.Texture2D.MipLevels = 1u;
                st.directPresentDevice->CreateShaderResourceView(
                    validCurSunTex, &preSunSrv,
                    unifiedSvCpuHandle(
                        st.directPresentSrvHeap,
                        st.directPresentSrvDescriptorSize,
                        slot,
                        kUnifiedPostPassesBase + kUnifiedScreenShadowOffset,
                        3u));
                screenShadowPrevDxrTexThisFrame = validCurSunTex;
                screenShadowIsCurrentFrameDxrThisFrame = (validCurSunTex != nullptr);
                screenShadowCurLinDepthTexThisFrame = nullptr;
                screenShadowPrevLinDepthValidThisFrame = false;

                if (!recordMultiClAndSerialScenePhase1B())
                {
                    return false;
                }
                unsubmittedGuard.list = ng.dxrPreLitPhase1BCmdList;
                unsubmittedGuard.closed = false;
            }
        }
        NativeSceneCpuPhaseScope sceneEpilogueCpu(cpuProbe, CpuPhase::SceneEpilogue);
        if (ng.alphaOpticalDepthValidThisFrame || ng.indirectSplitValidThisFrame ||
            ng.waterRtTargetsValidThisFrame || ng.skinDirectSpecValidThisFrame)
        {
            D3D12_RESOURCE_BARRIER p2DoneBars[6] = {};
            UINT p2DoneCount = 0u;
            if (ng.alphaOpticalDepthValidThisFrame && ng.alphaOpticalDepthD3D12)
            {
                p2DoneBars[p2DoneCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                p2DoneBars[p2DoneCount].Transition = {
                    ng.alphaOpticalDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                ++p2DoneCount;
            }
            if (ng.waterRtTargetsValidThisFrame && ng.waterRtSurfD3D12 && ng.waterRtPrevReflD3D12)
            {
                p2DoneBars[p2DoneCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                p2DoneBars[p2DoneCount].Transition = {
                    ng.waterRtSurfD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                ++p2DoneCount;
                p2DoneBars[p2DoneCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                p2DoneBars[p2DoneCount].Transition = {
                    ng.waterRtPrevReflD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                ++p2DoneCount;
            }
            if (ng.indirectSplitValidThisFrame && ng.rasterDiffAmbD3D12 && ng.rasterSpecIblD3D12)
            {
                p2DoneBars[p2DoneCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                p2DoneBars[p2DoneCount].Transition = {
                    ng.rasterDiffAmbD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                ++p2DoneCount;
                p2DoneBars[p2DoneCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                p2DoneBars[p2DoneCount].Transition = {
                    ng.rasterSpecIblD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                ++p2DoneCount;
            }
            if (ng.skinDirectSpecValidThisFrame && ng.skinDirectSpecOverlayD3D12)
            {
                p2DoneBars[p2DoneCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                p2DoneBars[p2DoneCount].Transition = {
                    ng.skinDirectSpecOverlayD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++p2DoneCount;
            }
            if (p2DoneCount > 0u)
            {
                epilogueCmdList->ResourceBarrier(p2DoneCount, p2DoneBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += p2DoneCount;
            }
        }

        bool mipFeedbackCopiedThisFrame = false;
        if (mipFeedbackRecordedThisFrame)
        {
            auto& ngFb = nextGenState();
            if (ngFb.mipFeedbackBuf && ngFb.mipFeedbackReadback[slot])
            {
                D3D12_RESOURCE_BARRIER toCopySrc{};
                toCopySrc.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toCopySrc.Transition.pResource = ngFb.mipFeedbackBuf;
                toCopySrc.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toCopySrc.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                toCopySrc.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                epilogueCmdList->ResourceBarrier(1u, &toCopySrc);

                epilogueCmdList->CopyResource(ngFb.mipFeedbackReadback[slot], ngFb.mipFeedbackBuf);

                D3D12_RESOURCE_BARRIER toCommon{};
                toCommon.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toCommon.Transition.pResource = ngFb.mipFeedbackBuf;
                toCommon.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toCommon.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                toCommon.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                epilogueCmdList->ResourceBarrier(1u, &toCommon);

                perf.resourceBarrierCalls += 2u;
                perf.resourceTransitionsCount += 2u;
                mipFeedbackCopiedThisFrame = true;
            }
        }

        ng.wave2bAdditiveAlphaDrawsLastFrame.store(
            totalWaveBAdditiveAlphaDrawsThisFrame, std::memory_order_relaxed);
        ng.wave2bWaterExclusionDrawsLastFrame.store(
            totalWaveBWaterExclusionDrawsThisFrame, std::memory_order_relaxed);
        ng.wave2bWaterPreAlphaCopiesLastFrame.store(
            totalWaveBWaterPreAlphaCopiesThisFrame, std::memory_order_relaxed);
        ng.wave2bPlanarMirrorRenderedLastFrame.store(
            totalWaveBPlanarMirrorRenderedThisFrame, std::memory_order_relaxed);
        if (totalWaveBPlanarMirrorRenderedThisFrame > 0u)
        {
            ng.wave2bPlanarMirrorPassesTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        static const bool traceMirrors = [] {
            const char* value = std::getenv("FIREDODO_D3D12_TRACE_MIRRORS");
            return value && std::strcmp(value, "1") == 0;
        }();
        static thread_local std::chrono::steady_clock::time_point nextMirrorTrace;
        if (traceMirrors && !frameSnapshotFlag && !frameCubeSnapshotFlag && !zeroGlStartupOrDisconnected &&
            std::chrono::steady_clock::now() >= nextMirrorTrace)
        {
            nextMirrorTrace = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            LL_INFOS("FiredodoMirrorTrace") << "pass frame=" << pktFrameIndex
                << " planarActive=" << pktPlanarMirrorActive << " targetsReady=" << planarMirrorTargetsReadyThisFrame
                << " recorded=" << (totalWaveBPlanarMirrorRenderedThisFrame != 0u)
                << " recordedTotal=" << ng.wave2bPlanarMirrorPassesTotal.load(std::memory_order_relaxed)
                << " activeCubeProbes=" << activeMultiProbeCubeCount << LL_ENDL;
        }
        if (totalWaveBWaterExclusionDrawsThisFrame > 0u)
        {
            ng.wave2bWaterExclusionPassesTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        ng.wave3cGtaoActiveLastFrame.store(
            totalWaveCGtaoExecutedThisFrame, std::memory_order_relaxed);
        if (totalWaveCGtaoExecutedThisFrame > 0u)
        {
            ng.wave3cGtaoPassesTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        else
        {
            ng.wave3cGtaoEffectLastFrame.store(0.0f, std::memory_order_relaxed);
        }
        ng.wave3cDebugAlphaDrawsLastFrame.store(
            totalWaveCDebugAlphaDrawsThisFrame, std::memory_order_relaxed);
        if (!ng.gtaoOcclusionInCommon && ng.gtaoOcclusionTex != nullptr)
        {
            ng.directTransientPool.transitionSlot(
                epilogueCmdList,
                firedodo_d3d12_render_graph::RgTransientSlot::GtaoOcclusion,
                firedodo_d3d12_render_graph::RgResourceAccess::Common,
                firedodo_d3d12_render_graph::RgQueueKind::Direct,
                ebActiveThisFrame,
                &perf.resourceBarrierCalls,
                &perf.resourceTransitionsCount);
            ng.gtaoOcclusionInCommon = true;
        }
        if (!waterExclInCommon.load(std::memory_order_relaxed) && ng.waterExclusionMaskD3D12 != nullptr)
        {
            ng.directTransientPool.transitionSlot(
                epilogueCmdList,
                firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion,
                firedodo_d3d12_render_graph::RgResourceAccess::Common,
                firedodo_d3d12_render_graph::RgQueueKind::Direct,
                ebActiveThisFrame,
                &perf.resourceBarrierCalls,
                &perf.resourceTransitionsCount);
            waterExclInCommon.store(true, std::memory_order_relaxed);
        }
        st.lastPreWaterBodyDepthDraws = totalFas19PreWaterBodyDepthDrawsThisFrame;
        st.lastShoreDepthSaved = totalFas19ShoreDepthSavedThisFrame;
        st.lastCsmStaticCacheHitMask = pendingStaticShadowHitMask;
        sFas19Telemetry.preWaterBodyDepthDrawsLastFrame.store(
            totalFas19PreWaterBodyDepthDrawsThisFrame, std::memory_order_relaxed);
        sFas19Telemetry.shoreDepthSavedLastFrame.store(
            totalFas19ShoreDepthSavedThisFrame ? 1u : 0u, std::memory_order_relaxed);
        if (totalFas19ShoreDepthSavedThisFrame)
        {
            sFas19Telemetry.shoreDepthCopiesTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        sFas19Telemetry.csmStaticCacheHitMaskLastFrame.store(
            pendingStaticShadowHitMask, std::memory_order_relaxed);
        sFas19Telemetry.csmDynamicOverlayDrawsLastFrame.store(
            totalFas19CsmDynamicOverlayDrawsThisFrame, std::memory_order_relaxed);
        sFas19Telemetry.parallelSceneRecordWorkersUsedLastFrame.store(
            parallelSceneWorkersUsedThisFrame, std::memory_order_relaxed);
        if (swapChainBackBuffer != nullptr &&
            sSuppressSwapChainPresentForSnapshot.load(std::memory_order_acquire))
        {
            ng.wave3cSwapChainPresentsDuringSuppressedTotal.fetch_add(1u, std::memory_order_relaxed);
        }

        uiLayerRtv = directPresentUiLayerRtv(st.directPresentDevice, st.directPresentRtvHeap);
        const auto compositeRtv = directPresentCompositeRtv(st.directPresentDevice, st.directPresentRtvHeap);

        bool dlssEvaluatedThisFrame = false;
        const bool canRunDlssHdrThisFrame =
            dlssPreparedThisFrame &&
            hdrWorldColor &&
            !zeroGlStartupOrDisconnected &&
            st.directPresentWorldHdrD3D12 != nullptr &&
            st.directPresentWorldHdrUpscaledD3D12 != nullptr &&
            st.directPresentDepthD3D12 != nullptr &&
            prepassTargetsReadyThisFrame &&
            ng.directPresentVelocityD3D12 != nullptr;
        const bool canRunFsr3HdrThisFrame =
            fsr3PreparedThisFrame &&
            !canRunDlssHdrThisFrame &&
            hdrWorldColor &&
            !zeroGlStartupOrDisconnected &&
            st.directPresentWorldHdrD3D12 != nullptr &&
            st.directPresentWorldHdrUpscaledD3D12 != nullptr &&
            st.directPresentDepthD3D12 != nullptr &&
            prepassTargetsReadyThisFrame &&
            ng.directPresentVelocityD3D12 != nullptr;
        ID3D12Resource* reactiveMaskForDlss = nullptr;
        D3D12_RESOURCE_STATES reactiveMaskStateForDlss = D3D12_RESOURCE_STATE_COMMON;

        // Note: GPU precipitation now renders Post-DLSS/TAA in recordDirectNativeVrsTaaAndPostTonemapLocked
        // (full output resolution linear HDR with software world-depth test) so DLSS-RR / DLSS SR / TAA
        // never erase thin rain/snow streaks during camera motion.

        {
            DirectNativeDlssReactiveMaskContext reactCtx{
                st, ng, perf, epilogueCmdList, preAlphaHdrSnapshotRecorded,
                reactiveMaskForDlss, reactiveMaskStateForDlss, slot, renderW, renderH,
                canRunDlssHdrThisFrame || canRunFsr3HdrThisFrame, hasSortedAlphaForReactive, wantDlssReactiveMask, ebActiveThisFrame};
            recordDirectNativeDlssReactiveMaskLocked(reactCtx);
        }

        // Stamp mirror-receiver PASS_ALPHA draws into Depth + ThinGBuffer + Velocity AFTER Pass_TransparentAlpha
        // (so backing walls behind low-alpha glass mirrors are already rendered & blended in HDR color) and BEFORE
        // prePostDxr / DLSS-RR so hardware DXR traces mirror rays off the glass surface and DLSS-RR gets mirror guides!
        stampMirrorReceiverAlphaPrepass();

        // Resolve world depth into uiDsv at end of Stage 1 while st.directPresentDepthD3D12 is in DEPTH_WRITE
        // and BEFORE Async DXR or Async Epilogue Compute reads depth read-only, enabling parallel Direct UI recording.
        uiDepthResolvedThisFrame = false;
        bool uiLayerRecordedThisFrame = false;
        bool ranDxrUiOverlapThisFrame = false;
        bool ranAsyncEpilogueUiOverlapThisFrame = false;
        ID3D12GraphicsCommandList* uiOverlapListSubmitted = nullptr;
        {
            DirectNativeResolveDepthToUiContext resDepthCtx{
                st, ng, perf, epilogueCmdList, outputVpDesc, outputScissor, uiDsv, slot,
                renderW, renderH, width, height, zeroGlStartupOrDisconnected,
                scaledWorldRender, reverseMainDepthPrepass, uiDepthResolvedThisFrame};
            recordDirectNativeResolveWorldDepthToUiDsvLocked(resDepthCtx);
        }
        ng.wave3cUiDepthResolvedLastFrame.store(uiDepthResolvedThisFrame ? 1u : 0u, std::memory_order_relaxed);


        bool cameraExportPublishedThisFrame = false;
        auto publishExportedCameraHistoryOnce = [&]() noexcept {
            if (cameraExportPublishedThisFrame || frameCubeSnapshotFlag)
            {
                return;
            }
            cameraExportPublishedThisFrame = true;
            if (prepassTargetsReadyThisFrame)
            {
                const float curFwdX = -pktViewMatrix[8];
                const float curFwdY = -pktViewMatrix[9];
                const float curFwdZ = -pktViewMatrix[10];
                const float curProjScaleY = std::fabs(pktProjMatrix[5]);
                bool camCut = !ng.hasPrevCameraHistory || (pktLocalProbeSceneRegion != ng.prevWorldRegion);
                std::array<float, 16> prevVpCurrCam = unjitteredViewProj;
                if (!camCut)
                {
                    const float dCamX = pktCamOrigin[0] - ng.prevCameraOrigin[0];
                    const float dCamY = pktCamOrigin[1] - ng.prevCameraOrigin[1];
                    const float dCamZ = pktCamOrigin[2] - ng.prevCameraOrigin[2];
                    const float dCamSq = dCamX * dCamX + dCamY * dCamY + dCamZ * dCamZ;
                    // R79 (C7): Flag hard camera cuts only on large teleports/snaps (>16m, >75 deg, >25% FOV);
                    // normal fast orbit turns and brief frame hitches stay exact under rigid-body reprojection.
                    const float fwdDot =
                        curFwdX * ng.prevCameraForward[0] +
                        curFwdY * ng.prevCameraForward[1] +
                        curFwdZ * ng.prevCameraForward[2];
                    const bool fovCut = (ng.prevProjScaleY > 1e-4f && curProjScaleY > 1e-4f) &&
                        (std::fabs(curProjScaleY - ng.prevProjScaleY) / std::max(curProjScaleY, 1e-4f) > 0.25f);
                    const bool rotCut = std::isfinite(fwdDot) && (fwdDot < 0.2588f);
                    if (std::isfinite(dCamSq) && dCamSq <= (16.0f * 16.0f) && !rotCut && !fovCut)
                    {
                        const std::array<float, 16> currToPrevCamTranslate = {
                            1.0f, 0.0f, 0.0f, dCamX,
                            0.0f, 1.0f, 0.0f, dCamY,
                            0.0f, 0.0f, 1.0f, dCamZ,
                            0.0f, 0.0f, 0.0f, 1.0f};
                        prevVpCurrCam = multiplyMatrix4x4RowMajor(ng.prevUnjitteredViewProj, currToPrevCamTranslate);
                    }
                    else
                    {
                        camCut = true;
                    }
                }
                ng.exportedCameraCutReset = camCut ? 1u : 0u;
                ng.exportedReverseZ = reverseMainDepthPrepass;
                ng.exportedCurrProj = pktProjMatrix;
                ng.exportedClipToPrevClip = camCut
                    ? std::array<float, 16>{
                          1.0f, 0.0f, 0.0f, 0.0f,
                          0.0f, 1.0f, 0.0f, 0.0f,
                          0.0f, 0.0f, 1.0f, 0.0f,
                          0.0f, 0.0f, 0.0f, 1.0f}
                    : multiplyMatrix4x4RowMajor(prevVpCurrCam, unjitteredInvViewProj);

                ng.prevCameraOrigin = pktCamOrigin;
                ng.prevCameraForward = {curFwdX, curFwdY, curFwdZ};
                ng.prevProjScaleY = curProjScaleY;
                ng.prevUnjitteredViewProj = unjitteredViewProj;
                ng.prevWorldRegion = pktLocalProbeSceneRegion;
                ng.hasPrevCameraHistory = true;
                ng.renderedWorldTargetsValid = true;
                ng.renderedWorldWidth = renderW;
                ng.renderedWorldHeight = renderH;
                ng.prevHiZPyramidValid =
                    (hiZPredicationReady || (indirectActiveThisFrame && totalPrepassDraws > 0u));
            }
            else
            {
                ng.prevHiZPyramidValid = false;
                if (zeroGlStartupOrDisconnected)
                {
                    ng.renderedWorldTargetsValid = false;
                    ng.rrGuideFrameSerial = 0u;
                    ng.hasPrevCameraHistory = false;
                }
            }
        };

        auto commitSceneAndPrepassAfterExecute = [&](U64 retireFence, U64 guideSerial) noexcept {
            if (hiZPredicationReady)
            {
                masterSrvCacheState().nextGenPredicationInPredState = true;
            }
            if (recordedGpuDrawPacketCopy)
            {
                ng.gpuDrawPacketDefaultInSrvState = true;
            }
            if (recordedGpuCullBoundsCopy)
            {
                ng.gpuCullBoundsDefaultInSrvState = true;
            }
            if (recordedGpuSceneUpdatesThisFrame)
            {
                ng.gpuSceneDrawPacketsInSrvState = true;
                if (!asyncStage1CullThisFrame)
                {
                    ng.gpuSceneCullBoundsInSrvState = true;
                    ng.gpuSceneLodTableInSrvState = true;
                }
            }
            if (indirectActiveThisFrame && totalPrepassDraws > 0u)
            {
                ng.indirectVisFlagsInSrvState[0] = true;
                ng.indirectVisFlagsInSrvState[1] = true;
                ng.indirectGroupCountsInSrvState = true;
                ng.indirectGroupOffsetsInSrvState = true;
                ng.indirectBucketCountsInArgState = true;
                ng.indirectArgsInArgState = true;
            }
            ng.dxrInstanceCountSlot[slot] = preparedDxrInstanceCount;
            ng.dxrSlotInvViewProj[slot] = rasterInvViewProj;
            ng.dxrSlotViewProj[slot] = rasterViewProj;
            ng.phase11BindlessActive.store(bindlessActiveThisFrame ? 1u : 0u, std::memory_order_relaxed);
            ng.phase11IndirectActive.store(indirectActiveThisFrame ? 1u : 0u, std::memory_order_relaxed);
            ng.phase11IndirectBucketsDrawn.store(totalIndirectBucketsDrawnThisFrame, std::memory_order_relaxed);
            st.directPresentSubmissionUnfenced = true;
            for (const auto& rec : pendingWorldTexAllocs)
            {
                if (rec.oldTex)
                {
                    st.deferredReleaseQueue.push_back(
                        {rec.oldTex, retireFence, rec.oldRetireBytes, rec.oldAllocBytes});
                }
            }
            pendingWorldTexAllocs.clear();
            bool anyStaticShadowSliceCommitted = false;
            if (shadowsToRecord)
            {
                if (csmCanUseStaticShadowCache)
                {
                    sStaticShadowCache.staticShadowClearedInitMask |= csmDeferredInitClearMask;
                    sStaticShadowCache.directShadowSliceStaticSeedMask |= csmStaticCopyCascadeMask;
                    sStaticShadowCache.directShadowSliceDirtyByDynamicMask = static_cast<U8>(
                        (sStaticShadowCache.directShadowSliceDirtyByDynamicMask & ~csmStaticCopyCascadeMask) |
                        csmDynamicOverlayCascadeMask);
                }
                else
                {
                    sStaticShadowCache.directShadowSliceStaticSeedMask = 0u;
                    sStaticShadowCache.directShadowSliceDirtyByDynamicMask = 0u;
                }
            }
            for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
            {
                if (pendingStaticShadowSliceCommit[ci])
                {
                    anyStaticShadowSliceCommitted = true;
                    sStaticShadowCache.staticShadowClearedInitMask |= static_cast<U8>(1u << ci);
                    sStaticShadowCache.sliceStaticUploadedVerts[ci] = st.staticArenaGpuUploadedVerts;
                    sStaticShadowCache.sliceStaticUploadedIndices[ci] = st.staticArenaGpuUploadedIndices;
                    sStaticShadowCache.sliceStaticRecycleEpoch[ci] = firedodoQueryDirectNativeStaticArenaRecycleEpoch();
                    auto& sliceMeta = sStaticShadowCache.cascades[ci];
                    sliceMeta.valid = true;
                    sliceMeta.quantizedSunDir = curQuantizedSunDir;
                    sliceMeta.rtxReplaceShadowsActive = rtxReplaceShadowsActive;
                    sliceMeta.orthoRadiusMeters = static_cast<float>(
                        firedodoCsmCascadeOrthoRadiusMeters(
                            ci,
                            rtxReplaceShadowsActive,
                            std::clamp(pktSettings.renderRtxShadowClarity, 0.5f, 4.0f)));
                    sliceMeta.cachedViewProj = st.csmViewProj[ci];
                    sliceMeta.staticArenaUploadedGen = curStaticShadowArenaGen;
                    sliceMeta.castersHash = pendingStaticShadowHash[ci];
                    sliceMeta.maskedTexReadyHash = pendingStaticShadowMaskedTexHash[ci];
                    sliceMeta.movedStaticCasterMask = pendingStaticShadowMovedMask[ci];
                    sliceMeta.opaqueCasterCount = pendingStaticShadowOpaqueCount[ci];
                    sliceMeta.maskedCasterCount = pendingStaticShadowMaskedCount[ci];
                    sliceMeta.lastBakeFrame = st.directPresentFrameSerial;
                }
            }
            if (shadowsToRecord)
            {
                // Without stored maps every cascade draws all its casters in every frame.
                U8 drawnMaps = csmCanUseStaticShadowCache ? U8{0u} : StaticArenaCasterMotionTracker::kAllMaps;
                for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
                {
                    if (pendingStaticShadowSliceCommit[ci])
                    {
                        drawnMaps |= static_cast<U8>(1u << ci);
                    }
                }
                if (drawnMaps != 0u)
                {
                    const auto& frameDraws = *activeDrawsPtr;
                    const std::size_t listed = std::min(sDrawCsmCascadeMask.size(), sDrawEffectiveDynamicShadow.size());
                    sStaticCasterMotionTracker.noteStoredMapsDrawn(
                        frameDraws, sDrawShadowMapsWithout, drawnMaps,
                        [&](std::size_t di) noexcept -> bool {
                            if (di >= listed || sDrawCsmCascadeMask[di] == 0u ||
                                sDrawEffectiveDynamicShadow[di] != 0u)
                            {
                                return false;
                            }
                            return !gpuCsmIndirectActiveThisFrame ||
                                (sDrawCsmCascadeMask[di] &
                                 firedodo_d3d12_csm_indirect::kCsmCandEffectiveDynamic) == 0u;
                        });
                }
            }
            if (anyStaticShadowSliceCommitted)
            {
                sStaticShadowCache.staticVb = curStaticShadowVb;
                sStaticShadowCache.staticIb = curStaticShadowIb;
                sStaticShadowCache.pbrAuthoredMask = pbrAuthoredMaskSceneFlag;
            }
            st.directPresentCsmStaticShadowCacheD3D12 =
                sStaticShadowCache.directPresentStaticShadowCacheD3D12;
            st.csmStaticCacheCascades = sStaticShadowCache.cascades;
            if (projShadowsToRecord && projCanUseStaticShadowCache)
            {
                bool anyProjStaticSliceCommitted = false;
                for (U32 pi = 0u; pi < activeProjectorShadowCount; ++pi)
                {
                    if (pendingProjShadowSliceCommit[pi])
                    {
                        anyProjStaticSliceCommitted = true;
                        auto& dstMeta = sStaticProjectorShadowCache.slices[pi];
                        dstMeta = pendingProjShadowMeta[pi];
                        dstMeta.lastBakeFrame = st.directPresentFrameSerial;
                    }
                }
                if (anyProjStaticSliceCommitted)
                {
                    sStaticProjectorShadowCache.staticVb = curStaticShadowVb;
                    sStaticProjectorShadowCache.staticIb = curStaticShadowIb;
                    sStaticProjectorShadowCache.pbrAuthoredMask = pbrAuthoredMaskSceneFlag;
                }
            }
            if (recordedPbrBrdfLutUpload)
            {
                sPbrBrdfLut.submitted(retireFence);
            }
            if (recordedDefaultTexUpload)
            {
                st.directPresentDefaultTexUploadFence = retireFence;
                st.directPresentDefaultTexUploaded = true;
            }
            const U64 uploadedViewerFrame = activeViewerFrameCount64();
            {
                WorldTexRegistryLockGuard regLock(st);
                for (U32 ui = 0u; ui < recordedWorldTexUploadCount; ++ui)
                {
                    const auto& upload = recordedWorldTexUploads[ui];
                    const U32 wi = upload.slot;
                    sWorldBudgetEvictionHistory.uploaded(st.directPresentWorldTexKey[wi], st.directPresentFrameSerial,
                        st.directPresentWorldTexCpuStaging[wi].size());
                    if (!st.directPresentWorldTexDirty[wi])
                    {
                        clearWorldTexSlotDirtyAndStagingLocked(st, wi);
                    }
                    const bool deferredSrv =
                        wi < kDirectNativeWorldTexSlotCount &&
                        (deferredAsyncTexToSrvMask[wi / 64u] & (U64{1} << (wi % 64u))) != 0u;
                    st.directPresentWorldTexSubmittedExtent[wi] = upload.extent;
                    st.directPresentWorldTexFirstResidentMip[wi] = 0u;
                    st.directPresentWorldTexResourceInSrvState[wi] = !deferredSrv;
                    st.worldTexUploadedFrame[wi] = uploadedViewerFrame;
                    if (worldMipCohort)
                    {
                        sWorldTextureMipCohortUploadFrame[wi] = st.directPresentFrameSerial + 1u;
                        st.worldTexLastSubmittedFrame[wi] = 0u;
                    }
                    recordWorldTexDirtyResidencySlot(wi);
                    ++st.uploadedWorldTexturesCount;
                }
                if (recordedWorldTexUploadCount > 0u)
                {
                    bumpWorldTexResidencyMutationEpoch();
                }
                refreshDirtyWorldTexBacklogAtomicsLocked(st);
            }
            staticArenaBatch.commitAfterExecute(st, activePktSlot, retireFence);
            gpuSkinBatch.commitAfterExecute(st, retireFence);
            publishExportedCameraHistoryOnce();
            if ((swapChainBackBuffer || frameSnapshotFlag) && !frameCubeSnapshotFlag && !zeroGlStartupOrDisconnected &&
                prepassTargetsReadyThisFrame && prepassRanDraws)
            {
                ng.rrGuideFrameSerial = guideSerial;
            }
        };

        std::optional<NativeSceneCpuPhaseScope> dxrCpu;
        auto closeStage1AndSubmitAuxQueues = [&](
            U64& outBcnComputeSigVal, const NativeSceneCpuProbe* dxrCpuProbe = nullptr) noexcept -> bool {
            sceneEpilogueCpu.finish();
            stage1Cpu.finish();
            if (pixFrameScope.cmdList)
            {
                pixFrameScope.cmdList->EndEvent();
                pixFrameScope.cmdList = nullptr;
            }
            if (asyncCopySubmittedEarly || bcnComputeSubmittedEarly)
            {
                if (frameWorldMediaSrvSlotSnap != 0u && st.worldMedia.slot < kDirectNativeWorldTexSlotCount)
                {
                    noteWorldTexUploadReferencedForAsyncSync(st.worldMedia.slot);
                }
                if (pktSelectionFaceOverlay.indexCount != 0u && pktSelectionFaceOverlay.textureSlot != 0u)
                {
                    noteWorldTexUploadReferencedForAsyncSync(
                        firedodoWorldTexSrvSlotToPoolIdx(pktSelectionFaceOverlay.textureSlot));
                }
                if (recordedMediaRefreshes)
                {
                    asyncCopyBatchReferencedByFrame.store(true, std::memory_order_relaxed);
                    gpuBcnBatchReferencedByFrame.store(true, std::memory_order_relaxed);
                }
            }
            bool waitEarlyCopyOnQueue = false;
            bool waitEarlyBcnOnQueue = false;
            {
                static thread_local std::vector<D3D12_RESOURCE_BARRIER> sPendingAsyncToSrvBars;
                sPendingAsyncToSrvBars.clear();
                if (asyncCopySubmittedEarly && !sAsyncCopyToSrvItems.empty())
                {
                    const bool copyDone =
                        (ng.copyFence && ng.copyFence->GetCompletedValue() >= earlyAsyncCopySigVal);
                    const bool copyRef = asyncCopyBatchReferencedByFrame.load(std::memory_order_relaxed);
                    if (copyRef || copyDone)
                    {
                        waitEarlyCopyOnQueue = (copyRef && !copyDone);
                        for (const auto& item : sAsyncCopyToSrvItems)
                        {
                            D3D12_RESOURCE_BARRIER toSrv = {};
                            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            toSrv.Transition.pResource = item.resource;
                            toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                            toSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                            sPendingAsyncToSrvBars.push_back(toSrv);
                        }
                    }
                    else
                    {
                        for (const auto& item : sAsyncCopyToSrvItems)
                        {
                            if (item.wi < kDirectNativeWorldTexSlotCount)
                            {
                                deferredAsyncTexToSrvMask[item.wi / 64u] |= U64{1} << (item.wi % 64u);
                                try
                                {
                                    ng.deferredAsyncTexToSrvBarriers.push_back(
                                        {item.wi, item.resource, earlyAsyncCopySigVal, false});
                                }
                                catch (...)
                                {
                                    waitEarlyCopyOnQueue = true;
                                }
                            }
                        }
                    }
                }
                if (bcnComputeSubmittedEarly && !sBcnComputeToSrvItems.empty())
                {
                    const bool bcnDone =
                        (ng.bcnComputeFence && ng.bcnComputeFence->GetCompletedValue() >= earlyBcnComputeSigVal);
                    const bool bcnRef = gpuBcnBatchReferencedByFrame.load(std::memory_order_relaxed);
                    if (bcnRef || bcnDone)
                    {
                        waitEarlyBcnOnQueue = (bcnRef && !bcnDone);
                        for (const auto& item : sBcnComputeToSrvItems)
                        {
                            D3D12_RESOURCE_BARRIER toSrv = {};
                            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            toSrv.Transition.pResource = item.resource;
                            toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                            toSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                            sPendingAsyncToSrvBars.push_back(toSrv);
                        }
                    }
                    else
                    {
                        for (const auto& item : sBcnComputeToSrvItems)
                        {
                            if (item.wi < kDirectNativeWorldTexSlotCount)
                            {
                                deferredAsyncTexToSrvMask[item.wi / 64u] |= U64{1} << (item.wi % 64u);
                                try
                                {
                                    ng.deferredAsyncTexToSrvBarriers.push_back(
                                        {item.wi, item.resource, earlyBcnComputeSigVal, true});
                                }
                                catch (...)
                                {
                                    waitEarlyBcnOnQueue = true;
                                }
                            }
                        }
                    }
                }
                if (!sPendingAsyncToSrvBars.empty())
                {
                    cmdList->ResourceBarrier(
                        static_cast<UINT>(sPendingAsyncToSrvBars.size()),
                        sPendingAsyncToSrvBars.data());
                    ++perf.resourceBarrierCalls;
                    perf.resourceTransitionsCount += static_cast<U32>(sPendingAsyncToSrvBars.size());
                }
            }

            const auto closeStage1List = [&](ID3D12GraphicsCommandList* recorded, bool last) noexcept {
                if (!dxrCpuProbe || !last) return unsubmittedGuard.close(recorded);
                if (sceneProbe.closing) sceneProbe.closing(sceneProbe.context, recorded);
                // The fixture's coarse DXR interval starts at the final closing
                // notification, before the D3D12 Close call.
                dxrCpu.emplace(dxrCpuProbe, CpuPhase::DxrCpu);
                NativeSceneCpuPhaseScope closeCpu(dxrCpuProbe, CpuPhase::DxrStage1Close);
                return recorded->Close();
            };
            if (csmCpuTrace) csmCpuTrace->stage1Close.beginNs = csmCpuTrace->now();
            ID3D12GraphicsCommandList* const mainStage1CloseList =
                unsubmittedGuard.list ? unsubmittedGuard.list : cmdList;
            HRESULT closeHr = closeStage1List(mainStage1CloseList, unsubmittedGuard.openWorkerCount == 0u);
            unsubmittedGuard.closed = true;
            sDirectNativeCmdListOpen = false;
            for (U32 wi = 0u; wi < unsubmittedGuard.openWorkerCount; ++wi)
            {
                if (unsubmittedGuard.openWorkerLists[wi])
                {
                    const HRESULT wCloseHr = closeStage1List(
                        unsubmittedGuard.openWorkerLists[wi], wi + 1u == unsubmittedGuard.openWorkerCount);
                    if (SUCCEEDED(closeHr) && FAILED(wCloseHr))
                    {
                        closeHr = wCloseHr;
                    }
                    unsubmittedGuard.openWorkerLists[wi] = nullptr;
                }
            }
            unsubmittedGuard.openWorkerCount = 0u;
            if (csmCpuTrace) csmCpuTrace->stage1Close.endNs = csmCpuTrace->now();
            NativeSceneCpuPhaseScope auxCpu(dxrCpuProbe, CpuPhase::DxrAuxSubmit);
            HRESULT copyCloseHr = S_OK;
            if (!asyncCopySubmittedEarly && ng.copyCmdListOpen && ng.copyCmdList)
            {
                if (asyncCopyRecordedCount > 0u && ng.copyTsQueryHeap && ng.copyTsReadback)
                {
                    const U32 tsBase = slot * DirectNativeNextGenState::kCopyTsSlotsPerFrame;
                    ng.copyCmdList->EndQuery(
                        ng.copyTsQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        tsBase + 1u);
                    ng.copyCmdList->ResolveQueryData(
                        ng.copyTsQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        tsBase + 0u,
                        2u,
                        ng.copyTsReadback,
                        static_cast<UINT64>(tsBase + 0u) * sizeof(UINT64));
                    ng.copyTsValidMask[slot] = 1u;
                }
                copyCloseHr = ng.copyCmdList->Close();
                ng.copyCmdListOpen = false;
            }
            HRESULT bcnCloseHr = S_OK;
            if (!bcnComputeSubmittedEarly && ng.bcnComputeCmdListOpen && ng.bcnComputeCmdList)
            {
                bcnCloseHr = ng.bcnComputeCmdList->Close();
                ng.bcnComputeCmdListOpen = false;
            }
            if (FAILED(closeHr) ||
                (!asyncCopySubmittedEarly && asyncCopyRecordedCount > 0u && FAILED(copyCloseHr)) ||
                (!bcnComputeSubmittedEarly && gpuBcnComputeRecordedCount > 0u && FAILED(bcnCloseHr)))
            {
                return false;
            }
            const bool asyncCopyQueueValid =
                (asyncCopyRecordedCount == 0u ||
                 (ng.copyQueue && ng.copyFence && ng.copyCmdList && ng.copyFenceValue < UINT64_MAX - 1u));
            const bool gpuBcnComputeQueueValid =
                (gpuBcnComputeRecordedCount == 0u ||
                 (ng.bcnComputeQueue && ng.bcnComputeFence && ng.bcnComputeCmdList &&
                  ng.bcnComputeFenceValue < UINT64_MAX - 1u));
            if (!asyncCopyQueueValid || !gpuBcnComputeQueueValid ||
                ((asyncCopyRecordedCount > 0u || gpuBcnComputeRecordedCount > 0u) && !st.directPresentQueue))
            {
                return false;
            }
            bool asyncCopySubmitted = asyncCopySubmittedEarly;
            if (asyncCopySubmittedEarly)
            {
                if (waitEarlyCopyOnQueue &&
                    ng.copyFence &&
                    ng.copyFence->GetCompletedValue() < earlyAsyncCopySigVal &&
                    FAILED(st.directPresentQueue->Wait(ng.copyFence, earlyAsyncCopySigVal)))
                {
                    (void)drainDirectNativeAsyncCopyQueueLocked(st, "early-async-copy-wait-fail", true);
                    return false;
                }
            }
            else if (asyncCopyRecordedCount > 0u)
            {
                ID3D12CommandList* copyLists[] = {ng.copyCmdList};
                ng.copyQueue->ExecuteCommandLists(1u, copyLists);
                asyncCopySubmitted = true;
                const U64 copySigVal = ++ng.copyFenceValue;
                ng.copySlotFenceValues[slot] = copySigVal;
                if (FAILED(ng.copyQueue->Signal(ng.copyFence, copySigVal)) ||
                    FAILED(st.directPresentQueue->Wait(ng.copyFence, copySigVal)))
                {
                    (void)drainDirectNativeAsyncCopyQueueLocked(st, "async-copy-sync-fail", true);
                    return false;
                }
                ng.asyncCopyTexturesUploaded += asyncCopyRecordedCount;
                ng.asyncCopyBytesUploaded += asyncCopyRecordedBytes;
                ++perf.executeCommandListsCount;
            }
            outBcnComputeSigVal = phase1ABcnComputeSigVal;
            if (bcnComputeSubmittedEarly)
            {
                outBcnComputeSigVal = earlyBcnComputeSigVal;
                if (waitEarlyBcnOnQueue &&
                    ng.bcnComputeFence &&
                    ng.bcnComputeFence->GetCompletedValue() < earlyBcnComputeSigVal &&
                    FAILED(st.directPresentQueue->Wait(ng.bcnComputeFence, earlyBcnComputeSigVal)))
                {
                    (void)drainDirectNativeGpuBcnQueueLocked(st, "early-gpu-bcn-wait-fail", true);
                    return false;
                }
            }
            else if (gpuBcnComputeRecordedCount > 0u)
            {
                ID3D12CommandList* bcnLists[] = {ng.bcnComputeCmdList};
                ng.bcnComputeQueue->ExecuteCommandLists(1u, bcnLists);
                outBcnComputeSigVal = ++ng.bcnComputeFenceValue;
                ng.bcnComputeSlotFenceValues[slot] = outBcnComputeSigVal;
                ng.bcnLastSubmitFrame = activeViewerFrameCount64();
                ng.bcnLastSubmitTime = std::chrono::steady_clock::now();
                if (FAILED(ng.bcnComputeQueue->Signal(ng.bcnComputeFence, outBcnComputeSigVal)) ||
                    FAILED(st.directPresentQueue->Wait(ng.bcnComputeFence, outBcnComputeSigVal)))
                {
                    (void)drainDirectNativeGpuBcnQueueLocked(st, "gpu-bcn-sync-fail", true);
                    if (asyncCopySubmitted)
                    {
                        (void)drainDirectNativeAsyncCopyQueueLocked(st, "gpu-bcn-sync-fail-copy-drain", true);
                    }
                    return false;
                }
                ++perf.executeCommandListsCount;
            }
            if (preGfxComputeSubmitted && ng.sceneComputeFence && preGfxComputeSigVal > 0u)
            {
                if (ng.sceneComputeFence->GetCompletedValue() < preGfxComputeSigVal &&
                    FAILED(st.directPresentQueue->Wait(ng.sceneComputeFence, preGfxComputeSigVal)))
                {
                    (void)drainDirectNativeSceneComputeQueueLocked(st, "pregfx-compute-wait-fail", true);
                    return false;
                }
            }
            auxCpu.finish();
            std::array<ID3D12CommandList*, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists + 1u> execLists{};
            for (U32 li = 0u; li < submitSceneListCount; ++li)
            {
                execLists[li] = submitSceneLists[li];
            }
            NativeSceneCpuPhaseScope executeCpu(dxrCpuProbe, CpuPhase::DxrStage1Execute);
            st.directPresentQueue->ExecuteCommandLists(submitSceneListCount, execLists.data());
            publishSubmittedImpostorTiles();
            ++perf.executeCommandListsCount;
            return true;
        };

        renderUiOverlaysAndSelection = (swapChainBackBuffer != nullptr || allowOffscreenNativeUi);
        bool hasSkinnedSelectionOutline = false;
        for (const auto& item : pktSelectionOutlines)
        {
            if (item.useSkinnedArena && item.indexCount >= 3u)
            {
                hasSkinnedSelectionOutline = true;
                break;
            }
        }

        bool ranDxrPrePostSplit = false;
        bool dlssRrEvalDecisionThisFrame = false;
        ID3D12Resource* dxrReflTex = nullptr;
        U64 stage1BcnComputeSigVal = 0u;
        const bool wantDxrPrePostSplit =
            prePostDxr != nullptr &&
            prePostDxr->callback != nullptr &&
            !zeroGlStartupOrDisconnected &&
            prepassTargetsReadyThisFrame &&
            st.directPresentWorldStarted &&
            (swapChainBackBuffer != nullptr || frameSnapshotFlag) &&
            !frameCubeSnapshotFlag &&
            st.directPresentFence != nullptr &&
            st.directPresentFenceValue < UINT64_MAX - 1u;
        if (!pktSettings.renderDirectXRaytracing ||
            !pktSettings.renderDlssRayReconstruction ||
            !dlssPreparedThisFrame ||
            pktSettings.renderDlssMode == 0u)
        {
            ng.dlssRrFallbackToHandDenoise = false;
        }
        if (wantDxrPrePostSplit)
        {
            // Phase 2 (ReBLUR): Always allocate RR guide buffers (DiffuseAlbedo, SpecularAlbedo,
            // NormalRoughness, HitDistance) whenever DXR is active so BOTH native vendor-agnostic
            // ReBLUR denoising and optional BYO DLSS-RR share exact PBR demodulation/remodulation guides.
            (void)ensureDirectNativeRrGuideTargetsLocked(st, renderW, renderH);
            // Phase 1 (Punkt 1 / F3 / F9): Single per-frame decision for whether DLSS-RR evaluates,
            // published BEFORE DXR trace so trace (pre-modulated GI), ReSTIR denoise, hand denoise,
            // composite, and DLSS-RR eval all agree 1:1.
            dlssRrEvalDecisionThisFrame =
                canRunDlssHdrThisFrame &&
                firedodoIsStagedDlssRrRuntimeAvailable() &&
                !ng.dlssRrFallbackToHandDenoise &&
                pktSettings.renderDirectXRaytracing &&
                pktSettings.renderDlssRayReconstruction &&
                ng.rrDiffuseAlbedoD3D12 != nullptr &&
                ng.rrSpecularAlbedoD3D12 != nullptr &&
                ng.rrNormalRoughnessD3D12 != nullptr &&
                ng.rrGuideTargetsWidth == renderW &&
                ng.rrGuideTargetsHeight == renderH;
            firedodoSetCurrentFrameDlssRrEvalDecision(dlssRrEvalDecisionThisFrame);
            // TODO(I1-cleanup): Diagnostic A/B toggle for skipping hand ReBLUR + ReSTIR denoisers when
            // DLSS-RR evaluates (RenderRTXSkipHandDenoiseForRR / FIREDODO_DXR_SKIP_HAND_DENOISE_RR).
            // Remove this toggle and either commit to RR-only denoising or delete the dead bypass path after A/B.
            const bool skipHandDenoiseForRrThisFrame =
                dlssRrEvalDecisionThisFrame && firedodoQueryDirectNativeDxrSkipHandDenoiseForRr();
            firedodoSetCurrentFrameSkipHandDenoiseForRr(skipHandDenoiseForRrThisFrame);
            // Temporal + 2-pass ReSTIR DI denoising delivers its visual win when DLSS-RR is OFF
            // (AMD/Intel GPUs or RTX without RR). When DLSS-RR evaluates, RR already temporally
            // reconstructs on top of the lightweight 1-pass async CSRestirDiDenoiseMain, saving
            // ~1.5-2.0 ms Direct-queue GPU time and ~50-158 MiB VRAM (depending on resolution).
            // Pre-verify VRAM allocation here so OOM falls back cleanly to 1-pass CSRestirDiDenoiseMain.
            const bool wantRestirTemporalDenoise =
                !dlssRrEvalDecisionThisFrame &&
                !skipHandDenoiseForRrThisFrame &&
                !ng.dxrDenoiseInitFailed &&
                firedodoQueryDirectNativeDxrRestirTemporalDenoise();
            const bool restirTemporalDenoiseThisFrame =
                wantRestirTemporalDenoise &&
                ensureDirectNativeDxrRestirDenoiseReadyLocked(st, renderW, renderH);
            firedodoSetCurrentFrameRestirTemporalDenoiseActive(restirTemporalDenoiseThisFrame);
            if (!closeStage1AndSubmitAuxQueues(stage1BcnComputeSigVal, detailedCpuProbe))
            {
                firedodoSetCurrentFrameDlssRrEvalDecision(false);
                firedodoSetCurrentFrameSkipHandDenoiseForRr(false);
                firedodoSetCurrentFrameRestirTemporalDenoiseActive(false);
                return false;
            }
            NativeSceneCpuPhaseScope commitCpu(detailedCpuProbe, CpuPhase::DxrSceneCommit);
            const U64 retireFence = st.directPresentFenceValue + 1u;
            const U64 targetSerial = st.directPresentFrameSerial + 1u;
            commitSceneAndPrepassAfterExecute(retireFence, targetSerial);
            if (!splitDxrSunShadowThisFrame)
            {
                publishSubmittedDxrStaticSnapshot(targetSerial, retireFence);
            }
            else if (st.submittedDxrStaticSceneSerial == targetSerial)
            {
                st.submittedDxrStaticWorldFence = retireFence;
            }
            st.dxrPrePostActiveSlotValid = true;
            st.dxrPrePostActiveSlot = slot;
            st.dxrPrePostTargetSerial = targetSerial;
            commitCpu.finish();

            const bool allowDxrUiOverlap =
                asyncComputeEnabledThisFrame &&
                !frameHeadlessFlag &&
                !frameSnapshotFlag &&
                !frameCubeSnapshotFlag &&
                !hasSkinnedSelectionOutline &&
                (swapChainBackBuffer != nullptr) &&
                (st.directPresentQueue != nullptr) &&
                (st.directPresentUiLayerD3D12 != nullptr) &&
                (st.directPresentUiDepthD3D12 != nullptr) &&
                (st.directPresentUiDepthD3D12 != st.directPresentDepthD3D12);

            struct ScopedAsyncDxrDeferGuard
            {
                explicit ScopedAsyncDxrDeferGuard(bool enable) noexcept
                {
                    firedodoSetAsyncDxrDeferWaitForDirectOverlap(enable);
                }
                ~ScopedAsyncDxrDeferGuard() noexcept
                {
                    firedodoSetAsyncDxrDeferWaitForDirectOverlap(false);
                }
            };

            dxrReflTex = nullptr;
            {
                ScopedAsyncDxrDeferGuard deferGuard(allowDxrUiOverlap);
                NativeSceneCpuPhaseScope callbackCpu(detailedCpuProbe, CpuPhase::DxrCallback);
                const ActiveNativeSceneCpuProbeScope activeCpuProbe(detailedCpuProbe);
                const auto tDxrCb0 = std::chrono::steady_clock::now();
                prePostDxr->callback(prePostDxr->context, targetSerial, &dxrReflTex);
                const auto tDxrCb1 = std::chrono::steady_clock::now();
                perf.cpuDxrCallbackMs += std::chrono::duration<double, std::milli>(tDxrCb1 - tDxrCb0).count();
            }
            if (firedodoHasPendingAsyncDxrCompute())
            {
                if (!uiLayerRecordedThisFrame &&
                    allowDxrUiOverlap &&
                    beginDirectNativeUiOverlapListLocked(st, slot))
                {
                    if (sceneProbe.opened)
                    {
                        sceneProbe.opened(sceneProbe.context, ng.uiOverlapDirectList);
                    }
                    recordDirectUiLayerOnList(ng.uiOverlapDirectList);
                    if (sceneProbe.closing)
                    {
                        sceneProbe.closing(sceneProbe.context, ng.uiOverlapDirectList);
                    }
                    if (SUCCEEDED(ng.uiOverlapDirectList->Close()))
                    {
                        ID3D12CommandList* uiOverlapLists[1] = {ng.uiOverlapDirectList};
                        st.directPresentQueue->ExecuteCommandLists(1u, uiOverlapLists);
                        ++perf.executeCommandListsCount;
                        uiLayerRecordedThisFrame = true;
                        ranDxrUiOverlapThisFrame = true;
                        unsubmittedGuard.uiOverlapSubmitted = true;
                        uiOverlapListSubmitted = ng.uiOverlapDirectList;
                    }
                }
                if (!firedodoFinishPendingAsyncDxrComputeOnDirectQueue())
                {
                    dxrReflTex = nullptr;
                }
            }
            if (outPrePostDispatched)
            {
                *outPrePostDispatched = true;
            }

            NativeSceneCpuPhaseScope epilogueResetCpu(detailedCpuProbe, CpuPhase::DxrEpilogueReset);
            if (!ng.dxrPrePostCmdAlloc[slot] &&
                FAILED(st.directPresentDevice->CreateCommandAllocator(
                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                    __uuidof(ID3D12CommandAllocator),
                    reinterpret_cast<void**>(&ng.dxrPrePostCmdAlloc[slot]))))
            {
                st.dxrPrePostActiveSlotValid = false;
                return false;
            }
            if (FAILED(ng.dxrPrePostCmdAlloc[slot]->Reset()))
            {
                st.dxrPrePostActiveSlotValid = false;
                return false;
            }
            if (!ng.dxrPrePostCmdList)
            {
                if (FAILED(st.directPresentDevice->CreateCommandList(
                        0u,
                        D3D12_COMMAND_LIST_TYPE_DIRECT,
                        ng.dxrPrePostCmdAlloc[slot],
                        nullptr,
                        __uuidof(ID3D12GraphicsCommandList),
                        reinterpret_cast<void**>(&ng.dxrPrePostCmdList))) ||
                    !ng.dxrPrePostCmdList)
                {
                    st.dxrPrePostActiveSlotValid = false;
                    return false;
                }
            }
            else if (FAILED(ng.dxrPrePostCmdList->Reset(ng.dxrPrePostCmdAlloc[slot], nullptr)))
            {
                st.dxrPrePostActiveSlotValid = false;
                return false;
            }

            epilogueCmdList = ng.dxrPrePostCmdList;
            unsubmittedGuard.list = epilogueCmdList;
            unsubmittedGuard.closed = false;
            sDirectNativeCmdListOpen = true;
            epilogueResetCpu.finish();
            bindUnifiedDescriptorHeaps(epilogueCmdList, st.directPresentSrvHeap, ng.bindlessSamplerHeap, &perf);
            if (dxrCpu) dxrCpu->finish();
            if (sceneProbe.opened)
            {
                sceneProbe.opened(sceneProbe.context, epilogueCmdList);
            }
            ranDxrPrePostSplit = true;

            {
                // Keep tuned hand ReBLUR/À-Trous + ReSTIR denoiser active by default when DLSS-RR evaluates:
                // raw 1-spp diffuse GI / ReSTIR produces sparkling fireflies on dark shadows & couches under RR
                // because rr_hit is 0 on rough diffuse surfaces.
                // TODO(I1-cleanup): Exposed via RenderRTXSkipHandDenoiseForRR / FIREDODO_DXR_SKIP_HAND_DENOISE_RR
                // for controlled visual A/B; revisit once RR receives a diffuse hit-distance guide.
                const bool skipHandDenoiseForDlssRr = skipHandDenoiseForRrThisFrame;
                extern ID3D12Resource* firedodoGetLastDxrShadowHitDistResource() noexcept;
                extern ID3D12Resource* firedodoGetLastDxrRestirDiResource() noexcept;
                extern ID3D12Resource* firedodoGetLastDxrDiffuseGiResource() noexcept;
                ID3D12Resource* const dxrHitDistTex =
                    (dxrReflTex != nullptr) ? firedodoGetLastDxrShadowHitDistResource() : nullptr;
                ID3D12Resource* const dxrRestirDiTex =
                    (dxrReflTex != nullptr && ng.restirDiOpaqueHandledThisFrame) ? firedodoGetLastDxrRestirDiResource() : nullptr;
                ID3D12Resource* const dxrDiffGiTex =
                    (dxrReflTex != nullptr) ? firedodoGetLastDxrDiffuseGiResource() : nullptr;
                const float rawDxrDt =
                    (std::isfinite(pktDisplayPolicy.frameDeltaSeconds) && pktDisplayPolicy.frameDeltaSeconds > 0.0f)
                        ? pktDisplayPolicy.frameDeltaSeconds
                        : (1.0f / 60.0f);
                const float dxrFrameDeltaSec = std::clamp(rawDxrDt, 1.0f / 240.0f, 1.0f / 10.0f);
                const bool dxrRestirGiActive =
                    (dxrDiffGiTex != nullptr) && firedodoWasLastDxrRestirGiDispatched();
                const DirectNativeDxrDenoiseCompositeContext dxrCompCtx{
                    st, ng, perf, epilogueCmdList, dxrReflTex, worldRtv, vpDesc, fullScissor, slot,
                    renderW, renderH, ebActiveThisFrame, prepassTargetsReadyThisFrame, hdrWorldColor,
                    worldTeleportedThisFrame, reverseMainDepthPrepass, hasValidPrevCamRelHistory,
                    frameCamNearZ, frameCamFarZ, skipHandDenoiseForDlssRr, restirTemporalDenoiseThisFrame,
                    reactiveMaskForDlss, dxrHitDistTex, dxrRestirDiTex, dxrDiffGiTex,
                    rasterInvViewProj, rasterPrevViewProjForCurrCamRel, dxrFrameDeltaSec,
                    dxrRestirGiActive};
                recordDirectNativeDxrDenoiseCompositeLocked(dxrCompCtx);
            }
        }
        else if (!frameCubeSnapshotFlag)
        {
            firedodoSetCurrentFrameDlssRrEvalDecision(false);
            firedodoSetCurrentFrameSkipHandDenoiseForRr(false);
            firedodoSetCurrentFrameRestirTemporalDenoiseActive(false);
            ng.dxrDenoiseHistoryValid = false;
            ng.dxrRestirDenoiseHistoryValid = false;
        }

        const float csx = pktSunDir[0];
        const float csy = pktSunDir[1];
        const float csz = pktSunDir[2];
        const float csLenSq = csx * csx + csy * csy + csz * csz;
        // Wildfire R159c: Suppress redundant screen-space contact shadows when hardware DXR sun shadows
        // are actively fused, preventing jittered depth-buffer overlap halos on overlapping surfaces.
        const bool dxrSunShadowsLiveThisFrame = (screenShadowPrevDxrTexThisFrame != nullptr);
        const bool runContactShadowsThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected &&
            pktSettings.renderContactShadows && pktSettings.renderShadowDetail > 0 &&
            !dxrSunShadowsLiveThisFrame &&
            prepassTargetsReadyThisFrame &&
            ng.directPresentThinGBufferD3D12 &&
            st.directPresentWorldHdrD3D12 &&
            st.directPresentDepthD3D12 &&
            csLenSq > 1e-6f &&
            ensureDirectNativeContactShadowsReadyLocked(st) &&
            ng.contactShadowsRootSig && ng.contactShadowsPso &&
            st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u;

        // Phase 5: Two-pass Separable Screen-Space SSS (Jimenez/Burley) strictly on verified skin pixels.
        const float clampedSkinSsssStrength = (pktSettings.renderUseSss && pktSettings.renderUseScreenSpaceSss)
            ? std::clamp(pktSettings.skinScatterStrength(), 0.0f, 1.5f)
            : 0.0f;
        const bool runSkinSsssThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
            clampedSkinSsssStrength > 1e-3f &&
            prepassTargetsReadyThisFrame &&
            ng.directPresentThinGBufferD3D12 &&
            ng.directPresentPrimaryAlbedoD3D12 &&
            st.directPresentWorldHdrD3D12 &&
            st.directPresentDepthD3D12 &&
            ensureDirectNativeSkinSsssTargetsLocked(st, renderW, renderH) &&
            ng.skinSsssRootSig && ng.skinSsssHPso && ng.skinSsssVPso &&
            ng.skinSsssScratchD3D12 &&
            st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u;
        ng.rrSssGuideValidThisFrame = false;
        const bool writeRrSssGuideThisFrame =
            runSkinSsssThisFrame &&
            dlssRrEvalDecisionThisFrame &&
            pktSettings.renderDlssRrSssGuide &&
            ensureDirectNativeRrSssGuideTargetLocked(st, renderW, renderH) &&
            ng.rrSssGuideD3D12 != nullptr;
        ng.rrSssGuideValidThisFrame = writeRrSssGuideThisFrame;

        // R78 (D4): Only suppress SSGI when DXR actually produced a reflection/GI texture.
        const bool dxrIndirectBounceActive =
            ranDxrPrePostSplit && dxrReflTex != nullptr && firedodoQueryDirectNativeDxrIndirectBounceEnabled();
        // R152: In night / dark indoor scenes (weak EEP sun or sun near/below horizon), keep SSGI active
        // at a complementary indoor weight alongside DXR bounce so rigged avatars (skipped by 1-spp DXR)
        // and emissive/neon textures still emit colored bounce without double-counting bright daylight.
        const float dxrSunPeakCol = std::max({
            pktEepSunColor[0], pktEepSunColor[1], pktEepSunColor[2]});
        const bool dxrLowSunIndoorScene =
            (dxrSunPeakCol < 0.25f) || (csLenSq > 1e-6f && (csz / std::sqrt(csLenSq)) <= 0.05f);
        // Phase 2 (F1): When PT Direct/Full replaces raster indirect light via split UAVs,
        // skip the SSGI indoor complement (avatars keep their raster indirect light natively).
        const bool ssgiIndoorComplementWithDxr =
            dxrIndirectBounceActive && dxrLowSunIndoorScene && !ng.ptReplaceIndirectActiveThisFrame;
        const bool dxrMultiBounceGiActive =
            dxrIndirectBounceActive &&
            firedodoQueryDirectNativeDxrMultiBounceGiEnabled() &&
            (firedodoGetActiveDxrQualityTier() >= 3u);
        const float rawSsgiIntensity = std::clamp(pktSettings.renderSsgiBounceIntensity, 0.0f, 3.0f);
        const float clampedSsgiIntensity = ssgiIndoorComplementWithDxr
            ? (rawSsgiIntensity * (dxrMultiBounceGiActive ? 0.30f : 0.55f))
            : rawSsgiIntensity;
        const float clampedSsgiRadius = std::clamp(pktSettings.renderSsgiRadius, 0.5f, 12.0f);
        const float clampedSsgiEmissive = std::clamp(pktSettings.renderSsgiEmissiveBounce, 0.0f, 2.5f);
        bool runSsgiThisFrame = false;
        if (!hdrWorldColor || zeroGlStartupOrDisconnected ||
            !pktSettings.renderUseSsgi || (dxrIndirectBounceActive && !ssgiIndoorComplementWithDxr) || clampedSsgiIntensity <= 1e-3f)
        {
            if (!frameCubeSnapshotFlag)
            {
                ng.ssgiPrevHdrValid = false;
                ng.ssgiHistoryValid = false;
            }
        }
        else if (prepassTargetsReadyThisFrame &&
                 ng.directPresentThinGBufferD3D12 &&
                 ng.directPresentVelocityD3D12 &&
                 st.directPresentWorldHdrD3D12 &&
                 st.directPresentDepthD3D12 &&
                 ensureDirectNativeSsgiTargetsLocked(st, renderW, renderH) &&
                 ng.ssgiRootSig && ng.ssgiTracePso && ng.ssgiDenoisePso && ng.ssgiDownsamplePrevPso && ng.ssgiCompositePso &&
                 st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u &&
                 ng.ssgiPrevHdrD3D12 && ng.ssgiRawD3D12 &&
                 ng.ssgiHistoryD3D12[0] && ng.ssgiHistoryD3D12[1])
        {
            runSsgiThisFrame = true;
        }

        // R78 (D4) + R152: When DXR reflections are active, run Hi-Z SSR in hybrid rough-surface complement mode
        // so DXR handles mirrors/glossy metals (<0.18..0.35) while SSR covers semi-glossy dielectric floors (0.18..0.55).
        const bool dxrReflectionsActiveSsr =
            ranDxrPrePostSplit && dxrReflTex != nullptr && firedodoQueryDirectNativeDxrReflectionsEnabled();
        const bool ssrDxrHybridRoughOnly = dxrReflectionsActiveSsr;
        const bool runSsrThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected &&
            pktSettings.renderScreenSpaceReflections &&
            prepassTargetsReadyThisFrame &&
            ng.directPresentThinGBufferD3D12 &&
            st.directPresentWorldHdrD3D12 &&
            st.directPresentDepthD3D12 &&
            ensureDirectNativeSsrTargetsLocked(st, renderW, renderH) &&
            ng.ssrHiZRootSig && ng.ssrRootSig &&
            ng.ssrBuildHiZPso && ng.ssrTracePso && ng.ssrTemporalPso && ng.ssrCompositePso &&
            st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u &&
            ng.ssrHalfResD3D12 && ng.ssrMinHiZD3D12 &&
            ng.ssrHistoryD3D12[0] && ng.ssrHistoryD3D12[1];

        const float clampedVolumetricDensity = std::clamp(pktSettings.renderVolumetricDensity, 0.0f, 3.0f);
        float volRaysSunUvX = 0.5f;
        float volRaysSunUvY = 0.5f;
        float volRaysSunVisWeight = 0.0f;
        bool runVolRaysThisFrame = false;
        const bool isTiledSnapshotSubtile =
            frameSnapshotFlag &&
            (std::fabs(pktProjMatrix[2]) > 0.05f || std::fabs(pktProjMatrix[6]) > 0.05f);
        if (hdrWorldColor && !zeroGlStartupOrDisconnected && !isTiledSnapshotSubtile &&
            pktSettings.renderVolumetricRays && clampedVolumetricDensity > 1e-3f &&
            st.directPresentWorldHdrD3D12 && st.directPresentDepthD3D12)
        {
            const float sx = pktSunDir[0];
            const float sy = pktSunDir[1];
            const float sz = pktSunDir[2];
            const float sLenSq = sx * sx + sy * sy + sz * sz;
            // R78 (B10): Disable volumetric sun shafts at night when the sun is below the horizon or dark.
            const float maxSunCol = std::max({
                pktEepSunColor[0], pktEepSunColor[1], pktEepSunColor[2]});
            if (sLenSq > 1e-6f &&
                maxSunCol > 0.01f &&
                (sz * (1.0f / std::sqrt(sLenSq))) > 0.0f)
            {
                const float invSLen = 1.0f / std::sqrt(sLenSq);
                const float nx = sx * invSLen;
                const float ny = sy * invSLen;
                const float nz = sz * invSLen;
                const auto& vp = pktViewProjMatrix;
                const float clipX = vp[0] * nx + vp[1] * ny + vp[2] * nz;
                const float clipY = vp[4] * nx + vp[5] * ny + vp[6] * nz;
                const float clipW = vp[12] * nx + vp[13] * ny + vp[14] * nz;
                if (clipW > 1e-4f)
                {
                    const float ndcX = clipX / clipW;
                    const float ndcY = clipY / clipW;
                    volRaysSunUvX = 0.5f + 0.5f * ndcX;
                    volRaysSunUvY = 0.5f - 0.5f * ndcY;
                    const float maxOffCenter =
                        std::max(std::fabs(volRaysSunUvX - 0.5f), std::fabs(volRaysSunUvY - 0.5f));
                    volRaysSunVisWeight = std::clamp(1.0f - (maxOffCenter - 0.5f) * 0.90f, 0.0f, 1.0f);
                    if (volRaysSunVisWeight > 0.01f &&
                        ensureDirectNativeVolRaysTargetsLocked(st, renderW, renderH) &&
                        ng.volRaysRootSig && ng.volRaysTracePso && ng.volRaysCompositePso &&
                        st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u && ng.volRaysHalfResD3D12)
                    {
                        runVolRaysThisFrame = true;
                    }
                }
            }
        }

        const float clampedVolFogDensity = std::clamp(pktSettings.renderVolumetricFogDensity, 0.0f, 2.5f);
        const float clampedIndoorDustIntensity = std::clamp(pktSettings.renderIndoorDustIntensity, 0.0f, 2.0f);
        const auto weatherSnapForEpilogue = firedodo_weather::readGlobalWeatherSnapshot();
        const bool weatherFogActiveThisFrame = !frameCamUnderwater && weatherSnapForEpilogue.hasWeatherFog();
        const bool enhancedEepHazeActive =
            !frameCamUnderwater &&
            weatherSnapForEpilogue.enhancedEepActive &&
            weatherSnapForEpilogue.enhancedEepStrength > 1e-3f;
        const bool baseR91VolFogEnabled = pktSettings.renderVolumetricFog && clampedVolFogDensity > 1e-3f;
        const bool indoorDustActiveThisFrame =
            !frameCamUnderwater && !frameCubeSnapshotFlag &&
            pktSettings.renderIndoorDust && clampedIndoorDustIntensity > 1e-3f;
        const bool anyVolFogRequested =
            baseR91VolFogEnabled || weatherFogActiveThisFrame || enhancedEepHazeActive || indoorDustActiveThisFrame;
        // pktTimeSeconds defaults to -1.0f sentinel in live frames; use resolved live wall-clock timeSec
        // so volumetric dust swirl and post-DLSS dust motes continuously drift and tumble every frame.
        const float liveDustTimeSec = (timeSec > 0.0f)
            ? timeSec
            : static_cast<float>(activeElapsedSeconds());
        const float elapsedSecMod = std::fmod(std::max(liveDustTimeSec, 0.0f), 4096.0f);
        const bool weatherFogResetHistoryThisFrame =
            (weatherSnapForEpilogue.historyResetSerial != ng.lastWeatherFogHistoryResetSerial);
        const bool volFogFroxelForwardAlphaActive =
            hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
            anyVolFogRequested &&
            ng.volFogFroxelIntegratedD3D12 != nullptr &&
            ng.volFogFroxelIntegratedValid &&
            hasValidPrevCamRelHistory && !worldTeleportedThisFrame;
        // Keep water-plane air-fog clamping active even when water-exclusion prims are in view;
        // per-pixel exclusion is masked via ng.waterExclusionMaskD3D12 inside CSVolumetricFogComposite
        // so entering/exiting boat hulls or docks never flash the entire ocean fog on/off.
        const bool volFogWaterPlaneActiveThisFrame =
            !frameCamUnderwater &&
            !pktCamInsideWaterExcl &&
            hasWaterDrawsThisFrame &&
            std::isfinite(pktWaterHeight);
        ID3D12Resource* const volFogWaterExclMaskTex =
            (volFogWaterPlaneActiveThisFrame &&
             hasWaterExclDrawsThisFrame &&
             runWaveBWaterPrePasses &&
             ng.waterExclusionMaskD3D12 != nullptr)
                ? ng.waterExclusionMaskD3D12
                : nullptr;
        const bool runVolFogThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected &&
            anyVolFogRequested &&
            st.directPresentWorldHdrD3D12 && st.directPresentDepthD3D12 &&
            ng.punctualLightsUpload[slot] &&
            ensureDirectNativeVolFogTargetsLocked(st, renderW, renderH) &&
            ng.volFogRootSig && ng.volFogTracePso && ng.volFogAccumulatePso && ng.volFogCompositePso &&
            st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u &&
            ng.volFogHistoryD3D12[0] && ng.volFogHistoryD3D12[1] && ng.volFogFroxelIntegratedD3D12;
        if (runVolFogThisFrame || (!weatherFogActiveThisFrame && !enhancedEepHazeActive))
        {
            ng.lastWeatherFogHistoryResetSerial = weatherSnapForEpilogue.historyResetSerial;
        }

        const float eepCloudCovForEpilogue = pktEepSkyParamsReady
            ? std::clamp(pktEepSkyParams.cloudShadow, 0.0f, 1.0f)
            : std::clamp(pktEepCloudColor[3], 0.0f, 1.0f);
        const bool epilogueWeatherClearOnly =
            weatherSnapForEpilogue.active &&
            (weatherSnapForEpilogue.targetPreset == firedodo_weather::WeatherPresetId::Clear) &&
            !weatherSnapForEpilogue.coastalFrontActive;
        const bool runWeatherVolCloudsThisFrame =
            hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
            weatherSnapForEpilogue.hasVolumetricClouds() &&
            ((weatherSnapForEpilogue.active && (weatherSnapForEpilogue.cloudCoverage * weatherSnapForEpilogue.cloudBlendWeight > 0.025f || weatherSnapForEpilogue.coastalFrontActive)) ||
             (!epilogueWeatherClearOnly && eepCloudCovForEpilogue > 0.025f)) &&
            st.directPresentWorldHdrD3D12 && st.directPresentDepthD3D12 &&
            st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u &&
            ensureDirectNativeWeatherVolCloudsResourcesLocked(st, ng, renderW, renderH);

        const bool anyEpilogueComputePass =
            runContactShadowsThisFrame ||
            runSkinSsssThisFrame ||
            runSsgiThisFrame ||
            runSsrThisFrame ||
            runVolRaysThisFrame ||
            runWeatherVolCloudsThisFrame ||
            runVolFogThisFrame;
        const bool canAsyncEpilogueCompute =
            asyncComputeEnabledThisFrame &&
            anyEpilogueComputePass &&
            st.directPresentQueue != nullptr &&
            st.directPresentFence != nullptr &&
            st.directPresentFenceValue < UINT64_MAX - 1u &&
            beginDirectNativeSceneComputeEpilogueListLocked(st, slot) &&
            ng.sceneComputeQueue != nullptr &&
            ng.sceneComputeFence != nullptr &&
            ng.directToComputeFence != nullptr;

        constexpr D3D12_RESOURCE_STATES kEpiloguePrepassReadBoth =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        const bool asyncEpilogueHasPrepassTargets =
            prepassTargetsReadyThisFrame &&
            ng.directPresentThinGBufferD3D12 != nullptr &&
            ng.directPresentVelocityD3D12 != nullptr;
        D3D12_RESOURCE_STATES asyncEpilogueWorldHdrState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        ID3D12GraphicsCommandList* const epCsCmd =
            canAsyncEpilogueCompute ? ng.sceneComputeEpilogueCmdList : epilogueCmdList;
        const firedodo_d3d12_render_graph::RgQueueKind epQueueKind =
            canAsyncEpilogueCompute
                ? firedodo_d3d12_render_graph::RgQueueKind::Compute
                : firedodo_d3d12_render_graph::RgQueueKind::Direct;
        auto transitionAsyncEpilogueWorldHdr = [&](D3D12_RESOURCE_STATES wantState) noexcept {
            if (!canAsyncEpilogueCompute || asyncEpilogueWorldHdrState == wantState) return;
            D3D12_RESOURCE_BARRIER hdrBar = {};
            hdrBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            hdrBar.Transition = {
                st.directPresentWorldHdrD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                asyncEpilogueWorldHdrState, wantState};
            ng.sceneComputeEpilogueCmdList->ResourceBarrier(1u, &hdrBar);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
            asyncEpilogueWorldHdrState = wantState;
        };

        const bool volFogCsmShadowActive =
            runVolFogThisFrame &&
            pktSettings.renderShadowDetail > 0 &&
            st.directPresentShadowDepthD3D12 != nullptr;
        const bool volFogProjShadowActive =
            runVolFogThisFrame &&
            projShadowsToRecord &&
            activeProjectorShadowCount > 0u &&
            ng.projectorShadowDepthD3D12 != nullptr;
        bool transitionedCloudMapToAsyncCs = false;
        bool transitionedVolCloudsToAsyncCs = false;
        bool transitionedAlphaOptDepthToAsyncCs = false;
        if (canAsyncEpilogueCompute)
        {
            D3D12_RESOURCE_BARRIER stageABars[14] = {};
            UINT stageABarCount = 0u;
            stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            stageABars[stageABarCount].Transition = {
                st.directPresentDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
            ++stageABarCount;
            stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            stageABars[stageABarCount].Transition = {
                st.directPresentWorldHdrD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
            ++stageABarCount;
            if (asyncEpilogueHasPrepassTargets)
            {
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    ng.directPresentThinGBufferD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    kEpiloguePrepassReadBoth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    ng.directPresentVelocityD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    kEpiloguePrepassReadBoth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
            }
            if (volFogCsmShadowActive)
            {
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    st.directPresentShadowDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
            }
            if (volFogProjShadowActive)
            {
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    ng.projectorShadowDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    kEpiloguePrepassReadBoth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
            }
            if (runVolFogThisFrame && ng.volFogFroxelIntegratedD3D12 != nullptr)
            {
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    ng.volFogFroxelIntegratedD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    kEpiloguePrepassReadBoth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
            }
            if ((runWeatherVolCloudsThisFrame || runVolFogThisFrame) &&
                ng.weatherCloudMapD3D12 != nullptr)
            {
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    ng.weatherCloudMapD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    kEpiloguePrepassReadBoth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
                transitionedCloudMapToAsyncCs = true;
            }
            if (runWeatherVolCloudsThisFrame &&
                ng.weatherVolCloudsHistoryD3D12[0] != nullptr &&
                ng.weatherVolCloudsHistoryD3D12[1] != nullptr)
            {
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    ng.weatherVolCloudsHistoryD3D12[0], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    kEpiloguePrepassReadBoth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    ng.weatherVolCloudsHistoryD3D12[1], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    kEpiloguePrepassReadBoth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
                transitionedVolCloudsToAsyncCs = true;
            }
            if (runWeatherVolCloudsThisFrame &&
                ng.alphaOpticalDepthValidThisFrame &&
                ng.alphaOpticalDepthD3D12 != nullptr &&
                ng.phase2TargetsWidth == renderW &&
                ng.phase2TargetsHeight == renderH)
            {
                stageABars[stageABarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageABars[stageABarCount].Transition = {
                    ng.alphaOpticalDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                ++stageABarCount;
                transitionedAlphaOptDepthToAsyncCs = true;
            }
            epilogueCmdList->ResourceBarrier(stageABarCount, stageABars);
            ++perf.resourceBarrierCalls;
            perf.resourceTransitionsCount += stageABarCount;

            if (ranDxrPrePostSplit)
            {
                const HRESULT stageACloseHr = unsubmittedGuard.close(epilogueCmdList);
                unsubmittedGuard.closed = true;
                sDirectNativeCmdListOpen = false;
                if (FAILED(stageACloseHr))
                {
                    st.dxrPrePostActiveSlotValid = false;
                    return false;
                }
                ID3D12CommandList* stageALists[1] = {epilogueCmdList};
                st.directPresentQueue->ExecuteCommandLists(1u, stageALists);
                ++perf.executeCommandListsCount;
            }
            else
            {
                if (!closeStage1AndSubmitAuxQueues(stage1BcnComputeSigVal))
                {
                    return false;
                }
                const U64 stageARetireFence = st.directPresentFenceValue + 1u;
                commitSceneAndPrepassAfterExecute(stageARetireFence, st.directPresentFrameSerial + 1u);
            }

            const U64 epPreSig = ++ng.directToComputeFenceValue;
            if (FAILED(st.directPresentQueue->Signal(ng.directToComputeFence, epPreSig)) ||
                FAILED(ng.sceneComputeQueue->Wait(ng.directToComputeFence, epPreSig)))
            {
                (void)drainDirectNativeSceneComputeQueueLocked(st, "epilogue-compute-sync-fail", true);
                st.dxrPrePostActiveSlotValid = false;
                return false;
            }
        }

        {
            ID3D12Resource* const preAlphaHdrForEpilogue =
                (hasSortedAlphaForReactive &&
                 preAlphaHdrSnapshotRecorded.load(std::memory_order_relaxed) &&
                 ng.directPresentPreAlphaHdrD3D12 != nullptr)
                    ? ng.directPresentPreAlphaHdrD3D12
                    : nullptr;
            DirectNativeEpilogueComputeContext epCtx{
                st, ng, perf, epCsCmd, epilogueCmdList, epQueueKind,
                asyncEpilogueWorldHdrState, slot, renderW, renderH,
                canAsyncEpilogueCompute, ebActiveThisFrame, hasValidPrevCamRelHistory,
                reverseMainDepthPrepass, runContactShadowsThisFrame, runSsgiThisFrame,
                runSsrThisFrame, runVolRaysThisFrame, runVolFogThisFrame,
                clampedPunctualLightCount, clampedSsgiEmissive, clampedSsgiIntensity,
                clampedSsgiRadius, baseR91VolFogEnabled ? clampedVolFogDensity : 0.0f, clampedVolumetricDensity,
                volRaysSunUvX, volRaysSunUvY, volRaysSunVisWeight,
                csx, csy, csz,
                rasterInvViewProj, rasterViewProj, pktInvViewProjMatrix,
                pktViewProjMatrix, pktSunDir, pktEepSunColor,
                reactiveMaskForDlss, preAlphaHdrForEpilogue,
                volFogCsmShadowActive, volFogProjShadowActive, worldTeleportedThisFrame, frameCamNearZ, frameCamFarZ,
                pktCsmViewProj, pktCsmSplits, pktEepHorizonHaze,
                prevViewProjForCurrCamRel, ng.prevCameraDelta, volFogFroxelForwardAlphaActive,
                ssrDxrHybridRoughOnly,
                weatherFogActiveThisFrame,
                weatherFogResetHistoryThisFrame,
                baseR91VolFogEnabled ? clampedVolFogDensity : 0.0f,
                weatherSnapForEpilogue.fogExtinction,
                weatherSnapForEpilogue.fogBaseZ,
                weatherSnapForEpilogue.fogScaleHeight,
                weatherSnapForEpilogue.fogFarMaxDist,
                enhancedEepHazeActive ? weatherSnapForEpilogue.enhancedEepStrength : 0.0f,
                pktCamOrigin,
                weatherSnapForEpilogue.fogBankActive,
                weatherSnapForEpilogue.fogBankCenter,
                weatherSnapForEpilogue.fogBankHalfExtents,
                weatherSnapForEpilogue.fogBankFadeM,
                weatherSnapForEpilogue.fogBankExtinction,
                weatherSnapForEpilogue.fogBankBaseZ,
                weatherSnapForEpilogue.fogBankScaleHeight,
                weatherSnapForEpilogue.coastalFrontActive,
                weatherSnapForEpilogue.coastalFrontOriginXY,
                weatherSnapForEpilogue.coastalFrontDirXY,
                weatherSnapForEpilogue.coastalFrontPosAlongDir,
                weatherSnapForEpilogue.coastalFrontHalfWidth,
                runWeatherVolCloudsThisFrame,
                eepCloudCovForEpilogue,
                std::clamp(pktSettings.renderCloudShadowStrength, 0.0f, 1.0f),
                pktEepZenithMoon,
                pktEepCloudColor,
                weatherSnapForEpilogue,
                static_cast<U32>(pktFrameIndex & 0xFFFFFFFFu),
                volFogWaterPlaneActiveThisFrame,
                pktWaterHeight,
                volFogWaterExclMaskTex,
                pktLocalProbeSceneRegion,
                *pktWeatherDaylight,
                runSkinSsssThisFrame,
                writeRrSssGuideThisFrame,
                clampedSkinSsssStrength,
                1.0f / std::max(std::tan(0.5f * std::clamp(pktDofFovRadians, 0.20f, 2.40f)), 0.15f),
                runWeatherShelterThisFrame,
                indoorDustActiveThisFrame ? clampedIndoorDustIntensity : 0.0f,
                elapsedSecMod};
            recordDirectNativeEpilogueComputePassesLocked(epCtx);
        }

        if (canAsyncEpilogueCompute)
        {
            if (ng.sceneComputeTsQueryHeap && ng.sceneComputeTsReadback)
            {
                const U32 tsBase = slot * DirectNativeNextGenState::kSceneComputeTsSlotsPerFrame;
                ng.sceneComputeEpilogueCmdList->EndQuery(
                    ng.sceneComputeTsQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    tsBase + 3u);
                ng.sceneComputeEpilogueCmdList->ResolveQueryData(
                    ng.sceneComputeTsQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    tsBase + 2u,
                    2u,
                    ng.sceneComputeTsReadback,
                    static_cast<UINT64>(tsBase + 2u) * sizeof(UINT64));
                ng.sceneComputeTsValidMask[slot] |= 2u;
            }
            const HRESULT epCloseHr = ng.sceneComputeEpilogueCmdList->Close();
            ng.sceneComputeEpilogueCmdListOpen = false;
            if (FAILED(epCloseHr))
            {
                (void)drainDirectNativeSceneComputeQueueLocked(st, "epilogue-compute-close-fail", true);
                st.dxrPrePostActiveSlotValid = false;
                return false;
            }
            ID3D12CommandList* epComputeLists[1] = {ng.sceneComputeEpilogueCmdList};
            ng.sceneComputeQueue->ExecuteCommandLists(1u, epComputeLists);
            ++perf.executeCommandListsCount;
            const U64 epPostSig = ++ng.sceneComputeFenceValue;
            ng.sceneComputeEpilogueSlotFenceValues[slot] = epPostSig;
            if (FAILED(ng.sceneComputeQueue->Signal(ng.sceneComputeFence, epPostSig)))
            {
                (void)drainDirectNativeSceneComputeQueueLocked(st, "epilogue-compute-signal-fail", true);
                st.dxrPrePostActiveSlotValid = false;
                return false;
            }
            unsubmittedGuard.earlyPreGfxComputeSubmitted = true;

            if (!uiLayerRecordedThisFrame &&
                asyncComputeEnabledThisFrame &&
                !frameHeadlessFlag &&
                !frameSnapshotFlag &&
                !frameCubeSnapshotFlag &&
                swapChainBackBuffer != nullptr &&
                st.directPresentUiLayerD3D12 != nullptr &&
                st.directPresentUiDepthD3D12 != nullptr &&
                st.directPresentUiDepthD3D12 != st.directPresentDepthD3D12 &&
                beginDirectNativeUiOverlapListLocked(st, slot))
            {
                if (sceneProbe.opened)
                {
                    sceneProbe.opened(sceneProbe.context, ng.uiOverlapDirectList);
                }
                recordDirectUiLayerOnList(ng.uiOverlapDirectList);
                if (sceneProbe.closing)
                {
                    sceneProbe.closing(sceneProbe.context, ng.uiOverlapDirectList);
                }
                if (SUCCEEDED(ng.uiOverlapDirectList->Close()))
                {
                    ID3D12CommandList* uiOverlapLists[1] = {ng.uiOverlapDirectList};
                    st.directPresentQueue->ExecuteCommandLists(1u, uiOverlapLists);
                    ++perf.executeCommandListsCount;
                    uiLayerRecordedThisFrame = true;
                    ranAsyncEpilogueUiOverlapThisFrame = true;
                    unsubmittedGuard.uiOverlapSubmitted = true;
                    uiOverlapListSubmitted = ng.uiOverlapDirectList;
                }
            }

            if (!beginDirectNativeAsyncEpilogueDirectBListLocked(st, slot) ||
                FAILED(st.directPresentQueue->Wait(ng.sceneComputeFence, epPostSig)))
            {
                (void)drainDirectNativeSceneComputeQueueLocked(st, "epilogue-stageb-wait-fail", true);
                st.dxrPrePostActiveSlotValid = false;
                return false;
            }

            epilogueCmdList = ng.asyncEpilogueDirectBList;
            unsubmittedGuard.list = epilogueCmdList;
            unsubmittedGuard.closed = false;
            sDirectNativeCmdListOpen = true;
            if (sceneProbe.opened)
            {
                sceneProbe.opened(sceneProbe.context, epilogueCmdList);
            }

            D3D12_RESOURCE_BARRIER stageBBars[14] = {};
            UINT stageBBarCount = 0u;
            stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            stageBBars[stageBBarCount].Transition = {
                st.directPresentDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE};
            ++stageBBarCount;
            stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            stageBBars[stageBBarCount].Transition = {
                st.directPresentWorldHdrD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                asyncEpilogueWorldHdrState, D3D12_RESOURCE_STATE_RENDER_TARGET};
            ++stageBBarCount;
            if (asyncEpilogueHasPrepassTargets)
            {
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    ng.directPresentThinGBufferD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kEpiloguePrepassReadBoth};
                ++stageBBarCount;
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    ng.directPresentVelocityD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kEpiloguePrepassReadBoth};
                ++stageBBarCount;
            }
            if (volFogCsmShadowActive)
            {
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    st.directPresentShadowDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                ++stageBBarCount;
            }
            if (volFogProjShadowActive)
            {
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    ng.projectorShadowDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kEpiloguePrepassReadBoth};
                ++stageBBarCount;
            }
            if (runVolFogThisFrame && ng.volFogFroxelIntegratedD3D12 != nullptr)
            {
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    ng.volFogFroxelIntegratedD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kEpiloguePrepassReadBoth};
                ++stageBBarCount;
            }
            if (transitionedCloudMapToAsyncCs && ng.weatherCloudMapD3D12 != nullptr)
            {
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    ng.weatherCloudMapD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kEpiloguePrepassReadBoth};
                ++stageBBarCount;
            }
            if (transitionedVolCloudsToAsyncCs &&
                ng.weatherVolCloudsHistoryD3D12[0] != nullptr &&
                ng.weatherVolCloudsHistoryD3D12[1] != nullptr)
            {
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    ng.weatherVolCloudsHistoryD3D12[0], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kEpiloguePrepassReadBoth};
                ++stageBBarCount;
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    ng.weatherVolCloudsHistoryD3D12[1], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kEpiloguePrepassReadBoth};
                ++stageBBarCount;
            }
            if (transitionedAlphaOptDepthToAsyncCs && ng.alphaOpticalDepthD3D12 != nullptr)
            {
                stageBBars[stageBBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                stageBBars[stageBBarCount].Transition = {
                    ng.alphaOpticalDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                ++stageBBarCount;
            }
            epilogueCmdList->ResourceBarrier(stageBBarCount, stageBBars);
            ++perf.resourceBarrierCalls;
            perf.resourceTransitionsCount += stageBBarCount;
            ranAsyncEpilogueSplit = true;
        }

        // Publish current-frame camera matrices before DLSS SR / DLSS-G / FSR3 even on non-split raster frames.
        publishExportedCameraHistoryOnce();

        // Paket 9 + Distant-Alpha SR/FSR fix: Feed DLSS-RR, DLSS-SR, and FSR 3 the pre-alpha opaque
        // depth snapshot whenever available so depthInput matches Velocity 1:1 (prevents Pass 5 rigged/alpha
        // depth writes without matching motion vectors from causing disocclusion blur on distant alpha).
        const bool useOpaqueDepthForUpscaler =
            st.waterOpaqueShoreDepthValidThisFrame &&
            st.waterOpaqueShoreDepthD3D12 != nullptr &&
            st.waterOpaqueShoreDepthWidth == renderW &&
            st.waterOpaqueShoreDepthHeight == renderH;
        ID3D12Resource* const upscalerDepthInput = useOpaqueDepthForUpscaler
            ? st.waterOpaqueShoreDepthD3D12
            : st.directPresentDepthD3D12;
        const D3D12_RESOURCE_STATES upscalerDepthState = useOpaqueDepthForUpscaler
            ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
            : D3D12_RESOURCE_STATE_DEPTH_WRITE;

        bool dlssRrEvaluatedThisFrame = false;
        if (canRunDlssHdrThisFrame)
        {
            // Supply unjittered camera constants to Streamline BYO-DLL DLSS SR / RR.
            {
                firedodo_streamline::DlssCameraConstants slCam{};
                // The scene's projection holds no sub-pixel shift. Its offset is the camera's place in the window.
                const std::array<float, 16>& unjitteredProj = ng.exportedCurrProj;
                std::memcpy(slCam.currProj, unjitteredProj.data(), sizeof(slCam.currProj));
                std::memcpy(slCam.clipToPrevClip, ng.exportedClipToPrevClip.data(), sizeof(slCam.clipToPrevClip));
                slCam.cameraPosWorld[0] = pktCamOrigin[0];
                slCam.cameraPosWorld[1] = pktCamOrigin[1];
                slCam.cameraPosWorld[2] = pktCamOrigin[2];
                slCam.cameraRight[0] = pktViewMatrix[0];
                slCam.cameraRight[1] = pktViewMatrix[1];
                slCam.cameraRight[2] = pktViewMatrix[2];
                slCam.cameraUp[0] = pktViewMatrix[4];
                slCam.cameraUp[1] = pktViewMatrix[5];
                slCam.cameraUp[2] = pktViewMatrix[6];
                slCam.cameraFwd[0] = -pktViewMatrix[8];
                slCam.cameraFwd[1] = -pktViewMatrix[9];
                slCam.cameraFwd[2] = -pktViewMatrix[10];
                const float xScale = std::fabs(unjitteredProj[0]);
                const float yScale = std::fabs(unjitteredProj[5]);
                slCam.fovYRadians = (std::isfinite(yScale) && yScale > 1e-4f)
                    ? (2.0f * std::atan(1.0f / yScale))
                    : 1.04719755f;
                slCam.aspectRatio = (std::isfinite(xScale) && std::isfinite(yScale) && xScale > 1e-4f && yScale > 1e-4f)
                    ? (yScale / xScale)
                    : (static_cast<float>(std::max<U32>(1u, renderW)) / static_cast<float>(std::max<U32>(1u, renderH)));
                const float zs = unjitteredProj[10];
                const float zo = unjitteredProj[11];
                float nearZ = 0.1f;
                float farZ = 1024.0f;
                if (std::isfinite(zs) && std::isfinite(zo) && std::fabs(zo) > 1e-6f)
                {
                    if (ng.exportedReverseZ)
                    {
                        const float denomNear = 1.0f + zs;
                        if (std::fabs(denomNear) > 1e-6f) nearZ = std::fabs(zo / denomNear);
                        if (std::fabs(zs) > 1e-8f) farZ = std::fabs(zo / zs);
                    }
                    else
                    {
                        if (std::fabs(zs) > 1e-6f) nearZ = std::fabs(zo / zs);
                        const float denomFar = 1.0f + zs;
                        if (std::fabs(denomFar) > 1e-6f) farZ = std::fabs(zo / denomFar);
                    }
                }
                slCam.nearZ = std::clamp(nearZ, 0.01f, 64.0f);
                slCam.farZ = std::max(farZ, slCam.nearZ + 1.0f);
                slCam.reverseZ = ng.exportedReverseZ;
                slCam.jitterOffsetPxX = frameJitterPixels[0];
                slCam.jitterOffsetPxY = frameJitterPixels[1];
                slCam.motionVecScaleToUvX = ng.motionVecScaleX / static_cast<float>(std::max<U32>(1u, renderW));
                slCam.motionVecScaleToUvY = ng.motionVecScaleY / static_cast<float>(std::max<U32>(1u, renderH));
                slCam.resetHistory = dlssResetHistory || worldTeleportedThisFrame || !hasValidPrevCamRelHistory;
                slCam.hasValidCamera = true;
                firedodoSetNextDlssCameraConstants(slCam);
            }

            constexpr D3D12_RESOURCE_STATES kPrepassReadBoth =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            ID3D12Resource* const engineExposureTexForDlss = nativeWorldPostEngine().currentExposureTexture();
            const float dlssExposureScale = (pktDisplayPolicyReady && std::isfinite(pktDisplayPolicy.manualExposure) && pktDisplayPolicy.manualExposure > 0.0f)
                ? std::clamp(pktDisplayPolicy.manualExposure, 0.05f, 16.0f)
                : 1.0f;
            const bool canRunPreTonemapRr =
                dlssRrEvalDecisionThisFrame &&
                ranDxrPrePostSplit &&
                dxrReflTex != nullptr;
            if (canRunPreTonemapRr)
            {
                // Phase 1 (Punkt 9): Record DLSS-RR directly on epilogueCmdList (matching DLSS-SR)
                // so ts22/ts23 measure RR without a mid-epilogue ExecuteCommandLists split or GPU bubble.
                if (st.directPresentTimestampQueryHeap)
                {
                    epilogueCmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 22u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 22u);
                }

                const auto tRrEval0 = std::chrono::steady_clock::now();
                const std::array<float, 16>& unjitteredRrProj = pktProjMatrix;
                // Populate world-space camera translation (-R * camOrigin) so DLSS-RR's
                // cameraViewToWorld inverse matches slCam.cameraPosWorld instead of (0,0,0).
                std::array<float, 16> rrWorldToViewCol = pktViewMatrix;
                rrWorldToViewCol[3] = -(pktViewMatrix[0] * pktCamOrigin[0] + pktViewMatrix[1] * pktCamOrigin[1] + pktViewMatrix[2] * pktCamOrigin[2]);
                rrWorldToViewCol[7] = -(pktViewMatrix[4] * pktCamOrigin[0] + pktViewMatrix[5] * pktCamOrigin[1] + pktViewMatrix[6] * pktCamOrigin[2]);
                rrWorldToViewCol[11] = -(pktViewMatrix[8] * pktCamOrigin[0] + pktViewMatrix[9] * pktCamOrigin[1] + pktViewMatrix[10] * pktCamOrigin[2]);
                dlssEvaluatedThisFrame = firedodoEvaluateNativeD3D12DlssRrPreTonemap(
                    st.directPresentWorldHdrD3D12,
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    st.directPresentWorldHdrUpscaledD3D12,
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    upscalerDepthInput,
                    upscalerDepthState,
                    ng.directPresentVelocityD3D12,
                    kPrepassReadBoth,
                    ng.rrDiffuseAlbedoD3D12,
                    ng.rrSpecularAlbedoD3D12,
                    ng.rrNormalRoughnessD3D12,
                    renderW,
                    renderH,
                    width,
                    height,
                    ng.motionVecScaleX,
                    ng.motionVecScaleY,
                    frameJitterPixels[0],
                    frameJitterPixels[1],
                    dlssResetHistory || worldTeleportedThisFrame || !hasValidPrevCamRelHistory,
                    rrWorldToViewCol.data(),
                    unjitteredRrProj.data(),
                    engineExposureTexForDlss,
                    D3D12_RESOURCE_STATE_COMMON,
                    dlssExposureScale,
                    reactiveMaskForDlss,
                    reactiveMaskStateForDlss,
                    ng.rrHitDistanceD3D12,
                    epilogueCmdList,
                    (ng.alphaOpticalDepthValidThisFrame &&
                     ng.directPresentDlssTransparencyHintD3D12 != nullptr &&
                     ng.dlssReactiveTargetsWidth == renderW &&
                     ng.dlssReactiveTargetsHeight == renderH)
                        ? ng.directPresentDlssTransparencyHintD3D12
                        : nullptr,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    (ng.rrSssGuideValidThisFrame &&
                     ng.rrSssGuideD3D12 != nullptr &&
                     ng.rrSssGuideWidth == renderW &&
                     ng.rrSssGuideHeight == renderH)
                        ? ng.rrSssGuideD3D12
                        : nullptr,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                dlssRrEvaluatedThisFrame = dlssEvaluatedThisFrame;
                // Streamline/NGX evaluate may mutate descriptor heaps on epilogueCmdList even if evaluation fails.
                bindUnifiedDescriptorHeaps(epilogueCmdList, st.directPresentSrvHeap, ng.bindlessSamplerHeap, &perf);
                const auto tRrEval1 = std::chrono::steady_clock::now();
                perf.cpuRrEvalMs += std::chrono::duration<double, std::milli>(tRrEval1 - tRrEval0).count();
                // R78 (D10): If RR evaluation fails at runtime, fall back to hand-tuned DXR denoise on subsequent frames.
                ng.dlssRrFallbackToHandDenoise = !dlssEvaluatedThisFrame;
                if (dlssRrEvaluatedThisFrame && st.directPresentTimestampQueryHeap)
                {
                    epilogueCmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 23u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 23u);
                }
            }
            if (!dlssEvaluatedThisFrame)
            {
                D3D12ScopedPixEvent pixDlss(epilogueCmdList, L"Pass_NativeWorldDlssEvaluateHdr");
                const auto tEpDlss0 = periodicCollector.active ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                if (st.directPresentTimestampQueryHeap)
                {
                    epilogueCmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 22u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 22u);
                }
                dlssEvaluatedThisFrame = firedodoRecordNativeD3D12DlssEvaluateHdr(
                    epilogueCmdList,
                    st.directPresentWorldHdrD3D12,
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    st.directPresentWorldHdrUpscaledD3D12,
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    upscalerDepthInput,
                    upscalerDepthState,
                    ng.directPresentVelocityD3D12,
                    kPrepassReadBoth,
                    ng.directPresentThinGBufferD3D12,
                    kPrepassReadBoth,
                    renderW,
                    renderH,
                    width,
                    height,
                    ng.motionVecScaleX,
                    ng.motionVecScaleY,
                    frameJitterPixels[0],
                    frameJitterPixels[1],
                    dlssSharpness,
                    dlssResetHistory || worldTeleportedThisFrame || !hasValidPrevCamRelHistory,
                    reactiveMaskForDlss,
                    reactiveMaskStateForDlss,
                    engineExposureTexForDlss,
                    D3D12_RESOURCE_STATE_COMMON,
                    dlssExposureScale);
                // Streamline/NGX evaluate may mutate descriptor heaps on epilogueCmdList even if evaluation fails.
                bindUnifiedDescriptorHeaps(epilogueCmdList, st.directPresentSrvHeap, ng.bindlessSamplerHeap, &perf);
                if (dlssEvaluatedThisFrame && st.directPresentTimestampQueryHeap)
                {
                    epilogueCmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 23u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 23u);
                }
                if (periodicCollector.active)
                {
                    perf.cpuEpilogueDlssMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tEpDlss0).count();
                }
            }
        }
        bool fsr3EvaluatedThisFrame = false;
        if (canRunFsr3HdrThisFrame && !dlssEvaluatedThisFrame)
        {
            D3D12ScopedPixEvent pixFsr3(epilogueCmdList, L"Pass_NativeWorldFsr3UpscaleHdr");
            const auto tEpFsr0 = periodicCollector.active ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            if (st.directPresentTimestampQueryHeap)
            {
                epilogueCmdList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 22u);
                noteDirectNativeTimestampMask(st, slot, 1u << 22u);
            }
            constexpr D3D12_RESOURCE_STATES kFsrPrepassReadBoth =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            ID3D12Resource* const engineExposureTexForFsr = nativeWorldPostEngine().currentExposureTexture();
            // directPresentWorldHdrD3D12 is un-exposed linear HDR (PSWorldTonemap applies manualExposure * autoExp
            // afterwards), so preExposure must be 1.0f matching DLSS SR/RR instead of manualExposure.
            const float fsrPreExposure = 1.0f;
            const float yScaleFsr = std::fabs(ng.exportedCurrProj[5]);
            const float fsrFovY = (std::isfinite(yScaleFsr) && yScaleFsr > 1e-4f)
                ? (2.0f * std::atan(1.0f / yScaleFsr))
                : 1.04719755f;

            static auto sLastFsrTime = std::chrono::steady_clock::now();
            const auto nowFsr = std::chrono::steady_clock::now();
            const float fsrDeltaMs = std::clamp(
                static_cast<float>(std::chrono::duration<double, std::milli>(nowFsr - sLastFsrTime).count()),
                1.0f, 100.0f);
            sLastFsrTime = nowFsr;

            firedodo_fsr3::UpscaleParams fsrP{};
            fsrP.device = st.directPresentDevice;
            fsrP.cmdList = epilogueCmdList;
            fsrP.colorInput = st.directPresentWorldHdrD3D12;
            fsrP.colorInputState = D3D12_RESOURCE_STATE_RENDER_TARGET;
            fsrP.colorOpaqueOnlyInput =
                (hasSortedAlphaForReactive &&
                 preAlphaHdrSnapshotRecorded.load(std::memory_order_relaxed) &&
                 ng.directPresentPreAlphaHdrD3D12 != nullptr)
                    ? ng.directPresentPreAlphaHdrD3D12
                    : nullptr;
            fsrP.colorOpaqueOnlyInputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            fsrP.colorOutput = st.directPresentWorldHdrUpscaledD3D12;
            fsrP.colorOutputStateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            fsrP.colorOutputStateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            fsrP.depthInput = upscalerDepthInput;
            fsrP.depthInputState = upscalerDepthState;
            fsrP.motionVectorsInput = ng.directPresentVelocityD3D12;
            fsrP.motionVectorsInputState = kFsrPrepassReadBoth;
            fsrP.reactiveMaskInput = reactiveMaskForDlss;
            fsrP.reactiveMaskInputState = reactiveMaskStateForDlss;
            fsrP.exposureInput = engineExposureTexForFsr;
            fsrP.exposureInputState = D3D12_RESOURCE_STATE_COMMON;
            fsrP.renderWidth = renderW;
            fsrP.renderHeight = renderH;
            fsrP.outputWidth = width;
            fsrP.outputHeight = height;
            fsrP.jitterOffsetPxX = frameJitterPixels[0];
            fsrP.jitterOffsetPxY = frameJitterPixels[1];
            fsrP.mvScaleX = ng.motionVecScaleX;
            fsrP.mvScaleY = ng.motionVecScaleY;
            fsrP.sharpness = std::clamp(pktSettings.renderFsr3Sharpness, 0.0f, 1.0f);
            fsrP.frameTimeDeltaMs = fsrDeltaMs;
            fsrP.preExposure = fsrPreExposure;
            fsrP.cameraNear = std::max(frameCamNearZ, 0.08f);
            fsrP.cameraFar = std::max(frameCamFarZ, fsrP.cameraNear + 1.0f);
            fsrP.cameraFovYRadians = fsrFovY;
            fsrP.reverseZ = reverseMainDepthPrepass;
            fsrP.resetHistory = dlssResetHistory || worldTeleportedThisFrame || !hasValidPrevCamRelHistory;

            fsr3EvaluatedThisFrame = firedodo_fsr3::evaluateUpscale(fsrP);
            // FFX API mutates root signatures and descriptor heaps on epilogueCmdList.
            bindUnifiedDescriptorHeaps(epilogueCmdList, st.directPresentSrvHeap, ng.bindlessSamplerHeap, &perf);
            if (fsr3EvaluatedThisFrame)
            {
                dlssEvaluatedThisFrame = true;
                if (st.directPresentTimestampQueryHeap)
                {
                    epilogueCmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 23u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 23u);
                }
            }
            if (periodicCollector.active)
            {
                perf.cpuEpilogueDlssMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tEpFsr0).count();
            }
        }
        sLastWorldFrameEvaluatedDlssSr =
            (dlssEvaluatedThisFrame && !dlssRrEvaluatedThisFrame && !fsr3EvaluatedThisFrame);
        if (slot < 3u)
        {
            st.directPresentSlotDlssWasRr[slot] = dlssRrEvaluatedThisFrame;
        }
        const float effectiveHdrPaperWhiteNits = hdr10ActiveThisFrame
            ? std::clamp(pktSettings.renderHdr10PaperWhiteNits, 80.0f, 400.0f)
            : st.directPresentHdrPaperWhiteNits;
        if (st.directPresentTimestampQueryHeap)
        {
            epilogueCmdList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 30u);
            noteDirectNativeTimestampMask(st, slot, 1u << 30u);
        }
        {
            DirectNativeVrsTaaPostContext postCtx{
                st, ng, perf, epilogueCmdList, rtv, fmt, slot, width, height, renderW, renderH,
                vrsReadyForOpaqueDraws, hdrWorldColor, zeroGlStartupOrDisconnected, nativeTaaActiveThisFrame,
                prepassTargetsReadyThisFrame, hasValidPrevCamRelHistory, reverseMainDepthPrepass,
                hdr10ActiveThisFrame, periodicCollector.active, dlssEvaluatedThisFrame,
                frameCamNearZ, frameCamFarZ, effectiveHdrPaperWhiteNits, frameJitterPixels, pktSettings,
                pktDisplayPolicy, pktDisplayPolicyReady, pktNoPost, pktBloomEnabled, pktBloomIntensity,
                pktBloomThreshold, pktBloomKnee, pktBloomIterations, pktDofEnabled, pktDofFocusDistance, pktDofFNumber,
                pktDofFocalLengthMm, pktDofMaxCoCPixels, pktDofFovRadians, pktFsaaMode, reactiveMaskForDlss,
                worldRtv,
                (st.directPresentRtvHeap && st.directPresentWorldHdrUpscaledD3D12)
                    ? directPresentWorldHdrUpscaledRtv(st.directPresentDevice, st.directPresentRtvHeap)
                    : D3D12_CPU_DESCRIPTOR_HANDLE{0u},
                unjitteredViewProj, rasterViewProj, pktCamOrigin,
                pktEepSunColor, pktEepHorizonHaze, pktFrameIndex, frameCubeSnapshotFlag, fsr3EvaluatedThisFrame,
                pktWaterHeight,
                *pktWeatherDaylight,
                pktSunDir,
                elapsedSecMod,
                runWeatherShelterThisFrame};
            recordDirectNativeVrsTaaAndPostTonemapLocked(postCtx);
        }

        // R79 (C1 / Section 4 #1): Publish truthful live per-feature requested/executed/failed masks
        // for Preferences UI and emit a once-on-change [D3D12FeatureStatus] diagnostic summary.
        if (!zeroGlStartupOrDisconnected && st.directPresentWorldStarted &&
            !frameSnapshotFlag && !frameCubeSnapshotFlag && swapChainBackBuffer != nullptr)
        {
            extern void firedodoUpdateDirectNativeFeatureRuntimeMasks(
                U32 reqMask, U32 execMask, U32 failMask,
                bool dxrVramSuppressed, bool ssgiSuppressedByDxr, bool ssrSuppressedByDxr,
                U32 activeLocalProbeCount) noexcept;

            const bool dlssReq = (pktSettings.renderFsaaType == 3u && pktSettings.renderDlssMode > 0u);
            const bool dlssSrExec = dlssEvaluatedThisFrame && !dlssRrEvaluatedThisFrame && !fsr3EvaluatedThisFrame;
            const bool rrReq = pktSettings.renderDirectXRaytracing && pktSettings.renderDlssRayReconstruction;
            const bool taaReq = pktSettings.renderNativeTaa && !dlssReq && (pktSettings.renderFsaaType != 4u);
            const bool taaExec = nativeTaaActiveThisFrame && ng.nativeTaaHistoryValid && !dlssEvaluatedThisFrame;
            const bool vrsReq = pktSettings.renderNativeVrs;
            const bool dxrReq = pktSettings.renderDirectXRaytracing;
            const bool dxrExec = ranDxrPrePostSplit && (dxrReflTex != nullptr);
            const bool dxrVramSup = dxrReq && firedodoIsNativeRtxBudgetSuppressed();
            const bool gtaoReq = pktGtaoEnabled && pktSsaoEffect > 1e-4f;
            const bool gtaoExec = gtaoPassReadyThisFrame;
            const bool ssgiReq = pktSettings.renderUseSsgi && clampedSsgiIntensity > 1e-3f;
            const bool ssrReq = pktSettings.renderScreenSpaceReflections;
            const bool csReq = pktSettings.renderContactShadows && pktSettings.renderShadowDetail > 0;
            const bool volRaysReq = pktSettings.renderVolumetricRays && clampedVolumetricDensity > 1e-3f;
            const bool volFogReq = pktSettings.renderVolumetricFog && clampedVolFogDensity > 1e-3f;
            const bool casReq = pktDisplayPolicy.casSharpness > 1e-3f;
            const bool bloomReq = pktDisplayPolicy.bloomEnabled || pktBloomEnabled;
            const bool hdrReq = gSavedSettings.controlExists("RenderDirectXHDR") &&
                                static_cast<bool>(gSavedSettings.getBOOL("RenderDirectXHDR"));
            const bool clustReq = pktSettings.renderClusteredForwardLights;
            const bool clustExec = (ng.clusterBuildPso != nullptr && !ng.clusterPsoInitFailed && clustReq);
            const bool shMaskReq = (pktSettings.renderShadowDetail > 0 && prepassTargetsReadyThisFrame);
            const bool shMaskExec = (ng.r85ScreenShadowActiveLastFrame.load(std::memory_order_relaxed) != 0u);
            const bool dxrShReq = dxrReq && pktSettings.renderDxrTraceShadowMask && (pktSettings.renderShadowDetail > 0);
            const bool dxrShExec = (ng.r85ScreenShadowDxrFusedLastFrame.load(std::memory_order_relaxed) != 0u);

            U32 reqM = 0u, execM = 0u, failM = 0u;
            if (dlssReq)    reqM |= (1u << 0u);
            if (dlssSrExec) execM |= (1u << 0u);
            if (rrReq)      reqM |= (1u << 1u);
            if (dlssRrEvaluatedThisFrame) execM |= (1u << 1u);
            if (rrReq && (!firedodoIsStagedDlssRrRuntimeAvailable() || ng.dlssRrFallbackToHandDenoise)) failM |= (1u << 1u);
            if (taaReq)     reqM |= (1u << 2u);
            if (taaExec)    execM |= (1u << 2u);
            if (ng.nativeTaaInitFailed) failM |= (1u << 2u);
            if (vrsReq)     reqM |= (1u << 3u);
            if (vrsReadyForOpaqueDraws) execM |= (1u << 3u);
            if (ng.vrsInitFailed) failM |= (1u << 3u);
            if (dxrReq)     reqM |= (1u << 4u);
            if (dxrExec)    execM |= (1u << 4u);
            if (dxrVramSup) failM |= (1u << 4u);
            if (gtaoReq)    reqM |= (1u << 5u);
            if (gtaoExec)   execM |= (1u << 5u);
            if (ng.gtaoPsoInitFailed) failM |= (1u << 5u);
            if (ssgiReq)    reqM |= (1u << 6u);
            if (runSsgiThisFrame) execM |= (1u << 6u);
            if (ng.ssgiInitFailed) failM |= (1u << 6u);
            if (ssrReq)     reqM |= (1u << 7u);
            if (runSsrThisFrame) execM |= (1u << 7u);
            if (ng.ssrInitFailed) failM |= (1u << 7u);
            if (csReq)      reqM |= (1u << 8u);
            if (runContactShadowsThisFrame) execM |= (1u << 8u);
            if (ng.contactShadowsInitFailed) failM |= (1u << 8u);
            if (volRaysReq) reqM |= (1u << 9u);
            if (runVolRaysThisFrame) execM |= (1u << 9u);
            if (ng.volRaysInitFailed) failM |= (1u << 9u);
            if (volFogReq)  reqM |= (1u << 10u);
            if (runVolFogThisFrame) execM |= (1u << 10u);
            if (ng.volFogInitFailed) failM |= (1u << 10u);
            if (hdrReq)     reqM |= (1u << 11u);
            if (hdr10ActiveThisFrame) execM |= (1u << 11u);
            if (clustReq)   reqM |= (1u << 12u);
            if (clustExec)  execM |= (1u << 12u);
            if (ng.clusterPsoInitFailed) failM |= (1u << 12u);
            if (casReq)     reqM |= (1u << 13u);
            if (casReq && hdrWorldColor && !pktNoPost && !pktDisplayPolicy.noPost) execM |= (1u << 13u);
            if (bloomReq)   reqM |= (1u << 14u);
            if (bloomReq && hdrWorldColor && !pktNoPost && !pktDisplayPolicy.noPost) execM |= (1u << 14u);
            if (shMaskReq)  reqM |= (1u << 15u);
            if (shMaskExec) execM |= (1u << 15u);
            if (ng.screenShadowInitFailed) failM |= (1u << 15u);
            if (dxrShReq)   reqM |= (1u << 16u);
            if (dxrShExec)  execM |= (1u << 16u);
            if (dxrShReq && dxrVramSup) failM |= (1u << 16u);

            firedodoUpdateDirectNativeFeatureRuntimeMasks(
                reqM, execM, failM, dxrVramSup,
                ssgiReq && dxrIndirectBounceActive && !runSsgiThisFrame,
                ssrReq && dxrReflectionsActiveSsr && !runSsrThisFrame,
                activeMultiProbeCubeCount);
        }

        // 2. Unified Offscreen Premultiplied UI Layer (st.directPresentUiLayerD3D12)
        //    Fallback when UI overlap did not already execute concurrently with Async DXR or Async Epilogue Compute.
        if (!uiLayerRecordedThisFrame)
        {
            recordDirectUiLayerOnList(epilogueCmdList);
            uiLayerRecordedThisFrame = true;
        }

        {
            const DirectNativeDisplayCompositeContext dispCtx{
                st, perf, epilogueCmdList, swapChainBackBuffer, compositeRtv, fmt, scBackBufferFmt,
                slot, width, height, frameSnapshotFlag, frameCubeSnapshotFlag, hdr10ActiveThisFrame,
                sdrWorldColor, periodicCollector.active, effectiveHdrPaperWhiteNits};
            recordDirectNativeDisplayCompositeAndSwapCopyLocked(dispCtx);
        }

        bool resetSkinnedCurrToCommon = false;
        bool resetSkinnedPrevToCommon = false;
        bool resetSkinInputToCommon = false;
        bool resetClusterDataToCommon = false;
        bool resetClusterStatsToCommon = false;
        bool resetGpuCullBoundsToCommon = false;
        bool resetGpuSceneCullBoundsToCommon = false;
        bool resetGpuSceneLodTableToCommon = false;
        bool resetIndirectVis0ToCommon = false;
        bool resetIndirectGrpCntToCommon = false;
        bool resetIndirectGrpOffToCommon = false;
        bool resetIndirectBktCntToCommon = false;
        bool resetIndirectArgsToCommon = false;
        if (asyncComputeEnabledThisFrame)
        {
            D3D12_RESOURCE_BARRIER resetToCommonBars[16] = {};
            UINT resetToCommonCount = 0u;
            auto pushResetCommon = [&](
                ID3D12Resource* res,
                D3D12_RESOURCE_STATES beforeState) noexcept -> bool
            {
                if (!res || resetToCommonCount >= 16u || beforeState == D3D12_RESOURCE_STATE_COMMON)
                {
                    return false;
                }
                resetToCommonBars[resetToCommonCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                resetToCommonBars[resetToCommonCount].Transition.pResource = res;
                resetToCommonBars[resetToCommonCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                resetToCommonBars[resetToCommonCount].Transition.StateBefore = beforeState;
                resetToCommonBars[resetToCommonCount].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                ++resetToCommonCount;
                return true;
            };
            constexpr D3D12_RESOURCE_STATES kSkinnedCurrReadyReset =
                D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            ID3D12Resource* const currSkinRes = gpuSkinBatch.plannedSkinnedCurrVb
                ? gpuSkinBatch.plannedSkinnedCurrVb
                : ng.skinnedCurrVertexDefault;
            ID3D12Resource* const prevSkinRes = gpuSkinBatch.plannedSkinnedPrevPos
                ? gpuSkinBatch.plannedSkinnedPrevPos
                : ng.skinnedPrevPosDefault;
            if (currSkinRes && (gpuSkinBatch.activeSkinnedArena || !ng.skinnedCurrInCommon))
            {
                resetSkinnedCurrToCommon = pushResetCommon(currSkinRes, kSkinnedCurrReadyReset);
            }
            if (prevSkinRes && (gpuSkinBatch.activeSkinnedArena || !ng.skinnedPrevInCommon))
            {
                resetSkinnedPrevToCommon = pushResetCommon(prevSkinRes, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            if (gpuSkinBatch.activeSkinDispatch &&
                gpuSkinBatch.plannedSkinInputDefault != nullptr &&
                gpuSkinBatch.totalFrameUpBytesRecorded > 0u)
            {
                if (!gpuSkinBatch.recordedSkinOnAsyncCompute)
                {
                    resetSkinInputToCommon = pushResetCommon(
                        gpuSkinBatch.plannedSkinInputDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                }
            }
            else if (ng.skinInputDefault && ng.skinInputDefaultInSrvState && !gpuSkinBatch.newSkinInputDefault)
            {
                resetSkinInputToCommon = pushResetCommon(
                    ng.skinInputDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            if (ng.clusterGridDefault[slot] && ng.clusterIndexDefault[slot] &&
                ng.clusterDataState[slot] != D3D12_RESOURCE_STATE_COMMON)
            {
                const bool gReset = pushResetCommon(ng.clusterGridDefault[slot], ng.clusterDataState[slot]);
                const bool iReset = pushResetCommon(ng.clusterIndexDefault[slot], ng.clusterDataState[slot]);
                resetClusterDataToCommon = gReset && iReset;
            }
            if (ng.clusterStatsDefault[slot] && ng.clusterStatsState[slot] != D3D12_RESOURCE_STATE_COMMON)
            {
                resetClusterStatsToCommon = pushResetCommon(ng.clusterStatsDefault[slot], ng.clusterStatsState[slot]);
            }
            if (ng.gpuCullBoundsDefault && (recordedGpuCullBoundsCopy || ng.gpuCullBoundsDefaultInSrvState))
            {
                resetGpuCullBoundsToCommon = pushResetCommon(
                    ng.gpuCullBoundsDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            if (ng.gpuSceneCullBoundsDefault &&
                ((recordedGpuSceneUpdatesThisFrame && !asyncStage1CullThisFrame) || ng.gpuSceneCullBoundsInSrvState))
            {
                resetGpuSceneCullBoundsToCommon = pushResetCommon(
                    ng.gpuSceneCullBoundsDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            if (ng.gpuSceneLodTableDefault &&
                ((recordedGpuSceneUpdatesThisFrame && !asyncStage1CullThisFrame) || ng.gpuSceneLodTableInSrvState))
            {
                resetGpuSceneLodTableToCommon = pushResetCommon(
                    ng.gpuSceneLodTableDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            const bool indirectS1RanThisFrame = indirectActiveThisFrame && totalPrepassDraws > 0u;
            if (ng.indirectVisFlagsDefault[0] && (indirectS1RanThisFrame || ng.indirectVisFlagsInSrvState[0]))
            {
                resetIndirectVis0ToCommon = pushResetCommon(
                    ng.indirectVisFlagsDefault[0], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            if (ng.indirectGroupCountsDefault && (indirectS1RanThisFrame || ng.indirectGroupCountsInSrvState))
            {
                resetIndirectGrpCntToCommon = pushResetCommon(
                    ng.indirectGroupCountsDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            if (ng.indirectGroupOffsetsDefault && (indirectS1RanThisFrame || ng.indirectGroupOffsetsInSrvState))
            {
                resetIndirectGrpOffToCommon = pushResetCommon(
                    ng.indirectGroupOffsetsDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            if (ng.indirectBucketCountsDefault && (indirectS1RanThisFrame || ng.indirectBucketCountsInArgState))
            {
                resetIndirectBktCntToCommon = pushResetCommon(
                    ng.indirectBucketCountsDefault, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
            }
            if (ng.indirectArgsDefault && (indirectS1RanThisFrame || ng.indirectArgsInArgState))
            {
                resetIndirectArgsToCommon = pushResetCommon(
                    ng.indirectArgsDefault, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
            }
            if (resetToCommonCount > 0u)
            {
                epilogueCmdList->ResourceBarrier(resetToCommonCount, resetToCommonBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += resetToCommonCount;
            }
        }

        const bool timestampQueriesResolved =
            st.directPresentTimestampQueryHeap && st.directPresentTimestampReadback;
        U32 resolvedTimestampMask = 0u;
        if (timestampQueriesResolved)
        {
            const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
            epilogueCmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 5u);
            noteDirectNativeTimestampMask(st, slot, 1u << 5u);
            const U32 fullSlotMask =
                (1u << FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame) - 1u;
            resolvedTimestampMask =
                st.directPresentTimestampWrittenMasks[slot].load(std::memory_order_acquire) & fullSlotMask;
            U32 idx = 0u;
            while (idx < FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame)
            {
                if ((resolvedTimestampMask & (1u << idx)) == 0u)
                {
                    ++idx;
                    continue;
                }
                U32 runEnd = idx + 1u;
                while (runEnd < FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame &&
                       (resolvedTimestampMask & (1u << runEnd)) != 0u)
                {
                    ++runEnd;
                }
                epilogueCmdList->ResolveQueryData(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    tsBase + idx,
                    runEnd - idx,
                    st.directPresentTimestampReadback,
                    static_cast<UINT64>(tsBase + idx) * sizeof(UINT64));
                idx = runEnd;
            }
        }
        if (st.directPresentPipeStatsCaptureThisFrame &&
            st.directPresentPipeStatsQueryHeap &&
            st.directPresentPipeStatsReadback)
        {
            const U32 psMask =
                st.directPresentPipeStatsWrittenMasks[slot].load(std::memory_order_acquire) &
                ((1u << FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame) - 1u);
            if (psMask != 0u)
            {
                const U32 psBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame;
                for (U32 qi = 0u; qi < FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame; ++qi)
                {
                    if ((psMask & (1u << qi)) != 0u)
                    {
                        epilogueCmdList->ResolveQueryData(
                            st.directPresentPipeStatsQueryHeap,
                            D3D12_QUERY_TYPE_PIPELINE_STATISTICS,
                            psBase + qi,
                            1u,
                            st.directPresentPipeStatsReadback,
                            static_cast<UINT64>(psBase + qi) * sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS));
                    }
                }
                st.directPresentPipeStatsResolvedMasks[slot] = psMask;
            }
        }

        if (!ranDxrPrePostSplit && !ranAsyncEpilogueSplit && !staticArenaBatch.pendingMatches(st, activePktSlot)) return false;

        bool debugAtlasRecorded = false;
        bool debugAtlasSampleRecorded = false;
        if (swapChainBackBuffer && sPendingDebugTextAtlas)
        {
            if (st.directPresentWorldStarted && swapChainBackBuffer &&
                sPendingDebugTextAtlas->viewerFrame == activeViewerFrameCount32())
            {
                const auto& pages = sPendingDebugTextAtlas->pages;
                debugAtlasRecorded = debugAtlasFrame.uploads.prepare(st.directPresentDevice, pages) &&
                                     debugAtlasFrame.uploads.record(epilogueCmdList);
                if (debugAtlasRecorded)
                {
                    const auto plan = firedodo_d3d12_debug_text::chooseAtlasSamples(pages);
                    if (plan.count == 0u)
                    {
                        LL_INFOS("Firedodo") << "D3D12DebugTextAtlasSample status=no-witness pages="
                                             << pages.size() << LL_ENDL;
                    }
                    else
                    {
                        HRESULT hr = sDebugTextAtlasSamplePipeline.ensure(st.directPresentDevice);
                        if (SUCCEEDED(hr))
                        {
                            hr = debugAtlasFrame.sample.record(st.directPresentDevice, epilogueCmdList,
                                sDebugTextAtlasSamplePipeline, debugAtlasFrame.uploads, plan);
                        }
                        debugAtlasSampleRecorded = SUCCEEDED(hr);
                        if (!debugAtlasSampleRecorded)
                        {
                            LL_INFOS("Firedodo") << "D3D12DebugTextAtlasSample status=record-failed hr="
                                                 << hr << LL_ENDL;
                        }
                    }
                }
            }
            sPendingDebugTextAtlas.reset();
        }

        WorldTextureMipReplacement worldMipTrial;
        bool cohortTrimRecorded = false;
        // The current frame already holds the old SRV. Keep its draw census on the old resource.
        const U64 mipTrialSerial = st.directPresentFrameSerial;
        if (st.directPresentWorldStarted && swapChainBackBuffer && !sampleWorldTextureMemory &&
            !worldMipRestore.replacement && (mipTrialSerial & 31u) == 0u &&
            mipTrialSerial != sWorldTextureMipTrialLastAttempt)
        {
            const bool tryExplicit = !sWorldTextureMipTrialSubmitted && tracedWorldKeys[0] != 0u &&
                worldTextureMipTrialEnabled();
            const U32 viewerFrame = activeViewerFrameCount32();
            ID3D12Resource* mipTrialSrcTex = nullptr;
            {
                WorldTexRegistryLockGuard regLock(st);
                const bool tryCohort = worldMipCohort && !sActiveWorldTextureMipRestore && !st.localProbePendingScene &&
                    sWorldTextureMipCohortTrimmed < kWorldTextureMipCohortLimit &&
                    st.worldTexTrackedSubmissions >= D3D12WorldTextureDrawAgeCounts::windowViewerFrames &&
                    shouldMeasureWorldTextureMipCensus(
                        st,
                        directNativeEffectiveWorldTexBudgetBytes(
                            st.lastMemoryStats.dxgiLocalBudgetBytes,
                            st.lastMemoryStats.dxgiLocalUsageBytes,
                            st.residentWorldTexGpuBytes),
                        viewerFrame) && worldTextureMipCohortFenceReady(st);
                if (tryExplicit || tryCohort)
                {
                    sWorldTextureMipTrialLastAttempt = mipTrialSerial;
                    const U64 key = tryCohort ? nextWorldTextureMipCohortKeyLocked(st, *activeTextureKeyPacket,
                        *submittedWorldTextures, viewerFrame) : tracedWorldKeys[0];
                    if (key != 0u && worldMipTrial.prepareTrimLocked(st, key, tryCohort))
                    {
                        cohortTrimRecorded = tryCohort;
                        mipTrialSrcTex = st.directPresentWorldTexD3D12[worldMipTrial.wi];
                    }
                }
            }
            if (mipTrialSrcTex && worldMipTrial.replacement)
            {
                recordWorldTextureMipTail(epilogueCmdList, mipTrialSrcTex,
                    worldMipTrial.replacement.Get(), worldMipTrial.mipCount);
                perf.resourceBarrierCalls += 2u;
                perf.resourceTransitionsCount += 3u;
            }
        }

        sceneEpilogueCpu.finish();
        const auto tRecordEnd = std::chrono::steady_clock::now();
        perf.cpuCommandRecordMs = std::chrono::duration<double, std::milli>(tRecordEnd - tRecordStart).count();
        perf.cpuRecordPureMs = std::max(
            0.0,
            perf.cpuCommandRecordMs - perf.cpuFenceWaitMs - perf.cpuDxrCallbackMs - perf.cpuRrEvalMs);

        if (pixFrameScope.cmdList)
        {
            pixFrameScope.cmdList->EndEvent();
            pixFrameScope.cmdList = nullptr;
        }
        U64 bcnComputeSigVal = stage1BcnComputeSigVal;
        if (ranDxrPrePostSplit || ranAsyncEpilogueSplit)
        {
            const HRESULT stage2CloseHr = unsubmittedGuard.close(epilogueCmdList);
            unsubmittedGuard.closed = true;
            sDirectNativeCmdListOpen = false;
            if (FAILED(stage2CloseHr))
            {
                st.dxrPrePostActiveSlotValid = false;
                return false;
            }
            ID3D12CommandList* stage2Lists[1] = {epilogueCmdList};
            st.directPresentQueue->ExecuteCommandLists(1u, stage2Lists);
            unsubmittedGuard.committed = true;
            nativeWorldPostEngine().commitSubmittedState();
            debugAtlasFrame.sample.submitted = debugAtlasSampleRecorded;
            ++perf.executeCommandListsCount;
            commitNativeD3D12UiEngineSubmissionFence(st.directPresentFenceValue + 1u);
        }
        else
        {
            if (!closeStage1AndSubmitAuxQueues(bcnComputeSigVal))
            {
                return false;
            }
            unsubmittedGuard.committed = true;
            nativeWorldPostEngine().commitSubmittedState();
            debugAtlasFrame.sample.submitted = debugAtlasSampleRecorded;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            commitNativeD3D12UiEngineSubmissionFence(retireFence);
            commitSceneAndPrepassAfterExecute(retireFence, st.directPresentFrameSerial + 1u);
        }
        if (resetSkinnedCurrToCommon) ng.skinnedCurrInCommon = true;
        if (resetSkinnedPrevToCommon) ng.skinnedPrevInCommon = true;
        if (resetSkinInputToCommon) ng.skinInputDefaultInSrvState = false;
        if (resetClusterDataToCommon) ng.clusterDataState[slot] = D3D12_RESOURCE_STATE_COMMON;
        if (resetClusterStatsToCommon) ng.clusterStatsState[slot] = D3D12_RESOURCE_STATE_COMMON;
        if (resetGpuCullBoundsToCommon) ng.gpuCullBoundsDefaultInSrvState = false;
        if (resetGpuSceneCullBoundsToCommon) ng.gpuSceneCullBoundsInSrvState = false;
        if (resetGpuSceneLodTableToCommon) ng.gpuSceneLodTableInSrvState = false;
        if (resetIndirectVis0ToCommon) ng.indirectVisFlagsInSrvState[0] = false;
        if (resetIndirectGrpCntToCommon) ng.indirectGroupCountsInSrvState = false;
        if (resetIndirectGrpOffToCommon) ng.indirectGroupOffsetsInSrvState = false;
        if (resetIndirectBktCntToCommon) ng.indirectBucketCountsInArgState = false;
        if (resetIndirectArgsToCommon) ng.indirectArgsInArgState = false;
        {
            const bool mipRestoreRecorded = worldMipRestore.replacement && wasWorldTexUploadRecorded(worldMipRestore.wi);
            const auto* drawMipReplacement = mipRestoreRecorded ? &worldMipRestore :
                (worldMipTrial.replacement ? &worldMipTrial : nullptr);
            bool uploadedWorldMedia = false;
            {
                WorldTexRegistryLockGuard regLock(st);
                if (mipRestoreRecorded) worldMipRestore.commitAfterExecute(st, st.directPresentFenceValue + 1u, 0u);
                worldMipTrial.commitAfterExecute(st, st.directPresentFenceValue + 1u, 1u, cohortTrimRecorded);
                uploadedWorldMedia = wasWorldTexUploadRecorded(st.worldMedia.slot);
            }
            if (!st.directPresentFence)
            {
                st.dxrPrePostActiveSlotValid = false;
                finishMediaRefreshes(0u);
                return false;
            }
            const U64 sigVal = ++st.directPresentFenceValue;
            st.directPresentSlotFenceValues[slot] = sigVal;
            if (frameStartDeferredReleaseIdx < st.deferredReleaseQueue.size())
            {
                for (std::size_t dri = frameStartDeferredReleaseIdx; dri < st.deferredReleaseQueue.size(); ++dri)
                {
                    st.deferredReleaseQueue[dri].retireFenceValue =
                        firedodo_d3d12_tiled_impostor_atlas::clampDeferredReleaseFenceFloor(
                            st.deferredReleaseQueue[dri].retireFenceValue, sigVal);
                }
            }
            sLatestKnownFenceTargetAtomic.store(sigVal + 1u, std::memory_order_release);
            if (FAILED(st.directPresentQueue->Signal(st.directPresentFence, sigVal)))
            {
                st.dxrPrePostActiveSlotValid = false;
                finishMediaRefreshes(0u);
                if (uploadedWorldMedia)
                {
                    WorldTexRegistryLockGuard regLock(st);
                    clearWorldMediaLocked(st);
                }
                return false;
            }
            st.directPresentSubmissionUnfenced = false;
            if (mipFeedbackCopiedThisFrame)
            {
                ng.mipFeedbackFenceValue[slot] = sigVal;
            }
            finishMediaRefreshes(sigVal);
            if (gpuBcnBatchTotalCount > 0u)
            {
                ng.gpuBcnEncodedTotal.fetch_add(gpuBcnBatchTotalCount, std::memory_order_relaxed);
                if (gpuBcnBc7BatchCount > 0u)
                {
                    ng.gpuBcnBc7EncodedTotal.fetch_add(gpuBcnBc7BatchCount, std::memory_order_relaxed);
                }
                for (auto& rbItem : sStagedGpuBcnReadbacks)
                {
                    rbItem.fenceVal = rbItem.usedDirectQueue ? sigVal : bcnComputeSigVal;
                    try
                    {
                        sBcnPendingReadbacks[slot].push_back(std::move(rbItem));
                    }
                    catch (...)
                    {
                    }
                }
                sStagedGpuBcnReadbacks.clear();
            }
            if (debugAtlasRecorded)
            {
                LL_INFOS("Firedodo") << "D3D12DebugTextAtlasUpload pages=" << debugAtlasFrame.uploads.pageCount
                                     << " slot=" << slot << " fence=" << sigVal << LL_ENDL;
            }
            if (timestampQueriesResolved && resolvedTimestampMask != 0u)
            {
                st.directPresentTimestampValidMask |= (1u << slot);
                st.directPresentTimestampResolvedMasks[slot] = resolvedTimestampMask;
            }
            ++st.directPresentFrameSerial;
            if (!zeroGlStartupOrDisconnected)
            {
                const U8 readyBuffers = (dynamicBuffersReady ? 1u : 0u) | (staticBuffersReady ? 2u : 0u) |
                    (gpuSkinnedBuffersReady ? 4u : 0u);
                firedodo_d3d12_scene::logSubmittedAvatarRepresentations(static_cast<U32>(pktFrameIndex), st.directPresentFrameSerial,
                    activePktSlot ? static_cast<S32>(tActiveRenderFramePacket->slotIndex & 1u) : -1, readyBuffers,
                    mainImpostorBillboardCount ? recordedMainBillboardEpochs() : nullptr);
            }
            if (boundWatchedPrimaryProbe && st.lastFrame3DDrawCalls != 0u)
            {
                auto& proof = *sLocalProbePublicationProof;
                proof.boundFrame = st.frameIndex;
                proof.nativeSerial = st.directPresentFrameSerial;
                proof.submissionFence = sigVal;
                proof.submittedDraws = st.lastFrame3DDrawCalls;
            }
            st.dxrPrePostActiveSlotValid = false;
            if (sceneProbe.submitted)
            {
                if (ranDxrPrePostSplit || ranAsyncEpilogueSplit || phase1ASubmittedListCount > 0u)
                {
                    std::array<ID3D12GraphicsCommandList*, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists * 2u + 4u> allLists{};
                    U32 allCount = 0u;
                    for (U32 li = 0u; li < phase1ASubmittedListCount; ++li)
                    {
                        allLists[allCount++] = phase1ASubmittedLists[li];
                    }
                    for (U32 li = 0u; li < submitSceneListCount; ++li)
                    {
                        allLists[allCount++] = submitSceneLists[li];
                    }
                    if (uiOverlapListSubmitted)
                    {
                        allLists[allCount++] = uiOverlapListSubmitted;
                    }
                    if (ranDxrPrePostSplit && ng.dxrPrePostCmdList)
                    {
                        allLists[allCount++] = ng.dxrPrePostCmdList;
                    }
                    if (ranAsyncEpilogueSplit && epilogueCmdList &&
                        (!ranDxrPrePostSplit || epilogueCmdList != ng.dxrPrePostCmdList))
                    {
                        allLists[allCount++] = epilogueCmdList;
                    }
                    sceneProbe.submitted(sceneProbe.context, st.directPresentQueue, st.directPresentFence,
                        st.directPresentFrameSerial, sigVal, allLists.data(), allCount);
                }
                else
                {
                    sceneProbe.submitted(sceneProbe.context, st.directPresentQueue, st.directPresentFence,
                        st.directPresentFrameSerial, sigVal, submitSceneLists.data(), submitSceneListCount);
                }
            }
            if (auto& receipt = firedodo_step2a_raw::pending; receipt.state)
            {
                if (receipt.state == &st && receipt.serial == st.directPresentFrameSerial &&
                    receipt.viewerFrame == activeViewerFrameCount32() &&
                    receipt.attempts == perf.step2aResolutionProfile.rawAdmissionAttempts &&
                    receipt.bytes == perf.step2aResolutionProfile.rawInputBytesOffered)
                {
                    std::ostringstream detail;
                    detail << "D3D12Step2aRawAdmission v=1 serial=" << receipt.serial
                           << " viewerFrame=" << receipt.viewerFrame << " worldFence=" << sigVal
                           << " attempts=" << receipt.attempts << " bytes=" << receipt.bytes;
                    for (std::size_t i = 0; i < receipt.work.size(); ++i)
                    {
                        const auto& sample = receipt.work[i];
                        detail << ' ' << firedodo_step2a_raw::stageNames[i] << '='
                               << sample.calls << ',' << sample.ns << ',' << sample.bytes << ','
                               << sample.inserted << ',' << sample.replaced << ',' << sample.kept;
                    }
                    LL_INFOS("Firedodo") << detail.str() << LL_ENDL;
                    if (const int trialMode = gpuBcnRawBufferTrialMode(); trialMode >= 0)
                    {
                        const auto& copy = receipt.work[static_cast<std::size_t>(firedodo_step2a_raw::Stage::GpuOwnedCopy)];
                        std::size_t freeBytes = 0u;
                        std::size_t queueBytes = 0u;
                        {
                            std::lock_guard<std::mutex> lock(sPendingGpuBcnMutex);
                            freeBytes = sRawBufferTrialFreeCount * kRawBufferTrialBytes;
                            queueBytes = sPendingGpuBcnQueuedBytes.load(std::memory_order_relaxed);
                        }
                        LL_INFOS("Firedodo") << "D3D12BcnRawAllocationReuse v=1 serial=" << receipt.serial
                            << " worldFence=" << sigVal << " enabled=" << trialMode
                            << " hits=" << copy.reusedAllocations << " pooledBytes=" << freeBytes
                            << " queuedBytes=" << queueBytes << LL_ENDL;
                    }
                }
                receipt.state = nullptr;
            }
            if (!ranDxrPrePostSplit &&
                FiredodoRenderBridge::getInstance().isDXREnabled() &&
                pktSettings.renderDirectXRaytracing &&
                !firedodoIsNativeRtxBudgetSuppressed())
            {
                publishSubmittedDxrStaticSnapshot(st.directPresentFrameSerial, sigVal);
            }
            {
                WorldTexRegistryLockGuard regLock(st);
                if (st.worldMedia.key)
                    publishWorldMediaSubmissionLocked(st, uploadedWorldMedia, recordedWorldMediaRevision, sigVal);
                recordNativeCpuPeaksLocked(st, swapChainBackBuffer != nullptr, sampleWorldTextureMemory);
                if (trackWorldTextureDrawAge)
                    recordWorldTextureDrawAge(st, *submittedWorldTextures, activeViewerFrameCount32());
                if (sWorldTextureMipTrialSubmitted || worldMipCohort)
                    serviceWorldTextureMipRestoresLocked(st, submittedWorldTextures ? &*submittedWorldTextures : nullptr);

                if (traceWorldDraws)
                {
                    auto traceSubmittedSlot = [&](U32 wi, const char* stage, bool drawn) {
                        const U64 key = st.directPresentWorldTexKey[wi];
                        const U32 submittedExtent = drawn && drawMipReplacement && wi == drawMipReplacement->wi
                            ? drawMipReplacement->oldExtent : st.directPresentWorldTexSubmittedExtent[wi];
                        if (!textureTrace.matchesKey(key) || submittedExtent == 0u) return;
                        // The explicit trial draws the same full extent before and after the trimmed tail.
                        const bool retainDrawExtentChanges = drawn && sWorldTextureMipTrialSubmitted &&
                            key == tracedWorldKeys[0];
                        traceWorldTextureGpu(key, stage, static_cast<S32>(submittedExtent),
                            static_cast<S32>(firedodoWorldTexPoolIdxToSrvSlot(wi)), retainDrawExtentChanges);
                    };
                    for (U32 ui = 0u; ui < recordedWorldTexUploadCount; ++ui)
                        traceSubmittedSlot(recordedWorldTexUploads[ui].slot, "uploadSubmitted", false);
                    for (const U32 traceSlot : tracedWorldDrawSlots)
                    {
                        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(traceSlot);
                        if (wi < kDirectNativeWorldTexSlotCount)
                            traceSubmittedSlot(wi, "drawSubmitted", true);
                    }
                    if (bc5TrialNormalDrawSlot != 0u)
                    {
                        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(bc5TrialNormalDrawSlot);
                        if (wi < kDirectNativeWorldTexSlotCount)
                        {
                            const bool isBc5 = (!drawMipReplacement || wi != drawMipReplacement->wi) &&
                                st.directPresentWorldTexD3D12[wi] &&
                                testWorldSlotBit(sWorldTexGpuIsBc5Bits, wi);
                            traceSubmittedSlot(wi, isBc5 ? "bc5NormalDrawSubmitted" : "fullChannelsNormalDrawSubmitted", true);
                        }
                    }
                }
            }
            flushWorldTextureTrace();

            // A wall-clock interval keeps the RAM peak visible when texture work collapses FPS.
            const bool refreshedMemAccounting = ((st.directPresentFrameSerial & 31u) == 0u || sampleWorldTextureMemory);
            if (refreshedMemAccounting)
            {
                updateAndLogD3D12MemoryAccountingLocked(
                    st,
                    sampleWorldTextureMemory ? &*submittedWorldTextures : nullptr,
                    *activeTextureKeyPacket,
                    "periodic_10s");
                if (sampleWorldTextureMemory) memoryReportTimer.reset();
            }
            const bool hadResidencyPressure = st.worldTexResidencyPressure.load(std::memory_order_relaxed);
            const U64 effectiveBudgetNow = directNativeEffectiveWorldTexBudgetBytes(
                st.lastMemoryStats.dxgiLocalBudgetBytes,
                st.lastMemoryStats.dxgiLocalUsageBytes,
                st.residentWorldTexGpuBytes);
            const U64 effectiveWorldBytesNow = worldTexBytesAgainstBudget(
                st.residentWorldTexGpuBytes,
                textureSlabAllocator().worldBackedDxgiBytesFast(),
                st.lastMemoryStats.dxgiLocalBudgetBytes,
                st.lastMemoryStats.dxgiLocalUsageBytes);
            const bool residencyPressure = firedodo_d3d12_texture_flow::worldTextureResidencyPressure(
                hadResidencyPressure, effectiveWorldBytesNow, effectiveBudgetNow);
            if (residencyPressure != hadResidencyPressure)
                st.worldTexResidencyPressure.store(residencyPressure, std::memory_order_relaxed);
            // Paket B (ARCH C1 + Gap G7/G9): evaluate Unified VRAM Governor across LOCAL + NON_LOCAL + all GPU pools.
            // Subtract our own tracked upload/readback rings from non-local usage and track the net
            // baseline while local VRAM is calm (< 75%) so upload-ring growth never false-alarms
            // WDDM demotion. Set FIREDODO_D3D12_GOV_NET_NONLOCAL=0 for legacy A/B comparison.
            static const bool sGovUseNetNonLocal = readEnvBoolFlag("FIREDODO_D3D12_GOV_NET_NONLOCAL", true);
            static U64 sNonLocalBaselineBytes = 0u;
            static firedodo_d3d12_vram_governor::NonLocalBaselineTracker sNetNonLocalBaselineTracker{};
            const U64 trackedUploadRingBytes =
                st.lastMemoryStats.meshUploadHeapBytes +
                st.lastMemoryStats.texUploadHeapBytes +
                st.lastMemoryStats.cbvUploadHeapBytes;
            sTrackedUploadRingBytesAtomic.store(trackedUploadRingBytes, std::memory_order_relaxed);
            if (!st.directPresentWorldStarted)
            {
                sNonLocalBaselineBytes = 0u;
                sNetNonLocalBaselineTracker.reset();
            }
            else if (st.lastMemoryStats.dxgiNonLocalUsageBytes > 0u)
            {
                if (sNonLocalBaselineBytes == 0u)
                {
                    sNonLocalBaselineBytes = st.lastMemoryStats.dxgiNonLocalUsageBytes;
                }
                else
                {
                    sNonLocalBaselineBytes = std::min(sNonLocalBaselineBytes, st.lastMemoryStats.dxgiNonLocalUsageBytes);
                }
                if (refreshedMemAccounting || sNetNonLocalBaselineTracker.baselineBytes() == 0u)
                {
                    sNetNonLocalBaselineTracker.update(
                        true,
                        st.lastMemoryStats.dxgiLocalBudgetBytes,
                        st.lastMemoryStats.dxgiLocalUsageBytes,
                        st.lastMemoryStats.dxgiNonLocalUsageBytes,
                        trackedUploadRingBytes);
                }
            }
            const auto& ngGov = nextGenState();
            firedodo_d3d12_vram_governor::UnifiedVramInputs govIn{};
            govIn.dxgiLocalBudgetBytes = st.lastMemoryStats.dxgiLocalBudgetBytes;
            govIn.dxgiLocalUsageBytes = st.lastMemoryStats.dxgiLocalUsageBytes;
            govIn.dxgiNonLocalBudgetBytes = st.lastMemoryStats.dxgiNonLocalBudgetBytes;
            govIn.dxgiNonLocalUsageBytes = st.lastMemoryStats.dxgiNonLocalUsageBytes;
            govIn.dxgiNonLocalBaselineBytes = sGovUseNetNonLocal
                ? sNetNonLocalBaselineTracker.baselineBytes()
                : sNonLocalBaselineBytes;
            govIn.worldTexResidentBytes = st.residentWorldTexGpuBytes;
            // The same number as the clean-up goes by: no clean-up closes the holes in the blocks.
            govIn.worldTexSlabBackedBytes = effectiveWorldBytesNow;
            govIn.worldTexBudgetTargetBytes = effectiveBudgetNow;
            govIn.staticArenaBytes = st.directPresentStaticVertexCapBytes + st.directPresentStaticIndexCapBytes;
            govIn.riggedArenaBytes = ngGov.riggedBindVertexCapBytes + ngGov.riggedIndexCapBytes +
                                     ngGov.skinnedCurrVertexCapBytes + ngGov.skinnedPrevPosCapBytes;
            govIn.uploadRingBytes = trackedUploadRingBytes;
            govIn.subtractUploadRingsFromDemotion = sGovUseNetNonLocal;
            const auto govDecision = firedodo_d3d12_vram_governor::evaluateUnifiedVramGovernor(govIn);
            sUnifiedVramGovernorAtomics.publish(govDecision);
            U32 pressureMaxDimNow = worldTexPressureMaxDim(
                st.lastMemoryStats.dxgiLocalBudgetBytes,
                st.lastMemoryStats.dxgiLocalUsageBytes,
                effectiveWorldBytesNow,
                effectiveBudgetNow);
            if (!isWorldTextureBudgetCapForTestActive())
            {
                pressureMaxDimNow = std::min(pressureMaxDimNow, govDecision.recommendedMaxDim);
            }
            sWorldTexPressureMaxDimAtomic.store(pressureMaxDimNow, std::memory_order_relaxed);
            FiredodoD3D12DiskBcnCache::instance().setPressureMaxDim(pressureMaxDimNow);
            {
                const U64 dxgiB = st.lastMemoryStats.dxgiLocalBudgetBytes;
                const U64 dxgiU = st.lastMemoryStats.dxgiLocalUsageBytes;
                const U64 headroomNow = (dxgiB > dxgiU) ? (dxgiB - dxgiU) : 0u;
                // Round 43: allow the single 64 MB pre-warmed world slab down to 512 MB DXGI headroom
                // (independent of soft residencyPressure) because refusing it under 11.5-12.5 GB VRAM
                // forces a 100-308 ms synchronous CreateHeap on the render thread when a 2K texture arrives.
                constexpr U64 kSlabPrewarmMinHeadroomBytes = 512ull * 1024ull * 1024ull;
                const bool allowSlabPrewarm =
                    st.directPresentWorldStarted &&
                    (dxgiB == 0u || headroomNow >= kSlabPrewarmMinHeadroomBytes);
                textureSlabAllocator().maintainWorldSlabPrewarm(st.directPresentDevice, allowSlabPrewarm);
            }
            serviceGpuBcnRawTrial(st.directPresentWorldStarted, residencyPressure);

            if (csmCpuTrace)
            {
                const auto& trace = *csmCpuTrace;
                std::ostringstream row;
                row << "{\"viewerFrame\":" << activeViewerFrameCount32()
                    << ",\"nativeSerial\":" << st.directPresentFrameSerial
                    << ",\"worldFence\":" << sigVal
                    << ",\"actualMode\":\"" << (trace.parallelTasks ? "parallel" : "serial") << "\""
                    << ",\"hasStaticCache\":" << (csmCanUseStaticShadowCache ? "true" : "false")
                    << ",\"sliceHitMask\":" << csmSliceHitMask
                    << ",\"plannedCopyMask\":" << (csmCanUseStaticShadowCache ? U32(csmStaticCopyCascadeMask) : 0u)
                    << ",\"plannedOverlayMask\":" << (csmCanUseStaticShadowCache ? U32(csmDynamicOverlayCascadeMask) : 0u)
                    << ",\"bindless\":" << (bindlessActiveThisFrame ? "true" : "false")
                    << ",\"splitDxrSubmit\":" << (ranDxrPrePostSplit ? "true" : "false")
                    << ",\"dispatchBeginNs\":" << trace.dispatch.beginNs
                    << ",\"batchJoinNs\":" << trace.dispatch.endNs
                    << ",\"stage1CloseBeginNs\":" << trace.stage1Close.beginNs
                    << ",\"stage1CloseEndNs\":" << trace.stage1Close.endNs
                    << ",\"tasks\":[";
                std::array<DWORD, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists> threads{};
                std::size_t threadCount = 0u;
                for (std::size_t i = 0u; i < trace.taskCount; ++i)
                {
                    const auto& task = trace.tasks[i];
                    std::size_t thread = 0u;
                    for (; thread < threadCount && threads[thread] != task.thread; ++thread) {}
                    if (thread == threadCount) threads[threadCount++] = task.thread;
                    if (i != 0u) row << ',';
                    row << "{\"taskOrdinal\":" << i << ",\"threadOrdinal\":" << thread
                        << ",\"caller\":" << (task.thread == trace.caller ? "true" : "false")
                        << ",\"kind\":\"" << task.kind << "\""
                        << ",\"beginNs\":" << task.task.beginNs << ",\"endNs\":" << task.task.endNs
                        << ",\"csmScopes\":[";
                    if (task.recordedCsm)
                    {
                        row << "{\"beginNs\":" << task.csm.beginNs << ",\"endNs\":" << task.csm.endNs
                            << ",\"shadowDraws\":" << task.shadowDraws
                            << ",\"overlayDraws\":" << task.overlayDraws
                            << ",\"staticIndirectCalls\":" << task.staticIndirectCalls
                            << ",\"staticIndirectDraws\":" << task.staticIndirectDraws << '}';
                    }
                    row << "]}";
                }
                row << "]}";
                LL_INFOS("Firedodo") << "D3D12CsmCpuRecord v=1 " << row.str() << LL_ENDL;
            }
            if (profileStaticCsmIndirect)
            {
                LL_INFOS("Firedodo")
                    << "[FiredodoCsmIndirect] frame=" << st.directPresentFrameSerial
                    << " batches=" << totalCsmStaticIndirectBatchesThisFrame
                    << " shadowDraws=" << perf.shadowDrawCount
                    << " cpuRecordMs=" << perf.cpuCommandRecordMs
                    << " fenceWaitMs=" << perf.cpuFenceWaitMs
                    << " indirectDraws=" << totalCsmStaticIndirectDrawsThisFrame
                    << " csmPrepareMs=" << csmPrepareMs
                    << " csmDrawRecordMs=" << totalCsmDrawRecordMs
                    << " cpuRecordPureMs=" << perf.cpuRecordPureMs << LL_ENDL;
            }

            perf.heapSwitchCount += sUnifiedAsyncHeapSwitchCount.exchange(0u, std::memory_order_relaxed);
            {
                const double frameWaitableMs = firedodo_frame_pacing::sLastWaitableMs.exchange(0.0, std::memory_order_relaxed);
                const double framePresentMs = firedodo_frame_pacing::sLastPresentMs.exchange(0.0, std::memory_order_relaxed);
                const double frameReflexSleepMs = firedodo_frame_pacing::sLastReflexSleepMs.exchange(0.0, std::memory_order_relaxed);
                sFramePacing300Tracker.recordBoundary(
                    tRecordStart,
                    perf.gpuTotalFrameMs,
                    perf.cpuSceneHarvestMs,
                    perf.cpuCommandRecordMs,
                    frameWaitableMs,
                    framePresentMs,
                    frameReflexSleepMs);
            }
            // Round 27 (measurement round): a frame whose record and submit took 40 ms or more logs
            // where the time went: the record breakdown and the eight longest timed phases (each
            // inclusive, so nested phases overlap). At most four reports per second.
            // Round 39: this frame's deferred releases on this thread (they run before the timed
            // phases, so a slow release showed as time no phase accounts for).
            const DeferredReleaseTiming relTiming = takeDeferredReleaseTiming();
            if (periodicCollector.collect)
            {
                const auto tSlowCheck = std::chrono::steady_clock::now();
                const double frameRecordMs = std::chrono::duration<double, std::milli>(tSlowCheck - tRecordStart).count();
                static thread_local std::chrono::steady_clock::time_point sNextSlowPhasesReport{};
                if (frameRecordMs >= 40.0 && tSlowCheck >= sNextSlowPhasesReport)
                {
                    sNextSlowPhasesReport = tSlowCheck + std::chrono::milliseconds(250);
                    const auto roundMs = [](double ms) noexcept { return std::round(ms * 10.0) / 10.0; };
                    constexpr std::size_t kTopPhases = 8u;
                    std::array<std::size_t, kPeriodicCpuProbeCount> order{};
                    for (std::size_t i = 0u; i < order.size(); ++i) order[i] = i;
                    std::partial_sort(order.begin(), order.begin() + kTopPhases, order.end(),
                        [&](std::size_t a, std::size_t b) {
                            return periodicCollector.totalNs[a] > periodicCollector.totalNs[b];
                        });
                    std::ostringstream topPhases;
                    for (std::size_t i = 0u; i < kTopPhases; ++i)
                    {
                        const double ms = static_cast<double>(periodicCollector.totalNs[order[i]]) * 1e-6;
                        if (ms < 0.5) break;
                        if (i != 0u) topPhases << ',';
                        topPhases << nativeSceneCpuPhaseName(static_cast<NativeSceneCpuPhase>(order[i])) << ':'
                                  << roundMs(ms);
                    }
                    double slowDxgiLocUsedMB = 0.0, slowDxgiLocBudMB = 0.0, slowDxgiNonLocUsedMB = 0.0;
                    querySlowFrameDxgiMemoryMB(st.directPresentDevice, slowDxgiLocUsedMB, slowDxgiLocBudMB, slowDxgiNonLocUsedMB);
                    LL_INFOS("Firedodo") << "[D3D12RecordSlowPhases] frame=" << st.directPresentFrameSerial
                        << " totalMs=" << roundMs(frameRecordMs)
                        << " recordMs=" << roundMs(perf.cpuCommandRecordMs)
                        << " afterRecordMs=" << roundMs(frameRecordMs - perf.cpuCommandRecordMs)
                        << " fenceWaitMs=" << roundMs(perf.cpuFenceWaitMs)
                        << " dxrCallbackMs=" << roundMs(perf.cpuDxrCallbackMs)
                        << " rrEvalMs=" << roundMs(perf.cpuRrEvalMs)
                        << " vbUpMs=" << roundMs(perf.cpuVertexUploadMs)
                        << " texUpMs=" << roundMs(perf.cpuTexUploadRecordMs)
                        << " relMs=" << roundMs(relTiming.ms)
                        << " relMaxMs=" << roundMs(relTiming.maxMs)
                        << " relMaxMB=" << roundMs(static_cast<double>(relTiming.maxBytes) / (1024.0 * 1024.0))
                        << " relN=" << relTiming.released
                        << " relToWorker=" << relTiming.toWorker
                        << " relToSpares=" << relTiming.toSpares
                        << " dxgiLocMB=" << slowDxgiLocUsedMB << "/" << slowDxgiLocBudMB
                        << " dxgiNonLocMB=" << slowDxgiNonLocUsedMB
                        << " top=" << topPhases.str() << LL_ENDL;
                }
            }
            {
                if (slot < 3u)
                {
                    st.directPresentSlotSkinVerts[slot] = perf.gpuSkinVertsDispatched;
                }
                firedodo_d3d12_crowd_step0::Step0GpuFrameSample s0Gpu{};
                s0Gpu.skinOnAsyncCompute = (perf.gpuSkinGfxMs <= 0.0) && asyncSkinThisFrame;
                s0Gpu.gpuSkinGfxMs = perf.gpuSkinGfxMs;
                s0Gpu.gpuAsyncCompPreMs = perf.gpuAsyncComputePreGfxMs;
                s0Gpu.gpuImpostorBakeMs = perf.gpuImpostorBakeMs;
                s0Gpu.skinVerts = (perf.gpuSkinGfxMs > 0.0 && completedSlotSkinVerts > 0u)
                    ? completedSlotSkinVerts
                    : perf.gpuSkinVertsDispatched;
                s0Gpu.skinSubJobs = perf.gpuSkinSubJobsDispatched;
                s0Gpu.impostorBakesSubmitted = perf.gpuImpostorBakesSubmitted;
                firedodo_d3d12_crowd_step0::step0CrowdTelemetry().recordGpu(s0Gpu);
            }
            if ((st.directPresentFrameSerial % 300u) == 0u)
            {
                const U32 activeDxrTierNow = firedodoGetActiveDxrQualityTier();
                std::uint32_t ommHasNow = 0u, ommEligNow = 0u;
                firedodoQueryDxrOmmCoverageCounts(&ommHasNow, &ommEligNow);
                const std::uint32_t dxrLightSpanNow = firedodoQueryDxrLightSlotSpan();
                const std::uint32_t dxrLightActiveNow = firedodoQueryDxrActivePunctualLightCount();
                LL_INFOS("Firedodo")
                    << "[D3D12PerfTelemetry] frame=" << st.directPresentFrameSerial
                    << " cpuHarvestMs=" << perf.cpuSceneHarvestMs
                    << " (2a=" << perf.cpuStep2aMs << ",2b=" << perf.cpuStep2bMs
                    << ",2bAv=" << perf.cpuStep2bAvatarMs << ",2bOct=" << perf.cpuStep2bOctreeMs
                    << ",2c=" << perf.cpuStep2cMs << ")"
                    << " cpuRecordMs=" << perf.cpuCommandRecordMs
                    << " (vbUpMs=" << perf.cpuVertexUploadMs << ",texUpMs=" << perf.cpuTexUploadRecordMs
                    << ",waitMs=" << perf.cpuFenceWaitMs << ")"
                    << " gpuTotalMs=" << perf.gpuTotalFrameMs
                    << " (copy=" << perf.gpuCopyUploadMs << ",shadow=" << perf.gpuShadowPassMs
                    << ",mirror=" << perf.gpuPlanarMirrorMs
                    << ",opaque=" << perf.gpuOpaquePassMs << ",alpha=" << perf.gpuAlphaPassMs << ")"
                    << " dxrGpu(as=" << (activeDxrTierNow > 0u ? perf.gpuDxrAsMs : 0.0)
                    << ",trace=" << (activeDxrTierNow > 0u ? perf.gpuDxrTraceMs : 0.0)
                    << ",restir=" << (activeDxrTierNow > 0u ? perf.gpuDxrRestirMs : 0.0)
                    << ",den=" << (activeDxrTierNow > 0u ? perf.gpuDxrDenoiseMs : 0.0)
                    << ",rr=" << (activeDxrTierNow > 0u ? perf.gpuDlssRrMs : 0.0)
                    << ",sr=" << perf.gpuDlssSrMs
                    << ",tier=" << activeDxrTierNow
                    << ",lights=" << dxrLightSpanNow << "/" << dxrLightActiveNow
                    << ",omm=" << ommHasNow << "/" << ommEligNow << ")"
                    << " drawsIdx=" << perf.drawIndexedCount
                    << " (staticArena=" << perf.staticDrawsFromArena << ",dyn=" << perf.dynamicDrawsUploaded
                    << ",shadow=" << perf.shadowDrawCount << ",shadowCulled=" << perf.shadowCulledCount << ")"
                    << " csmStaticIndirectBatches=" << totalCsmStaticIndirectBatchesThisFrame
                    << " csmInd=" << (gpuCsmIndirectActiveThisFrame ? 1 : 0)
                    << "/" << (activeDrawsTotalCount >= 1200u ? 1 : 0)
                    << " csmLate=" << csmGpuDigest.lateStaticCount
                    << " skinSub=" << perf.gpuSkinSubJobsDispatched
                    << " skinVerts=" << perf.gpuSkinVertsDispatched
                    << " poseHits=" << perf.gpuSkinPoseCacheHits
                    << " psoSw=" << perf.psoSwitchCount
                    << " descCalls=" << perf.rootDescTableCalls << " descSkipped=" << perf.redundantDescTableSkipped
                    << " barriers=" << perf.resourceBarrierCalls << "/" << perf.resourceTransitionsCount
                    << " dynKB=" << (perf.dynamicBytesUploaded / 1024u)
                    << " staticDeltaKB=" << (perf.staticArenaBytesUploaded / 1024u)
                    << " texKB=" << (perf.textureBytesUploaded / 1024u)
                    << " cpuRecordPureMs=" << perf.cpuRecordPureMs
                    << " pipeStats(sh0=" << st.lastPipeStats[0].IAPrimitives << "/"
                    << st.lastPipeStats[0].VSInvocations << "/" << st.lastPipeStats[0].PSInvocations
                    << ",pre=" << st.lastPipeStats[1].IAPrimitives << "/"
                    << st.lastPipeStats[1].VSInvocations << "/" << st.lastPipeStats[1].PSInvocations
                    << ",lit=" << st.lastPipeStats[2].IAPrimitives << "/"
                    << st.lastPipeStats[2].VSInvocations << "/" << st.lastPipeStats[2].PSInvocations
                    << ",alp=" << st.lastPipeStats[3].IAPrimitives << "/"
                    << st.lastPipeStats[3].VSInvocations << "/" << st.lastPipeStats[3].PSInvocations
                    << ")"
                    << " world=" << renderW << "x" << renderH << " sizeChanges=" << sWorldSize.changes()
                    << LL_ENDL;
                LL_INFOS("Firedodo")
                    << "[D3D12FurShell] frame=" << st.directPresentFrameSerial
                    << " fluffOn=" << (furFluffActiveThisFrame ? 1 : 0)
                    << " upsampleOn=" << (furShellUpsampleActiveThisFrame ? 1 : 0)
                    << " flagged=" << furFlaggedDrawsThisFrame
                    << " fur3D=" << (furShellUpsampleStagedThisFrame ? sFurShellUpsampleDraws.size() : 0u)
                    << " collapsed=" << fur3DCollapsedDrawsThisFrame
                    << " shells=" << fur3DShellInstancesThisFrame
                    << " furAlpha=" << furAlphaDrawsThisFrame
                    << " furPpll=" << furPpllDrawsThisFrame
                    << " skip(noCol=" << furSkipNoColThisFrame
                    << ",gate=" << furSkipGateThisFrame
                    << ",far=" << furSkipFarThisFrame << ")"
                    << LL_ENDL;

                const auto& rp2a = perf.step2aResolutionProfile;
                const U64 stOnlyKB = (perf.staticArenaBytesUploaded >= perf.riggedArenaBytesUploaded)
                    ? ((perf.staticArenaBytesUploaded - perf.riggedArenaBytesUploaded) / 1024u)
                    : 0u;
                const auto& ngPerfStats = nextGenState();
                const double rgAliasSavedMB =
                    static_cast<double>(
                        ngPerfStats.directTransientPool.lastPackStats().aliasedBytesSaved +
                        ngPerfStats.epilogueComputeTransientPool.lastPackStats().aliasedBytesSaved) /
                    (1024.0 * 1024.0);
                LL_INFOS("Firedodo")
                    << "[D3D12PerfPhases] frame=" << st.directPresentFrameSerial
                    << " geomPre=" << perf.cpuGeomPreHarvestMs
                    << " harvPre=" << perf.cpuHarvestPre2aMs
                    << " 2a(cand=" << perf.cpuStep2aCandidateCollectionMs
                    << ",sort=" << perf.cpuStep2aSortMs
                    << ",res=" << perf.cpuStep2aDrawResolutionMs
                    << ",pend=" << rp2a.pendingDraws
                    << ",wHits=" << rp2a.workerHits
                    << ",wJoin=" << rp2a.workerJoinMs
                    << ",seqN=" << rp2a.sequentialDraws
                    << ",seqMs=" << rp2a.sequentialDrawMs
                    << ",texRes=" << rp2a.textureResolveMs
                    << ",slcBld=" << rp2a.staticSliceBuildMs
                    << ",pickRet=" << perf.cpuStep2aPickAndRetainedMs
                    << ",retCap=" << perf.step2aRetainedCaptures << ")"
                    << " 2bAv(map=" << perf.cpuStep2bAvRiggedMapMs
                    << ",crw=" << perf.cpuStep2bAvCrowdMs
                    << ",arn=" << perf.cpuStep2bAvArenaMs
                    << ",rigKB=" << (perf.riggedArenaBytesUploaded / 1024u)
                    << ",upNew=" << perf.riggedUploadNewCount
                    << ",upGeom=" << perf.riggedUploadGeomCount
                    << ",upBake=" << perf.riggedUploadBakeCount
                    << ",upAsync=" << perf.riggedUploadAsyncCount
                    << ",wDef=" << perf.avatarWakesDeferred << ")"
                    << " ownMode=" << perf.ownerHierarchyMode
                    << " ss(tot=" << perf.cpuStateSortTotalMs
                    << ",drwG=" << perf.cpuStateSortDrawableGroupsMs
                    << ",brg=" << perf.cpuStateSortBridgesMs
                    << ",visG=" << perf.cpuStateSortVisibleGroupsMs
                    << ",visD=" << perf.cpuStateSortVisibleDrawablesMs
                    << ",pQ=" << perf.cpuStateSortPostQMs
                    << ",pDG=" << perf.cpuStateSortPostDrawableGeomMs
                    << ",pPrio=" << perf.cpuStateSortPostPriorityMs
                    << ",pMap=" << perf.cpuStateSortPostMapMs
                    << ",pMsh=" << perf.cpuStateSortPostMeshMs << ")"
                    << " ep(dlss=" << perf.cpuEpilogueDlssMs
                    << ",post=" << perf.cpuEpiloguePostMs
                    << ",uiR=" << perf.cpuEpilogueUiReplayMs
                    << ",uiSc=" << perf.cpuEpilogueUiScanMs
                    << ",comp=" << perf.cpuEpilogueCompositeMs << ")"
                    << " 2bOct(hit=" << perf.step2bOctBatchHit
                    << ",miss=" << perf.step2bOctMissReasonMask
                    << ",capSkip=" << perf.step2bOctCaptureSkipped
                    << ",sortN=" << perf.step2bOctSortedCount
                    << ",cand=" << perf.cpuStep2bOctCandMs
                    << ",par=" << perf.cpuStep2bOctParMs
                    << ",com=" << perf.cpuStep2bOctCommitMs
                    << ",cap=" << perf.cpuStep2bOctCaptureMs << ")"
                    << " harvPost=" << perf.cpuHarvestPost2cMs
                    << " stOnlyKB=" << stOnlyKB
                    << " ind=" << (perf.indirectActiveThisFrame ? 1u : 0u)
                    << " heapSw=" << perf.heapSwitchCount
                    << " ac=" << (asyncComputeEnabledThisFrame ? 1u : 0u)
                    << "(skin=" << (asyncSkinThisFrame ? 1u : 0u)
                    << ",clust=" << (asyncClusterThisFrame ? 1u : 0u)
                    << ",cull=" << (asyncStage1CullThisFrame ? 1u : 0u)
                    << ",epil=" << (ranAsyncEpilogueSplit ? 1u : 0u)
                    << ",copyEarly=" << ((asyncCopySubmittedEarly || bcnComputeSubmittedEarly) ? 1u : 0u)
                    << ",ovl=" << ((ranDxrUiOverlapThisFrame && ranAsyncEpilogueUiOverlapThisFrame) ? "both"
                                    : (ranDxrUiOverlapThisFrame ? "dxr"
                                    : (ranAsyncEpilogueUiOverlapThisFrame ? "ep" : "none")))
                    << ",comp=" << firedodoQueryLastDxrBlasCompactedCount() << ")"
                    << " alphaInd=" << (alphaIndPlan.ready ? 1u : 0u)
                    << "(draws=" << alphaIndPlan.totalDraws
                    << ",runs=" << alphaIndPlan.totalRuns
                    << ",vrs2x2=" << alphaIndPlan.vrs2x2Draws
                    << ",twoPassSkip=" << alphaIndPlan.twoPassSkippedDraws << ")"
                    << " eb=" << (ebActiveThisFrame ? 1u : 0u)
                    << " rgAliasSavedMB=" << rgAliasSavedMB
                    << " rec(active=" << (periodicCollector.active ? 1u : 0u)
                    << ",init=" << periodicCollector.ms(NativeSceneCpuPhase::InitialSetup)
                    << ",locPrb=" << periodicCollector.ms(NativeSceneCpuPhase::SetupLocalProbe)
                    << ",mulPrb=" << periodicCollector.ms(NativeSceneCpuPhase::SetupMultiProbes)
                    << ",texUp=" << periodicCollector.ms(NativeSceneCpuPhase::TextureUpload)
                    << ",frmSet=" << periodicCollector.ms(NativeSceneCpuPhase::FrameSetup)
                    << ",vbUp=" << periodicCollector.ms(NativeSceneCpuPhase::VertexUpload)
                    << ",stPrep=" << periodicCollector.ms(NativeSceneCpuPhase::StaticArenaPrepare)
                    << ",skPrep=" << periodicCollector.ms(NativeSceneCpuPhase::GpuSkinPrepare)
                    << ",drwPrep=" << periodicCollector.ms(NativeSceneCpuPhase::DrawPreparation)
                    << ",pktPrep=" << periodicCollector.ms(NativeSceneCpuPhase::PacketPreparation)
                    << ",preDrw=" << periodicCollector.ms(NativeSceneCpuPhase::PreDrawSetup)
                    << ",parRec=" << periodicCollector.ms(NativeSceneCpuPhase::ParallelSceneRecord)
                    << ",serRec=" << periodicCollector.ms(NativeSceneCpuPhase::SerialSceneRecord)
                    << ",epil=" << periodicCollector.ms(NativeSceneCpuPhase::SceneEpilogue)
                    << ",dxrCls=" << periodicCollector.ms(NativeSceneCpuPhase::DxrStage1Close)
                    << ",dxrEx=" << periodicCollector.ms(NativeSceneCpuPhase::DxrStage1Execute)
                    << ",dxrCmt=" << periodicCollector.ms(NativeSceneCpuPhase::DxrSceneCommit)
                    << ",dxrCb=" << periodicCollector.ms(NativeSceneCpuPhase::DxrCallback)
                    << ",skBlas=" << periodicCollector.ms(NativeSceneCpuPhase::DxrSkinnedBlasPrepare)
                    << ",stBlas=" << periodicCollector.ms(NativeSceneCpuPhase::DxrStaticBlasPrepare)
                    << ",instUp=" << periodicCollector.ms(NativeSceneCpuPhase::DxrInstanceUpload)
                    << ",accRec=" << periodicCollector.ms(NativeSceneCpuPhase::DxrAccelerationRecord)
                    << ",rayRec=" << periodicCollector.ms(NativeSceneCpuPhase::DxrRayRecord)
                    << ",dxrSub=" << periodicCollector.ms(NativeSceneCpuPhase::DxrSubmit)
                    << ")"
                    << " gpuSub(pre=" << perf.gpuPrepassMs
                    << ",hiz=" << perf.gpuHiZCullMs
                    << ",gtao=" << perf.gpuGtaoMs
                    << ",lit=" << perf.gpuOpaqueLitMs
                    << ",wat=" << perf.gpuWaterMs
                    << ",epil=" << perf.gpuEpilogueMs
                    << ",epPost=" << perf.gpuEpiloguePostMs
                    << ",skinGfx=" << perf.gpuSkinGfxMs
                    << ",impBake=" << perf.gpuImpostorBakeMs << ")"
                    << " alpSub(prep=" << perf.gpuAlphaPrepMs
                    << ",draw=" << perf.gpuAlphaDrawMs
                    << ",ppll1=" << perf.gpuAlphaPpllFirstMs
                    << ",ppllN=" << alphaIndPlan.ppllBracketCount
                    << ",unlit=" << alphaIndPlan.unlitAlphaDraws
                    << ",pbr=" << alphaIndPlan.pbrLitAlphaDraws
                    << ",leg=" << alphaIndPlan.legacyLitAlphaDraws << ")"
                    << " litSub(opq=" << perf.gpuOpaqueLitPureMs
                    << ",msk=" << perf.gpuOpaqueLitMaskMs
                    << ",sky=" << perf.gpuOpaqueLitSkyMs << ")"
                    << " dxrSub(rad=" << (activeDxrTierNow > 0u ? perf.gpuDxrRadCacheMs : 0.0)
                    << ",wat=" << (activeDxrTierNow > 0u ? perf.gpuDxrWaterRtMs : 0.0)
                    << ",rgi=" << (activeDxrTierNow > 0u ? perf.gpuDxrRestirGiMs : 0.0)
                    << ",den=" << (activeDxrTierNow > 0u ? perf.gpuDxrHandDenoiseMs : 0.0)
                    << ",comp=" << (activeDxrTierNow > 0u ? perf.gpuDxrCompositeMs : 0.0) << ")"
                    << " qTs(compPre=" << perf.gpuAsyncComputePreGfxMs
                    << ",compEpil=" << perf.gpuAsyncComputeEpilogueMs
                    << ",copy=" << perf.gpuAsyncCopyQueueMs
                    << ",ovlMs=" << perf.gpuAsyncComputeDirectOverlapMs
                    << ",copyOvlMs=" << perf.gpuAsyncCopyDirectOverlapMs
                    << ",cal=" << (perf.gpuClockCalibrationValid ? 1 : 0)
                    << ",copyCal=" << (perf.gpuCopyClockCalibrationValid ? 1 : 0) << ")"
                    << LL_ENDL;

                {
                    const auto s0 = firedodo_d3d12_crowd_step0::step0CrowdTelemetry().consumeSummary();
                    LL_INFOS("Firedodo")
                        << "[D3D12CrowdStep0Telemetry] frame=" << st.directPresentFrameSerial
                        << " n=" << s0.harvestFrames
                        << " 2bAvZones(3d=" << s0.near3dAvgCount << "/" << s0.near3dAvgMs << "ms/max" << s0.near3dMaxMs
                        << ",trans=" << s0.transAvgCount << "/" << s0.transAvgMs << "ms/max" << s0.transMaxMs
                        << ",imp=" << s0.impAvgCount << "/" << s0.impAvgMs << "ms/max" << s0.impMaxMs
                        << ",mapAvg=" << s0.rigMapAvgMs << "/max" << s0.rigMapMaxMs
                        << ",arnAvg=" << s0.arenaAvgMs << ")"
                        << " gpuSkin(gfxN=" << s0.gpuSkinGfxFrames
                        << ",gfxAvg=" << s0.gpuSkinGfxAvgMs
                        << ",gfxMax=" << s0.gpuSkinGfxMaxMs
                        << ",msPerMVert=" << s0.gpuSkinGfxMsPerMVert
                        << ",acN=" << s0.gpuSkinAcFrames
                        << ",acAvg=" << s0.gpuSkinAcAvgMs
                        << ",vertsAvg=" << s0.gpuSkinVertsAvg << ")"
                        << " impBakeGpu(n=" << s0.impBakeGpuFrames
                        << ",bakes=" << s0.impBakeTotalAvatars
                        << ",avg=" << s0.impBakeGpuAvgMs
                        << ",max=" << s0.impBakeGpuMaxMs << ")"
                        << " avDraws(opq=" << s0.avOpqAvg
                        << ",alp=" << s0.avAlpAvg
                        << ",imp=" << s0.avImpAvg
                        << ",worldOpq=" << s0.worldOpqAvg
                        << ",worldAlp=" << s0.worldAlpAvg << ")"
                        << " danceSync(valid=" << (s0.hasDanceSync ? 1 : 0)
                        << ",av=" << s0.lastDanceSync.sampledAvatars
                        << ",active=" << s0.lastDanceSync.withActiveMotion
                        << ",sameAnim=" << s0.lastDanceSync.sameMotionAvatars
                        << "(" << s0.lastDanceSync.sameMotionPct() << "%)"
                        << ",syncedPhase=" << s0.lastDanceSync.syncedPhaseAvatars
                        << "(" << s0.lastDanceSync.syncedPhasePct() << "%)"
                        << ",topGrp=" << s0.lastDanceSync.topMotionGroupSize
                        << "/" << s0.lastDanceSync.topSyncedGroupSize
                        << ",uniq=" << s0.lastDanceSync.uniqueMotions << ")"
                        << LL_ENDL;
                }
                if (firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled())
                {
                    const auto& pTel = firedodo_d3d12_avatar_proxy::avatarProxyTelemetry();
                    LL_INFOS("Firedodo")
                        << "[D3D12AvatarProxy] frame=" << st.directPresentFrameSerial
                        << " ready=" << pTel.proxiesReadyCount.load(std::memory_order_relaxed)
                        << " building=" << pTel.proxiesBuildingCount.load(std::memory_order_relaxed)
                        << " draws=" << pTel.proxyDrawsLastFrame.load(std::memory_order_relaxed)
                        << " verts=" << pTel.proxyVertsLastFrame.load(std::memory_order_relaxed)
                        << " tris=" << pTel.proxyTrisLastFrame.load(std::memory_order_relaxed)
                        << " builds=" << pTel.proxyBuildsCompletedTotal.load(std::memory_order_relaxed)
                        << " diskHits=" << pTel.proxyDiskCacheHitsTotal.load(std::memory_order_relaxed)
                        << " matUpdates=" << pTel.proxyMatOnlyUpdatesTotal.load(std::memory_order_relaxed)
                        << " geomRebuilds=" << pTel.proxyGeomRebuildsTotal.load(std::memory_order_relaxed)
                        << " arenaMB=" << (static_cast<double>(pTel.proxyArenaBytesResident.load(std::memory_order_relaxed)) / (1024.0 * 1024.0))
                        << LL_ENDL;
                }

                const auto pacingSummary = sFramePacing300Tracker.summarize();
                LL_INFOS("Firedodo")
                    << "[D3D12FramePacing300] frame=" << st.directPresentFrameSerial
                    << " n=" << pacingSummary.n
                    << " avgFps=" << pacingSummary.avgFps
                    << " p50=" << pacingSummary.p50
                    << " p90=" << pacingSummary.p90
                    << " p95=" << pacingSummary.p95
                    << " p99=" << pacingSummary.p99
                    << " max=" << pacingSummary.max
                    << " 1%lowFps=" << pacingSummary.low1PctFps
                    << " 0.1%lowFps=" << pacingSummary.low01PctFps
                    << " gpuP50=" << pacingSummary.gpuP50
                    << " gpuP95=" << pacingSummary.gpuP95
                    << " gpuP99=" << pacingSummary.gpuP99
                    << " harvP50=" << pacingSummary.harvP50
                    << " harvP95=" << pacingSummary.harvP95
                    << " harvP99=" << pacingSummary.harvP99
                    << " recP50=" << pacingSummary.recP50
                    << " recP95=" << pacingSummary.recP95
                    << " recP99=" << pacingSummary.recP99
                    << " waitableMs=" << pacingSummary.waitableMs
                    << " presentMs=" << pacingSummary.presentMs
                    << " reflexSleepMs=" << pacingSummary.reflexSleepMs
                    << " waitableP95=" << pacingSummary.waitableP95
                    << " presentP95=" << pacingSummary.presentP95
                    << " reflexSleepP95=" << pacingSummary.reflexSleepP95
                    << LL_ENDL;
            }
        }
        return st.directPresentCompositeD3D12 != nullptr;
    }
} // namespace firedodo_d3d12_cutover

void firedodoQueryLastFrameGpuAndHarvestMs(double& outGpuMs, double& outHarvestMs) noexcept
{
    auto& st = firedodo_d3d12_cutover::nativeCutoverState();
    const std::uint64_t gpuBits = st.lastGpuTotalFrameMsBits.load(std::memory_order_relaxed);
    const std::uint64_t harvBits = st.lastCpuHarvestMsBits.load(std::memory_order_relaxed);
    std::memcpy(&outGpuMs, &gpuBits, sizeof(outGpuMs));
    std::memcpy(&outHarvestMs, &harvBits, sizeof(outHarvestMs));
}

double firedodoQueryLastFrameAvatarHarvestMs() noexcept
{
    auto& st = firedodo_d3d12_cutover::nativeCutoverState();
    const std::uint64_t avBits = st.lastCpuAvatarHarvestMsBits.load(std::memory_order_relaxed);
    double outAvatarHarvestMs = 0.0;
    std::memcpy(&outAvatarHarvestMs, &avBits, sizeof(outAvatarHarvestMs));
    return outAvatarHarvestMs;
}

double firedodoQueryLastFrameGpuRasterMs() noexcept
{
    auto& st = firedodo_d3d12_cutover::nativeCutoverState();
    const std::uint64_t rasterBits = st.lastGpuRasterFrameMsBits.load(std::memory_order_relaxed);
    double outRasterMs = 0.0;
    std::memcpy(&outRasterMs, &rasterBits, sizeof(outRasterMs));
    return outRasterMs;
}

U32 firedodoQueryUnifiedVramGovernorLevel() noexcept
{
    return firedodo_d3d12_cutover::sUnifiedVramGovernorAtomics.level.load(std::memory_order_relaxed);
}
