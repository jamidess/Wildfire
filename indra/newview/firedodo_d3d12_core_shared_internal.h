// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_core_shared_internal.h
 * @brief Shared internal state, structs, and cross-TU helper declarations for firedodo_d3d12_cutover_core (M3d).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_vram_governor_internal.h"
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

extern bool gSnapshot;
extern bool gCubeSnapshot;
extern bool gDisconnected;
extern bool gHeadlessClient;
extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
extern bool firedodoCompileD3D12HlslBytecode(
    ID3D12Device* device,
    const char* virtualName,
    const char* hlslSource,
    std::size_t hlslLength,
    const char* entryPoint,
    const char* targetStage,
    bool preferSm66Dxil,
    std::vector<std::uint8_t>& outBytecode) noexcept;
extern std::string firedodoBuildSpecializedLitMeshPsHlsl(
    std::uint32_t specializedKind,
    bool alphaMaskDiscard,
    bool pbrEmissiveRgb);
extern const char* firedodoGetGpuSkinningComputeHlsl() noexcept;
extern const char* firedodoGetSkinnedTangentComputeHlsl() noexcept;
extern const char* firedodoGetDepthThinGBufferVelocityPrepassHlsl() noexcept;
extern const char* firedodoGetHiZPyramidAndPredicationComputeHlsl() noexcept;
extern const char* firedodoGetComputeAutoExposureHlsl() noexcept;
extern const char* firedodoGetGpuBcnMipAndCompressComputeHlsl() noexcept;
extern const char* firedodoGetDlssReactiveMaskComputeHlsl() noexcept;
extern const char* firedodoGetDxrHdrReflectionCompositeHlsl() noexcept;
extern const char* firedodoGetWboitResolveHlsl() noexcept;
extern const char* firedodoGetPpllOitResolveAndClearHlsl() noexcept;
extern const char* firedodoGetDxrDenoiseHlsl() noexcept;
extern const char* firedodoGetNativeVrsComputeHlsl() noexcept;
extern const char* firedodoGetNativeTaaResolveComputeHlsl() noexcept;
extern const char* firedodoGetNativeVolumetricRaysComputeHlsl() noexcept;
extern const char* firedodoGetNativeSsgiComputeHlsl() noexcept;
extern const char* firedodoGetNativeSsrComputeHlsl() noexcept;
extern const char* firedodoGetNativeSsrMinHiZComputeHlsl() noexcept;
extern const char* firedodoGetNativeContactShadowsComputeHlsl() noexcept;
extern const char* firedodoGetNativeSkinSeparableSssComputeHlsl() noexcept;
extern const char* firedodoGetNativeVolumetricFogComputeHlsl() noexcept;
extern const char* firedodoGetScreenSpaceSunShadowComputeHlsl() noexcept;
extern bool firedodoSupportsD3D12Sm66Bindless(ID3D12Device* dev) noexcept;
extern bool firedodoCompileD3D12Sm66BindlessBytecode(
    ID3D12Device* dev,
    const char* cacheTag,
    const char* hlslSrc,
    std::size_t hlslLen,
    const char* entryPoint,
    const char* targetProfile,
    const D3D_SHADER_MACRO* defines,
    std::vector<std::uint8_t>& outBytecode,
    std::string* outError = nullptr) noexcept;
extern bool firedodoCompileD3D12Sm69BindlessBytecode(
    ID3D12Device* dev,
    const char* cacheTag,
    const char* hlslSrc,
    std::size_t hlslLen,
    const char* entryPoint,
    const char* targetProfile,
    const D3D_SHADER_MACRO* defines,
    std::vector<std::uint8_t>& outBytecode,
    std::string* outError = nullptr) noexcept;
extern const char* firedodoGetBindlessCutover3DAndSkyHlsl() noexcept;
extern const char* firedodoGetBindlessSpecializedLitMeshPsHlsl(std::uint32_t specKind) noexcept;
extern const char* firedodoGetBindlessPrepassHlsl() noexcept;
extern const char* firedodoGetBindlessIndirectCullComputeHlsl() noexcept;
extern const char* firedodoGetBindlessCsmIndirectComputeHlsl() noexcept;
extern const char* firedodoGetBindlessClusterBuildComputeHlsl() noexcept;

namespace firedodo_streamline { struct DlssCameraConstants; }
extern void firedodoSetNextDlssCameraConstants(const firedodo_streamline::DlssCameraConstants& camera) noexcept;

extern bool firedodoPrepareNativeD3D12DlssFrame(
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight,
    float* outSharpness,
    bool* outResetHistory,
    bool hasEngineExposureTexture = false) noexcept;

// The smallest size the DLSS level in use takes, 0 x 0 when it takes only one.
extern void firedodoGetNativeD3D12DlssLeastSize(std::uint32_t& outWidth, std::uint32_t& outHeight) noexcept;

extern bool firedodoRecordNativeD3D12DlssEvaluateHdr(
    ID3D12GraphicsCommandList* cmdList,
    ID3D12Resource* worldHdrInput,
    D3D12_RESOURCE_STATES worldHdrInputState,
    ID3D12Resource* worldHdrOutput,
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore,
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter,
    ID3D12Resource* depthInput,
    D3D12_RESOURCE_STATES depthInputState,
    ID3D12Resource* velocityInput,
    D3D12_RESOURCE_STATES velocityInputState,
    ID3D12Resource* normalRoughnessInput,
    D3D12_RESOURCE_STATES normalRoughnessInputState,
    std::uint32_t renderWidth,
    std::uint32_t renderHeight,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    float mvScaleX,
    float mvScaleY,
    float jitterOffsetPxX,
    float jitterOffsetPxY,
    float sharpness,
    bool resetHistory,
    ID3D12Resource* reactiveMaskInput,
    D3D12_RESOURCE_STATES reactiveMaskInputState,
    ID3D12Resource* exposureInput = nullptr,
    D3D12_RESOURCE_STATES exposureInputState = D3D12_RESOURCE_STATE_COMMON,
    float exposureScale = 1.0f) noexcept;

extern bool firedodoIsNativeD3D12StreamlineFrameGenActive() noexcept;
extern bool firedodoIsStagedDlssRrRuntimeAvailable() noexcept;
extern void firedodoSetCurrentFrameDlssRrEvalDecision(bool willEvaluate) noexcept;
extern bool firedodoQueryCurrentFrameDlssRrEvalDecision() noexcept;
extern void firedodoSetCurrentFrameSkipHandDenoiseForRr(bool skipHandDenoise) noexcept;
extern bool firedodoQueryCurrentFrameSkipHandDenoiseForRr() noexcept;
extern void firedodoSetCurrentFrameRestirTemporalDenoiseActive(bool active) noexcept;
extern bool firedodoQueryCurrentFrameRestirTemporalDenoiseActive() noexcept;
extern bool firedodoIsDxrRestirDiReadyForFrame(std::uint32_t renderWidth, std::uint32_t renderHeight) noexcept;
extern bool firedodoWasLastDxrRestirGiDispatched() noexcept;
extern void firedodoSetDxrTeleportBlasBurstActive(bool active) noexcept;
extern void firedodoResetDxrRestirHistoryForSnapshot() noexcept;
extern void firedodoPublishDxrActivePunctualLightCount(std::uint32_t activeCount) noexcept;
extern std::uint32_t firedodoQueryDxrActivePunctualLightCount() noexcept;
extern bool firedodoEvaluateNativeD3D12DlssRrPreTonemap(
    ID3D12Resource* worldHdrInput,
    D3D12_RESOURCE_STATES worldHdrInputState,
    ID3D12Resource* worldHdrOutput,
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore,
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter,
    ID3D12Resource* depthInput,
    D3D12_RESOURCE_STATES depthInputState,
    ID3D12Resource* velocityInput,
    D3D12_RESOURCE_STATES velocityInputState,
    ID3D12Resource* diffuseAlbedoGuide,
    ID3D12Resource* specularAlbedoGuide,
    ID3D12Resource* normalRoughnessGuide,
    std::uint32_t renderWidth,
    std::uint32_t renderHeight,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    float mvScaleX,
    float mvScaleY,
    float jitterOffsetPxX,
    float jitterOffsetPxY,
    bool resetHistory,
    const float* worldToViewColVec16 = nullptr,
    const float* viewToClipColVec16 = nullptr,
    ID3D12Resource* exposureInput = nullptr,
    D3D12_RESOURCE_STATES exposureInputState = D3D12_RESOURCE_STATE_COMMON,
    float exposureScale = 1.0f,
    ID3D12Resource* reactiveMaskInput = nullptr,
    D3D12_RESOURCE_STATES reactiveMaskInputState = D3D12_RESOURCE_STATE_COMMON,
    ID3D12Resource* hitDistanceGuide = nullptr,
    ID3D12GraphicsCommandList* cmdList = nullptr,
    ID3D12Resource* transparencyHintInput = nullptr,
    D3D12_RESOURCE_STATES transparencyHintInputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
    ID3D12Resource* sssGuideInput = nullptr,
    D3D12_RESOURCE_STATES sssGuideInputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) noexcept;
extern bool firedodoIsNativeRtxBudgetSuppressed() noexcept;
extern bool firedodoIsNativePtVramSoftPressure() noexcept;
extern std::uint64_t firedodoQueryBridgeDeferredReleaseBytes() noexcept;
extern std::uint64_t firedodoQueryDxrReservedVramForResumeBytes() noexcept;
extern bool firedodoIsUrgentSlabReclaimRequested() noexcept;
namespace firedodo_streamline
{
    extern bool hasDlssRrPendingRetryReady() noexcept;
}
extern void firedodoSetAsyncDxrDeferWaitForDirectOverlap(bool defer) noexcept;
extern bool firedodoHasPendingAsyncDxrCompute() noexcept;
extern bool firedodoFinishPendingAsyncDxrComputeOnDirectQueue() noexcept;
extern std::uint32_t firedodoQueryLastDxrBlasCompactedCount() noexcept;

namespace firedodo_d3d12_cutover
{
    // M3d: Delay-load zero-GL counters
    extern std::atomic<std::uint32_t> sZeroGlOpenGlPreLoadCount;
    extern std::atomic<std::uint32_t> sZeroGlOpenGlPreGetProcCount;

    // M3d: Shared world texture / render / lifecycle globals defined in firedodo_d3d12_cutover_core.cpp
    extern std::atomic<std::uint32_t> sDirtyWorldTexUploadCountAtomic;
    extern std::atomic<std::size_t> sDirtyWorldTexUploadBytesAtomic;
    extern std::atomic<std::uint32_t> sPendingWorldTexStagingCount;
    extern std::atomic<std::size_t> sPendingWorldTexStagingBytes;

    inline constexpr U32 kMaxWorldTexDirtyResidencySlots = 256u;
    inline constexpr U32 kDirectNativeSrvDirtyWords = (kUnifiedWorldSyncEnd + 63u) / 64u;
    inline constexpr std::size_t kWorldTexKeyEvictBuckets = 32768u;
    inline constexpr U32 kPacedWorldBudgetMaxEvictions = 128u;
    inline constexpr U64 kPacedWorldBudgetMaxBytes = 256ull * 1024ull * 1024ull;
    inline constexpr U32 kWorldTextureMipCohortLimit = 8u;
    inline constexpr U64 kWorldTextureMipCohortMinSavingBytes = 1024ull * 1024u;

    extern std::atomic<U64> sWorldTexRegistryLockCount;
    extern std::atomic<U64> sWorldTexRegistryMaxWaitNs;

    bool recordCacheOptEnabled() noexcept;
    void recordWorldTexDirtyResidencySlot(U32 wi) noexcept;
    void bumpWorldTexResidencyMutationEpoch() noexcept;
    void syncWorldTexGpuBc5BitLocked(U32 wi, bool isBc5) noexcept;
    void markMasterSrvDescriptorDirtyLocked(U32 descIdx) noexcept;

    struct WorldTexRegistryLockGuard
    {
        std::mutex& mtx;
        explicit WorldTexRegistryLockGuard(FiredodoD3D12NativeCutoverState& st) noexcept
            : mtx(st.mutex)
        {
            const auto t0 = std::chrono::steady_clock::now();
            mtx.lock();
            const auto t1 = std::chrono::steady_clock::now();
            const U64 waitNs = static_cast<U64>(
                std::max<long long>(0ll, std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
            sWorldTexRegistryLockCount.fetch_add(1u, std::memory_order_relaxed);
            U64 curMax = sWorldTexRegistryMaxWaitNs.load(std::memory_order_relaxed);
            while (waitNs > curMax &&
                   !sWorldTexRegistryMaxWaitNs.compare_exchange_weak(
                       curMax, waitNs, std::memory_order_relaxed, std::memory_order_relaxed))
            {
            }
        }
        ~WorldTexRegistryLockGuard() noexcept
        {
            mtx.unlock();
        }
        WorldTexRegistryLockGuard(const WorldTexRegistryLockGuard&) = delete;
        WorldTexRegistryLockGuard& operator=(const WorldTexRegistryLockGuard&) = delete;
    };

    inline void firedodoComputeAvatarImpostorStripOrigin(
        U32 atlasSlot,
        U32& outSliceIdx,
        U32& outStripPxX,
        U32& outStripPxY) noexcept
    {
        firedodoDecodeAvatarImpostorAtlasSlot(atlasSlot, outSliceIdx, outStripPxX, outStripPxY);
    }

    // Per-frame-slot [0..2] dirty descriptor tracking for directPresentSrvMasterHeap -> directPresentSrvHeap.

    struct DirectNativeStaticShadowCacheState
    {
        ID3D12Resource* directPresentStaticShadowCacheD3D12 = nullptr;
        ID3D12DescriptorHeap* dsvHeap = nullptr;
        ID3D12Resource* staticVb = nullptr;
        ID3D12Resource* staticIb = nullptr;
        bool pbrAuthoredMask = false;
        U8 directShadowSliceStaticSeedMask = 0u;
        U8 directShadowSliceDirtyByDynamicMask = 0u;
        U8 staticShadowClearedInitMask = 0u;
        std::array<FiredodoCsmCascadeStaticCacheSliceMeta, kDirectNativeCsmStaticCacheCascadeCount> cascades{};
        std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> sliceStaticUploadedVerts{};
        std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> sliceStaticUploadedIndices{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> sliceStaticRecycleEpoch{};

        void invalidate() noexcept
        {
            directShadowSliceStaticSeedMask = 0u;
            directShadowSliceDirtyByDynamicMask = 0u;
            sliceStaticUploadedVerts.fill(0u);
            sliceStaticUploadedIndices.fill(0u);
            sliceStaticRecycleEpoch.fill(0u);
            for (auto& sl : cascades)
            {
                sl = FiredodoCsmCascadeStaticCacheSliceMeta{};
            }
        }

        void release(bool deferRelease = false) noexcept
        {
            const U64 cacheWidth =
                directPresentStaticShadowCacheD3D12
                    ? directPresentStaticShadowCacheD3D12->GetDesc().Width
                    : 0u;
            invalidate();
            staticShadowClearedInitMask = 0u;
            if (dsvHeap)
            {
                if (!deferRelease || !firedodoDeferReleaseD3D12ObjectOnNativeFence(dsvHeap, 0u))
                {
                    dsvHeap->Release();
                }
                dsvHeap = nullptr;
            }
            if (directPresentStaticShadowCacheD3D12)
            {
                const U64 estBytes =
                    cacheWidth * cacheWidth * kDirectNativeCsmStaticCacheCascadeCount * 4u;
                if (!deferRelease ||
                    !firedodoDeferReleaseD3D12ObjectOnNativeFence(directPresentStaticShadowCacheD3D12, estBytes))
                {
                    directPresentStaticShadowCacheD3D12->Release();
                }
                directPresentStaticShadowCacheD3D12 = nullptr;
            }
            staticVb = nullptr;
            staticIb = nullptr;
        }
    };

    struct DirectNativeProjectorShadowCacheSliceMeta
    {
        bool valid = false;
        std::array<S64, 12> quantLinear3x3{};
        std::array<S64, 4> quantWorldCol3{};
        std::array<S64, 4> quantWorldSphere{};
        U64 staticArenaUploadedGen = 0u;
        U64 castersHash = 0u;
        U64 maskedTexReadyHash = 0u;
        U32 opaqueCasterCount = 0u;
        U32 maskedCasterCount = 0u;
        U64 lastBakeFrame = 0u;
    };

    struct DirectNativeStaticProjectorShadowCacheState
    {
        ID3D12Device* boundDevice = nullptr;
        ID3D12Resource* cacheDepthD3D12 = nullptr;
        ID3D12Resource* staticVb = nullptr;
        ID3D12Resource* staticIb = nullptr;
        bool pbrAuthoredMask = false;
        std::array<DirectNativeProjectorShadowCacheSliceMeta, kDirectNativeProjectorShadowSlotCount> slices{};

        void invalidate() noexcept
        {
            for (auto& sl : slices)
            {
                sl = DirectNativeProjectorShadowCacheSliceMeta{};
            }
        }

        void release(bool deferRelease = false) noexcept
        {
            invalidate();
            if (cacheDepthD3D12)
            {
                const U64 estBytes =
                    static_cast<U64>(kDirectNativeProjectorShadowMapDim) *
                    kDirectNativeProjectorShadowMapDim *
                    kDirectNativeProjectorShadowSlotCount * 4u;
                if (!deferRelease ||
                    !firedodoDeferReleaseD3D12ObjectOnNativeFence(cacheDepthD3D12, estBytes))
                {
                    cacheDepthD3D12->Release();
                }
                cacheDepthD3D12 = nullptr;
            }
            boundDevice = nullptr;
            staticVb = nullptr;
            staticIb = nullptr;
            pbrAuthoredMask = false;
        }
    };
    extern DirectNativeStaticShadowCacheState sStaticShadowCache;
    extern DirectNativeStaticProjectorShadowCacheState sStaticProjectorShadowCache;

    struct StaticCasterTrackerKey
    {
        U32 drawId = 0u;
        U32 firstIndex = 0u;
        U32 indexCount = 0u;
        S32 baseVertex = 0;
        U32 dupOrdinal = 0u;

        bool operator==(const StaticCasterTrackerKey& o) const noexcept
        {
            return drawId == o.drawId &&
                firstIndex == o.firstIndex &&
                indexCount == o.indexCount &&
                baseVertex == o.baseVertex &&
                dupOrdinal == o.dupOrdinal;
        }
    };

    struct StaticCasterTrackerKeyHash
    {
        std::size_t operator()(const StaticCasterTrackerKey& k) const noexcept
        {
            std::size_t h = static_cast<std::size_t>(k.drawId) * 0x9E3779B97F4A7C15ull;
            h ^= static_cast<std::size_t>(k.firstIndex) + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            h ^= static_cast<std::size_t>(k.indexCount) + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            h ^= static_cast<std::size_t>(static_cast<U32>(k.baseVertex)) + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            h ^= static_cast<std::size_t>(k.dupOrdinal) + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            return h;
        }
    };

    struct StaticCasterMotionEntry
    {
        U64 lastTransformHash = 0u;
        U64 lastSliceRevision = 0u;
        U64 lastArenaGeneration = 0u;
        std::array<float, 12> lastWorldAffine3x4{};
        U64 lastSeenFrame = 0u;
        U32 cooldownRemaining = 0u;
        U8 mapsWithout = 0x0Fu; // one bit per cascade whose stored map was drawn without this caster
        bool hasLastTransform = false;
    };

    class StaticArenaCasterMotionTracker
    {
    public:
        static constexpr U32 kCooldownFrames = 12u;
        static constexpr U64 kEvictUnseenFrames = 240u;
        static constexpr U8 kAllMaps = static_cast<U8>((1u << kDirectNativeCsmStaticCacheCascadeCount) - 1u);

        void clear() noexcept
        {
            slots.clear();
            drawDupOrdinals.clear();
            mapDrawnAt.fill(0u);
            liveCount = 0u;
            usedCount = 0u;
            frameCounter = 0u;
        }

        // Tells for every draw whether it counts as moving, and which stored cascade maps were drawn
        // without it. Those cascades must draw it on top of the stored map: a caster that comes to rest
        // leaves the moving ones at once, but the stored maps are redrawn one after the other.
        void prepareFrame(
            const std::vector<D3D12NativeMeshDrawItem>& draws,
            const std::array<float, 3>& cameraOrigin,
            U64 arenaGeneration,
            std::vector<U8>& outEffectiveDynamic,
            std::vector<U8>& outMapsWithout)
        {
            ++frameCounter;
            outEffectiveDynamic.assign(draws.size(), 0u);
            outMapsWithout.assign(draws.size(), 0u);
            drawDupOrdinals.assign(draws.size(), kUntracked);
            const U64 curFrame = frameCounter;
            const U64 lastMapDrawnAt = *std::max_element(mapDrawnAt.begin(), mapDrawnAt.end());

            const std::size_t minNeeded = std::max<std::size_t>(256u, draws.size() * 2u);
            if (slots.empty() || ((usedCount + draws.size()) * 10u >= slots.size() * 7u && slots.size() < minNeeded * 2u))
            {
                std::size_t newCap = slots.empty() ? 512u : slots.size();
                while (newCap < minNeeded)
                {
                    newCap <<= 1u;
                }
                if (newCap > slots.size())
                {
                    rehash(newCap, curFrame, false);
                }
            }

            const bool useFastHashPath = recordCacheOptEnabled();

            auto buildCurAffine = [&](const D3D12NativeMeshDrawItem& draw) noexcept -> std::array<float, 12> {
                std::array<float, 12> curAffine{};
                for (std::size_t r = 0u; r < 3u; ++r)
                {
                    const std::size_t base = r * 4u;
                    curAffine[base + 0u] = draw.worldMatrixCamRel[base + 0u];
                    curAffine[base + 1u] = draw.worldMatrixCamRel[base + 1u];
                    curAffine[base + 2u] = draw.worldMatrixCamRel[base + 2u];
                    curAffine[base + 3u] = draw.worldMatrixCamRel[base + 3u] + cameraOrigin[r];
                }
                return curAffine;
            };

            for (std::size_t di = 0u; di < draws.size(); ++di)
            {
                const auto& draw = draws[di];
                if (!draw.useStaticArena)
                {
                    outEffectiveDynamic[di] = 1u;
                    continue;
                }
                // Leaves and netting drawn with blending cast shadows from this opacity on. They never count
                // as moving here, but a stored map can lack them like any other caster.
                const bool isBlendedCaster = draw.pipelineKind == 2u && draw.baseColor[3] >= 0.65f;
                if (draw.isTerrain || draw.isWater || draw.isWaterExclusion ||
                    draw.isParticle || draw.isHudAttachment || draw.riggedAvatarId != 0u ||
                    (draw.pipelineKind >= 2u && !isBlendedCaster))
                {
                    if (draw.isDynamicShadowCaster)
                    {
                        outEffectiveDynamic[di] = 1u;
                    }
                    continue;
                }

                StaticCasterTrackerKey key = trackerKey(draw, 0u);

                Slot* found = findSlot(key);
                while (found != nullptr && found->entry.lastSeenFrame == curFrame)
                {
                    ++key.dupOrdinal;
                    found = findSlot(key);
                }
                drawDupOrdinals[di] = key.dupOrdinal;

                // R106: Treat texture-animated foliage (kPbrAuthoredTextureAnimation = 8192u) and
                // in-place static-arena vertex revisions as dynamic shadow casters so animated trees
                // never freeze in the 16-frame static CSM shadow cache.
                bool movedNow = draw.isDynamicShadowCaster || ((draw.materialFlags & 8192u) != 0u);
                if (found != nullptr)
                {
                    auto& entry = found->entry;
                    const bool canUseHashCompare =
                        draw.staticWorldTransformHash != 0u && entry.lastTransformHash != 0u;
                    // A repack of the arena gives every slice a new revision without changing its shape.
                    if (!movedNow &&
                        arenaGeneration == entry.lastArenaGeneration &&
                        draw.dxrSliceRevision != 0u &&
                        entry.lastSliceRevision != 0u &&
                        draw.dxrSliceRevision != entry.lastSliceRevision)
                    {
                        movedNow = true;
                    }
                    if (!movedNow && entry.hasLastTransform)
                    {
                        if (canUseHashCompare)
                        {
                            movedNow = (draw.staticWorldTransformHash != entry.lastTransformHash);
                        }
                        else
                        {
                            const auto curAffine = buildCurAffine(draw);
                            for (std::size_t k = 0u; k < 12u; ++k)
                            {
                                if (std::fabs(curAffine[k] - entry.lastWorldAffine3x4[k]) > 5e-4f)
                                {
                                    movedNow = true;
                                    break;
                                }
                            }
                            entry.lastWorldAffine3x4 = curAffine;
                        }
                    }

                    if (movedNow)
                    {
                        entry.cooldownRemaining = kCooldownFrames;
                        entry.mapsWithout = kAllMaps;
                    }
                    else
                    {
                        if (entry.cooldownRemaining > 0u)
                        {
                            --entry.cooldownRemaining;
                        }
                        if (lastMapDrawnAt > entry.lastSeenFrame)
                        {
                            for (std::size_t ci = 0u; ci < mapDrawnAt.size(); ++ci)
                            {
                                if (mapDrawnAt[ci] > entry.lastSeenFrame)
                                {
                                    entry.mapsWithout |= static_cast<U8>(1u << ci);
                                }
                            }
                        }
                    }

                    entry.lastTransformHash = draw.staticWorldTransformHash;
                    entry.lastSliceRevision = draw.dxrSliceRevision;
                    entry.lastArenaGeneration = arenaGeneration;
                    if (!useFastHashPath || !canUseHashCompare)
                    {
                        entry.lastWorldAffine3x4 = buildCurAffine(draw);
                    }
                    entry.lastSeenFrame = curFrame;
                    entry.hasLastTransform = true;
                    outMapsWithout[di] = entry.mapsWithout;
                    outEffectiveDynamic[di] = (isBlendedCaster
                        ? draw.isDynamicShadowCaster
                        : (movedNow || entry.cooldownRemaining > 0u)) ? 1u : 0u;
                }
                else
                {
                    StaticCasterMotionEntry fresh{};
                    fresh.lastTransformHash = draw.staticWorldTransformHash;
                    fresh.lastSliceRevision = draw.dxrSliceRevision;
                    fresh.lastArenaGeneration = arenaGeneration;
                    fresh.lastWorldAffine3x4 = buildCurAffine(draw);
                    fresh.lastSeenFrame = curFrame;
                    fresh.cooldownRemaining = movedNow ? kCooldownFrames : 0u;
                    fresh.hasLastTransform = true;
                    insertEntry(key, fresh, curFrame);
                    outMapsWithout[di] = fresh.mapsWithout;
                    outEffectiveDynamic[di] = (isBlendedCaster ? draw.isDynamicShadowCaster : movedNow) ? 1u : 0u;
                }
            }

            if ((curFrame & 63u) == 0u && liveCount > 0u)
            {
                std::size_t targetCap = 512u;
                while (targetCap < liveCount * 2u)
                {
                    targetCap <<= 1u;
                }
                rehash(std::max<std::size_t>(targetCap, std::min<std::size_t>(slots.size(), 16384u)), curFrame, true);
            }
        }

        // Stored maps have been drawn anew this frame, one bit each in drawnMaps. isInThem(di) tells
        // whether draw di went into them. mapsWithout is what prepareFrame gave for the same draws.
        template <typename IsInThemFn>
        void noteStoredMapsDrawn(
            const std::vector<D3D12NativeMeshDrawItem>& draws,
            const std::vector<U8>& mapsWithout,
            U8 drawnMaps,
            IsInThemFn&& isInThem) noexcept
        {
            for (std::size_t ci = 0u; ci < mapDrawnAt.size(); ++ci)
            {
                if ((drawnMaps & (1u << ci)) != 0u)
                {
                    mapDrawnAt[ci] = frameCounter;
                }
            }
            const std::size_t drawCount = std::min({draws.size(), mapsWithout.size(), drawDupOrdinals.size()});
            for (std::size_t di = 0u; di < drawCount; ++di)
            {
                if (drawDupOrdinals[di] == kUntracked)
                {
                    continue;
                }
                const U8 nowWithout = static_cast<U8>(isInThem(di)
                    ? (mapsWithout[di] & ~drawnMaps)
                    : (mapsWithout[di] | drawnMaps));
                if (nowWithout == mapsWithout[di])
                {
                    continue;
                }
                if (Slot* const slot = findSlot(trackerKey(draws[di], drawDupOrdinals[di])))
                {
                    slot->entry.mapsWithout = nowWithout;
                }
            }
        }

    private:
        static constexpr U32 kUntracked = 0xFFFFFFFFu;

        struct Slot
        {
            StaticCasterTrackerKey key{};
            StaticCasterMotionEntry entry{};
            U8 state = 0u; // 0 = empty, 1 = occupied
        };

        static StaticCasterTrackerKey trackerKey(const D3D12NativeMeshDrawItem& draw, U32 dupOrdinal) noexcept
        {
            return {draw.drawId, draw.firstIndex, draw.indexCount, draw.baseVertex, dupOrdinal};
        }

        static std::size_t hashKey(const StaticCasterTrackerKey& k) noexcept
        {
            return StaticCasterTrackerKeyHash{}(k);
        }

        Slot* findSlot(const StaticCasterTrackerKey& key) noexcept
        {
            if (slots.empty()) return nullptr;
            const std::size_t mask = slots.size() - 1u;
            std::size_t idx = hashKey(key) & mask;
            for (;;)
            {
                Slot& s = slots[idx];
                if (s.state == 0u) return nullptr;
                if (s.key == key) return &s;
                idx = (idx + 1u) & mask;
            }
        }

        void insertEntry(
            const StaticCasterTrackerKey& key,
            const StaticCasterMotionEntry& entry,
            U64 curFrame)
        {
            if (slots.empty() || ((usedCount + 1u) * 10u >= slots.size() * 7u))
            {
                const std::size_t nextCap = slots.empty() ? 512u : (slots.size() << 1u);
                rehash(nextCap, curFrame, false);
            }
            const std::size_t mask = slots.size() - 1u;
            std::size_t idx = hashKey(key) & mask;
            for (;;)
            {
                Slot& s = slots[idx];
                if (s.state == 0u)
                {
                    s.key = key;
                    s.entry = entry;
                    s.state = 1u;
                    ++liveCount;
                    ++usedCount;
                    return;
                }
                if (s.key == key)
                {
                    s.entry = entry;
                    return;
                }
                idx = (idx + 1u) & mask;
            }
        }

        void rehash(std::size_t newCap, U64 curFrame, bool evictStale)
        {
            std::vector<Slot> nextSlots(newCap);
            const std::size_t mask = newCap - 1u;
            std::size_t nextLive = 0u;
            for (const Slot& old : slots)
            {
                if (old.state == 0u) continue;
                if (evictStale &&
                    curFrame > old.entry.lastSeenFrame &&
                    (curFrame - old.entry.lastSeenFrame) > kEvictUnseenFrames)
                {
                    continue;
                }
                std::size_t idx = hashKey(old.key) & mask;
                while (nextSlots[idx].state != 0u)
                {
                    idx = (idx + 1u) & mask;
                }
                nextSlots[idx] = old;
                ++nextLive;
            }
            slots.swap(nextSlots);
            liveCount = nextLive;
            usedCount = nextLive;
        }

        std::vector<Slot> slots;
        std::vector<U32> drawDupOrdinals; // per draw of the current frame
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> mapDrawnAt{}; // in frames of frameCounter
        std::size_t liveCount = 0u;
        std::size_t usedCount = 0u;
        U64 frameCounter = 0u;
    };
    extern StaticArenaCasterMotionTracker sStaticCasterMotionTracker;

    extern std::mutex sExternalDeferredReleaseMutex;
    extern std::atomic<bool> sNativeDeviceLiveForDeferredRelease;
    extern std::atomic<U64> sAsyncWorldTexGlobalEpoch;
    extern std::atomic<U64> sAsyncWorldTexTeleportCutoffFrame;
    extern std::atomic<U64> sTeleportWorldTexDrainCompletedCutoff;
    extern std::atomic<U64> sTeleportWorldTexDrainCompletedFrame;
    extern std::atomic<U64> sTeleportWorldTexDrainCompletedBytes;
    extern std::atomic<bool> sWorldTexHasAllocatableSlotAtomic;
    extern std::array<std::atomic<U64>, kDirectNativeWorldTexSlotCount> sWorldTexSlotGenerationAtomic;
    extern std::array<std::atomic<U64>, kWorldTexKeyEvictBuckets> sWorldTexKeyEvictEpoch;
    extern U64 sLastObservedWorldRegion;
    extern std::array<float, 3> sLastObservedWorldCameraOrigin;
    extern bool sHasObservedWorldCameraOrigin;
    extern bool sLastObservedWorldStarted;
    extern U64 sLastImpostorActiveFrameSerial;
    extern bool sDirectNativeCmdListOpen;
    extern std::array<U32, 3> sWorldTexUploadIdleFrames;
    extern std::array<U32, 3> sWorldDynVbIdleFrames;
    extern std::array<U32, 3> sWorldDynIbIdleFrames;

    inline std::size_t worldTexKeyEvictBucket(U64 key) noexcept
    {
        return static_cast<std::size_t>((key * 11400714819323198485ull) >> 49u) &
            (kWorldTexKeyEvictBuckets - 1u);
    }

    inline void markWorldTexSlotOccupiedLocked(FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        if (wi < kDirectNativeWorldTexSlotCount)
        {
            st.occupiedWorldTexSlotBits[wi >> 6u] |= (U64{1u} << (wi & 63u));
            recordWorldTexDirtyResidencySlot(wi);
            bumpWorldTexResidencyMutationEpoch();
        }
    }

    inline void clearWorldTexSlotOccupiedLocked(FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        if (wi < kDirectNativeWorldTexSlotCount)
        {
            st.occupiedWorldTexSlotBits[wi >> 6u] &= ~(U64{1u} << (wi & 63u));
            recordWorldTexDirtyResidencySlot(wi);
            bumpWorldTexResidencyMutationEpoch();
        }
    }

    inline void markWorldTexSlotDirtyLocked(FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        if (wi >= kDirectNativeWorldTexSlotCount) return;
        st.dirtyWorldTexSlotBits[wi >> 6u] |= (U64{1u} << (wi & 63u));
        st.directPresentWorldTexDirty[wi] = true;
    }

    inline void clearWorldTexSlotDirtyLocked(FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        if (wi >= kDirectNativeWorldTexSlotCount) return;
        st.directPresentWorldTexDirty[wi] = false;
        st.dirtyWorldTexSlotBits[wi >> 6u] &= ~(U64{1u} << (wi & 63u));
    }

    inline void clearWorldTexSlotDirtyAndStagingLocked(
        FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        clearWorldTexSlotDirtyLocked(st, wi);
        if (wi < kDirectNativeWorldTexSlotCount)
        {
            st.directPresentWorldTexCpuStaging[wi].clear();
            if (st.directPresentWorldTexCpuStaging[wi].capacity() > 65536u)
            {
                st.directPresentWorldTexCpuStaging[wi].shrink_to_fit();
            }
        }
    }

    inline bool hasAnyDirtyWorldTexSlotsLocked(const FiredodoD3D12NativeCutoverState& st) noexcept
    {
        for (const U64 word : st.dirtyWorldTexSlotBits)
        {
            if (word != 0u) return true;
        }
        return false;
    }

    inline void pushFreeWorldTexSlotLocked(FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        if (wi >= kDirectNativeWorldTexSlotCount) return;
        clearWorldTexSlotOccupiedLocked(st, wi);
        clearWorldTexSlotDirtyLocked(st, wi);
        if (wi < st.nextFreeWorldTexSlotHint)
        {
            st.freeWorldTexSlots.push_back(wi);
        }
        sWorldTexHasAllocatableSlotAtomic.store(true, std::memory_order_relaxed);
    }

    inline U32 popFreeWorldTexSlotLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        while (!st.freeWorldTexSlots.empty())
        {
            const U32 wi = st.freeWorldTexSlots.back();
            st.freeWorldTexSlots.pop_back();
            if (wi < kDirectNativeWorldTexSlotCount && st.directPresentWorldTexKey[wi] == 0u)
            {
                return wi;
            }
        }
        while (st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount &&
               st.directPresentWorldTexKey[st.nextFreeWorldTexSlotHint] != 0u)
        {
            ++st.nextFreeWorldTexSlotHint;
        }
        if (st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount)
        {
            return st.nextFreeWorldTexSlotHint++;
        }
        return kDirectNativeWorldTexSlotCount;
    }


    inline void bumpWorldTexSlotGenerationLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 wi,
        U64 evictedKey = 0u) noexcept
    {
        if (wi < kDirectNativeWorldTexSlotCount)
        {
            const U64 nextGen = ++st.directPresentWorldTexSlotGeneration[wi];
            sWorldTexSlotGenerationAtomic[wi].store(nextGen, std::memory_order_release);
            auto& fb = gpuMipFeedbackTable();
            fb.minMip[wi].store(0xFFu, std::memory_order_relaxed);
            fb.hasSemiAlpha[wi].store(0u, std::memory_order_relaxed);
        }
        if (evictedKey != 0u)
        {
            sWorldTexKeyEvictEpoch[worldTexKeyEvictBucket(evictedKey)].fetch_add(
                1u, std::memory_order_acq_rel);
        }
    }

    using WorldTraceClock = std::chrono::steady_clock;
    struct FastCachePreview
    {
        U64 key = 0u;
        std::chrono::steady_clock::time_point expires{};
        U32 width = 0u, height = 0u;
        U32 components = 3u;
        std::array<std::uint8_t, 64u * 64u * 4u> pixels{};
    };
    FastCachePreview& fastCachePreviewForKey(U64 key) noexcept;

    extern U32 sWorldBc5FullChannelsRequired;
    extern U32 sWorldBc5EarlyRawKeys;
    extern U64 sWorldBc5CanceledStagingBytes;
    extern U64 sPbrGeometricAlphaDraws;
    extern U64 sPbrAlphaSidednessDraws;
    extern U64 sPbrEmissiveRgbDraws;
    extern U64 sPbrCapturedIblEligibleDraws;
    extern U64 sPbrAuthoredMaskDraws;
    extern U64 sPbrRoleUvDraws;
    extern U64 sAlphaGroupOrderDraws;
    extern U64 sAlphaGroupOrderMovedDraws;
    extern U64 sPbrOpaqueMapOrderDraws;
    extern U64 sPbrOpaqueMapOrderMovedDraws;
    extern U64 sRiggedAlphaOrderedDraws;
    extern U64 sRiggedAlphaTwoPassDraws;
    extern U64 sRiggedAlphaWboitDraws;
    extern U64 sRiggedAlphaPpllDraws;
    extern U64 sRiggedPbrGeometricAlphaDraws;
    extern U64 sLegacyAlphaNearGeometryDraws;

    struct PendingDebugTextAtlas
    {
        U32 viewerFrame;
        firedodo_d3d12_debug_text::AtlasPages pages;
    };

    struct DebugTextAtlasFrame
    {
        firedodo_d3d12_debug_text::AtlasUploads uploads;
        firedodo_d3d12_debug_text::AtlasSampleFrame sample;
    };

    extern std::optional<PendingDebugTextAtlas> sPendingDebugTextAtlas;
    extern std::array<DebugTextAtlasFrame, 3> sDebugTextAtlasFrames;
    extern firedodo_d3d12_debug_text::AtlasSamplePipeline sDebugTextAtlasSamplePipeline;
    extern firedodo_d3d12_brdf_lut::Lut sPbrBrdfLut;

    inline firedodo_d3d12_vram_governor::EvictionRescueTracker sWorldTexEvictionRescueTracker{};
    inline firedodo_d3d12_vram_governor::EvictionProbationTracker sWorldTexEvictionProbationTracker{};
    using firedodo_d3d12_vram_governor::sUnifiedVramGovernorAtomics;
    bool isWorldTextureBudgetCapForTestActive() noexcept;

    class WorldBudgetEvictionHistory
    {
    public:
        static constexpr U64 kWindowFrames = 600u;
        U64 reuploads = 0u;
        U64 payloadBytes = 0u;
        U64 historyOverwrites = 0u;
        U64 sweepPeak = 0u;

        void evicted(U64 key, U64 frame) noexcept
        {
            if (key == 0u) return;
            auto& bucket = bucketFor(key);
            auto* victim = &bucket.front();
            for (auto& entry : bucket)
            {
                if (entry.key == key)
                {
                    entry.frame = frame;
                    return;
                }
                if (!fresh(entry, frame) || (fresh(*victim, frame) && entry.frame < victim->frame))
                {
                    victim = &entry;
                }
            }
            if (fresh(*victim, frame)) ++historyOverwrites;
            *victim = {key, frame};
        }

        void uploaded(U64 key, U64 frame, U64 packedBytes) noexcept
        {
            if (key == 0u) return;
            for (auto& entry : bucketFor(key))
            {
                if (entry.key != key) continue;
                if (fresh(entry, frame))
                {
                    ++reuploads;
                    payloadBytes += packedBytes;
                    sWorldTexEvictionRescueTracker.noteReuploadAfterEviction(key, frame);
                }
                entry = {};
                return;
            }
        }

        void clearPending() noexcept { mBuckets.fill({}); }

    private:
        struct Entry { U64 key = 0u; U64 frame = 0u; };
        using Bucket = std::array<Entry, 4>;
        std::array<Bucket, 4096> mBuckets{};

        static bool fresh(const Entry& entry, U64 frame) noexcept
        {
            return entry.key != 0u && frame >= entry.frame && frame - entry.frame <= kWindowFrames;
        }

        Bucket& bucketFor(U64 key) noexcept
        {
            return mBuckets[(key ^ (key >> 32u)) & (mBuckets.size() - 1u)];
        }
    };
    extern WorldBudgetEvictionHistory sWorldBudgetEvictionHistory;
    extern U32 sWorldBudgetSweepNextSlot;
    extern U64 sWorldBudgetSweepLastSerial;
    extern U64 sWorldBudgetSweepPeakRetiredBytes;

    extern U64 sWorldLowerExtentResultsSkippedTotal;
    extern U64 sWorldTextureStaleOwnerResultsSkippedTotal;
    struct WorldTextureMipRestoreDemand
    {
        U64 key = 0u;
        WorldTextureSlotOwner owner;
        U32 width = 0u;
        U32 height = 0u;
        U32 sourceExtent = 0u;
        U64 allocationBytes = 0u;
        WorldTraceClock::time_point nextAttempt{};
        WorldTraceClock::time_point offerDeadline{};
        WorldTraceClock::time_point expires{};
        bool requiresDraw = false;
        bool fetching = false;
        bool encoding = false;
        bool abandoned = false;
        bool forbidden = false;
    };
    extern std::array<WorldTextureMipRestoreDemand, kWorldTextureMipCohortLimit> sWorldTextureMipRestores;
    extern WorldTextureMipRestoreDemand* sActiveWorldTextureMipRestore;
    extern U64 sWorldTextureMipRestoreSerial;
    extern std::atomic<U64> sWorldTextureMipRestoreKey;
    struct WorldTextureMipCohortCandidate
    {
        U64 key = 0u;
        WorldTextureSlotOwner owner;
        U64 uploadFrame = 0u;
        WorldTraceClock::time_point deadline{};
        bool sourceConfirmed = false;
    };
    extern std::atomic<U64> sWorldTextureMipCohortCandidateKey;
    extern WorldTextureMipCohortCandidate sWorldTextureMipCohortCandidate;
    extern std::array<U64, kDirectNativeWorldTexSlotCount> sWorldTextureMipCohortUploadFrame;
    struct WorldTextureMipNominationCooldown
    {
        U64 key = 0u;
        WorldTraceClock::time_point retryAt{};
    };
    extern std::array<WorldTextureMipNominationCooldown, kWorldTextureMipCohortLimit * 2u> sWorldTextureMipCohortCooldowns;
    extern std::size_t sWorldTextureMipCohortCooldownCursor;
    extern U64 sWorldTextureMipCohortLastNominationBytes;
    extern U32 sWorldTextureMipCohortNominated;
    extern U32 sWorldTextureMipCohortSourceConfirmed;
    extern U32 sWorldTextureMipCohortTrimmed;
    extern U32 sWorldTextureMipCohortRestored;
    extern std::array<U64, kWorldTextureMipCohortLimit> sWorldTextureMipCohortTrimmedKeys;
    extern U64 sWorldTextureMipCohortFence;

    struct WorldTexEvictionRank
    {
        U8 tier = 0xFFu; // 0 = never-drawn (>120f), 1 = unreferenced (>180f), 2 = cold drawn (>600f), 3 = emergency (>8f)
        U64 primaryFrame = UINT64_MAX;
        U64 lruTick = UINT64_MAX;

        bool eligible(bool allowEmergencyTier = false) const noexcept
        {
            return allowEmergencyTier ? (tier <= 3u) : (tier <= 2u);
        }

        bool operator<(const WorldTexEvictionRank& o) const noexcept
        {
            if (tier != o.tier) return tier < o.tier;
            if (primaryFrame != o.primaryFrame) return primaryFrame < o.primaryFrame;
            return lruTick < o.lruTick;
        }
    };

    // Round 39: in the R38 club the video memory was over its DXGI budget at 19 of 22 samples,
    // although the world texture target already left 1 GB for everything else. About 3.7 GB of
    // world textures that the frame did not draw could not be evicted because of their draw age
    // (drawn within 180 frames), so the budget sweep stopped short of the target. While the DXGI
    // headroom is below kVramPressureTierHeadroomBytes the sweep may also evict emergency-tier
    // textures that no frame drew or used for kVramPressureTierMinAgeFrames frames. The packet's
    // expected textures and visible alpha/mask textures stay protected (the rank never gives
    // them a tier), and the ordinary tiers are evicted first.
    inline constexpr U64 kVramPressureTierHeadroomBytes = 512ull * 1024ull * 1024ull;
    inline constexpr U64 kVramPressureTierMinAgeFrames = 120u;

    inline bool worldTexVramPressureTierActive(U64 dxgiBudget, U64 dxgiUsage) noexcept
    {
        if (dxgiBudget == 0u) return false;
        // Round 113 (Punkt 4): aligned with the 1.0 GiB safety margin & Governor Severe (768 MiB)
        // now that chunked static/rigged compaction uses <= 32 MiB scratch.
        constexpr U64 kLargeGpuThresholdBytes = 11ull * 1024ull * 1024ull * 1024ull;
        constexpr U64 kLargeGpuHeadroomFloorBytes = 768ull * 1024ull * 1024ull;
        const U64 headroomFloor = (dxgiBudget >= kLargeGpuThresholdBytes)
            ? kLargeGpuHeadroomFloorBytes
            : kVramPressureTierHeadroomBytes;
        return dxgiUsage + headroomFloor > dxgiBudget;
    }

    // What counts against the world texture budget. Holes in the memory blocks are closed by moving textures together:
    // throwing textures out only makes more of them. They count when the card itself runs short.
    inline U64 worldTexBytesAgainstBudget(U64 residentBytes, U64 blockBytes, U64 dxgiBudget, U64 dxgiUsage) noexcept
    {
        return worldTexVramPressureTierActive(dxgiBudget, dxgiUsage) ? std::max(residentBytes, blockBytes) : residentBytes;
    }

    inline bool worldTexVramPressureTierAccepts(const WorldTexEvictionRank& rank, U64 curViewerFrame) noexcept
    {
        return rank.tier == 3u && rank.primaryFrame != UINT64_MAX &&
               curViewerFrame > rank.primaryFrame + kVramPressureTierMinAgeFrames;
    }

    // Round 39: budget-sweep evictions taken from the pressure tier ([D3D12MemoryTelemetry]).
    inline std::atomic<U64> sWorldTexVramPressureEvictionsTotal{0u};

    // Round 40 + Round 113 + Round 125 (Granskning 3.3): VRAM-pressure world texture cap and
    // mip-trim thresholds aligned with Unified VRAM Governor Elevated (896 MiB) and Severe (768 MiB),
    // leaving a 256 MiB buffer below the 1152 MiB steady-state large-GPU texture safety margin.
    inline constexpr U64 kWorldTexPressureTrimHeadroomBytes = 896ull * 1024ull * 1024ull;
    inline constexpr U64 kWorldTexPressureSevereHeadroomBytes = 512ull * 1024ull * 1024ull;
    inline constexpr U64 kWorldTexPressureSliceModerateHeadroomBytes = 896ull * 1024ull * 1024ull;
    inline constexpr U64 kWorldTexPressureSliceSevereHeadroomBytes = 768ull * 1024ull * 1024ull;
    inline constexpr U64 kWorldTexBudgetSlabRoundingBytes = 128ull * 1024ull * 1024ull;
    inline constexpr U64 kWorldTexBudgetSevereOvershootBytes = 384ull * 1024ull * 1024ull;
    inline constexpr U64 kWorldTexPressureOverBudgetHeadroomGateBytes = 1280ull * 1024ull * 1024ull;
    inline constexpr U32 kWorldTexPressureMinTrimExtent = 1024u;
    inline constexpr U64 kWorldTexPressureTrimMinUploadAgeFrames = 180u;
    inline constexpr U64 kWorldTexPressureTrimColdDrawAgeFrames = 120u;
    inline constexpr U64 kWorldTexPressureTrimSevereDrawnUploadAgeFrames = 300u;

    inline std::atomic<U32> sWorldTexPressureMaxDimAtomic{kDirectNativeWorldTexDim};
    inline std::atomic<U64> sTrackedUploadRingBytesAtomic{0u};
    inline std::atomic<U64> sWorldTexPressureMipTrimsTotal{0u};
    inline std::atomic<U64> sWorldTexPressureMipSavedBytesTotal{0u};
    // R115 (Punkt 5): Demand-driven bidirectional world texture mip shrink telemetry & toggle.
    inline std::atomic<U64> sWorldTexDemandMipShrinksTotal{0u};
    inline std::atomic<U64> sWorldTexDemandMipSavedBytesTotal{0u};
    inline std::atomic<std::int64_t> sWorldTexDemandMipNetSavedBytes{0};
    inline std::atomic<U64> sWorldTexDemandMipShrinksImpOnly{0u};
    inline std::atomic<U64> sWorldTexDemandMipShrinksOver2Mip{0u};
    inline std::atomic<U64> sWorldTexDemandMipShrinksUnseen{0u};
    inline std::atomic<U64> sWorldTexDemandMipShrinksOver1MipSoft{0u};
    inline std::atomic<U64> sWorldTexDemandMipReupgradesTotal{0u};
    inline std::atomic<U64> sWorldTexDemandMipReupgradesImpOnly{0u};
    inline std::atomic<U64> sWorldTexDemandMipReupgradesOver2Mip{0u};
    inline std::atomic<U64> sWorldTexDemandMipReupgradesUnseen{0u};
    inline std::atomic<U64> sWorldTexDemandMipReupgradesOver1MipSoft{0u};
    inline std::atomic<U64> sWorldTexDemandMipTrimFailsTotal{0u};

    inline bool worldTexDemandMipShrinkEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool enabled = true;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_DEMAND_MIP_SHRINK") == 0 && raw != nullptr)
            {
                enabled = !(raw[0] == '0' && raw[1] == '\0');
                std::free(raw);
            }
            return enabled;
#else
            const char* raw = std::getenv("FIREDODO_D3D12_DEMAND_MIP_SHRINK");
            return !(raw && raw[0] == '0' && raw[1] == '\0');
#endif
        }();
        return sEnabled;
    }

    inline bool worldTexPressureMipTrimEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool enabled = true;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_PRESSURE_MIP_TRIM") == 0 && raw != nullptr)
            {
                enabled = !(raw[0] == '0' && raw[1] == '\0');
                std::free(raw);
            }
            return enabled;
#else
            const char* raw = std::getenv("FIREDODO_D3D12_PRESSURE_MIP_TRIM");
            return !(raw && raw[0] == '0' && raw[1] == '\0');
#endif
        }();
        return sEnabled;
    }

    // Round 41: test-only opt-in hook to exercise live GPU Pressure Mip-Trim in low-VRAM fixtures.
    inline bool worldTexPressureMipTrimForceTestEnabled() noexcept
    {
        static const bool sForced = []() noexcept {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool forced = false;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_TEST_FORCE_PRESSURE_TRIM") == 0 && raw != nullptr)
            {
                forced = (raw[0] == '1' && raw[1] == '\0');
                std::free(raw);
            }
            return forced;
#else
            const char* raw = std::getenv("FIREDODO_D3D12_TEST_FORCE_PRESSURE_TRIM");
            return (raw && raw[0] == '1' && raw[1] == '\0');
#endif
        }();
        return sForced;
    }

    inline U32 worldTexPressureMaxDim(
        U64 dxgiBudget,
        U64 dxgiUsage,
        U64 effectiveWorldBytes,
        U64 worldBudgetBytes) noexcept
    {
        if (dxgiBudget == 0u) return kDirectNativeWorldTexDim;
        const U64 headroom = (dxgiBudget > dxgiUsage) ? (dxgiBudget - dxgiUsage) : 0u;
        const bool overWorldBudget =
            (worldBudgetBytes > 0u && effectiveWorldBytes > worldBudgetBytes + kWorldTexBudgetSlabRoundingBytes);
        const bool severeOverWorldBudget =
            (worldBudgetBytes > 0u && effectiveWorldBytes > worldBudgetBytes + kWorldTexBudgetSevereOvershootBytes);
        if (headroom < kWorldTexPressureSliceSevereHeadroomBytes ||
            (severeOverWorldBudget && headroom < kWorldTexPressureTrimHeadroomBytes))
        {
            return 512u;
        }
        if (headroom < kWorldTexPressureSliceModerateHeadroomBytes ||
            (overWorldBudget && headroom < kWorldTexPressureOverBudgetHeadroomGateBytes))
        {
            return 1024u;
        }
        return kDirectNativeWorldTexDim;
    }

    inline bool worldTexPressureMipTrimActive(
        U64 dxgiBudget,
        U64 dxgiUsage,
        U64 effectiveWorldBytes,
        U64 worldBudgetBytes) noexcept
    {
        if (!worldTexPressureMipTrimEnabled()) return false;
        if (worldTexPressureMipTrimForceTestEnabled()) return true;
        if (dxgiBudget == 0u) return false;
        const U64 headroom = (dxgiBudget > dxgiUsage) ? (dxgiBudget - dxgiUsage) : 0u;
        const bool overWorldBudget =
            (worldBudgetBytes > 0u && effectiveWorldBytes > worldBudgetBytes + kWorldTexBudgetSlabRoundingBytes);
        return (headroom < kWorldTexPressureTrimHeadroomBytes) ||
               (overWorldBudget && headroom < kWorldTexPressureOverBudgetHeadroomGateBytes);
    }

    inline bool worldTexPressureMipTrimEligible(
        U32 submittedExtent,
        U64 curViewerFrame,
        U64 lastSubmittedFrameStamp,
        U64 lastUploadedFrame,
        bool severePressure) noexcept
    {
        if (submittedExtent < kWorldTexPressureMinTrimExtent) return false;
        if (lastUploadedFrame != 0u && curViewerFrame <= lastUploadedFrame + kWorldTexPressureTrimMinUploadAgeFrames)
        {
            return false;
        }
        const bool coldDraw =
            (lastSubmittedFrameStamp == 0u) ||
            (curViewerFrame > (lastSubmittedFrameStamp - 1u) + kWorldTexPressureTrimColdDrawAgeFrames);
        if (coldDraw) return true;
        if (!severePressure) return false;
        return (submittedExtent >= 2048u) ||
               (lastUploadedFrame == 0u) ||
               (curViewerFrame > lastUploadedFrame + kWorldTexPressureTrimSevereDrawnUploadAgeFrames);
    }

    struct TaggedWorldTexAssetMeta
    {
        std::array<U8, 16> assetUuid{};
        U16 fullWidth = 0u;
        U16 fullHeight = 0u;
        bool isImmutable = false;
        bool isCoarsePreview = false;
    };

    struct D3D12WorldTextureUseSample
    {
        enum Role : U8 { Normal = 1u, Other = 2u };
        std::array<U8, kDirectNativeWorldTexSlotCount> roles{};

        void note(U32 srvSlot, Role role) noexcept
        {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi < roles.size()) roles[wi] |= role;
        }
    };

    extern bool sWorldTextureMipTrialSubmitted;
    extern U64 sWorldTextureMipTrialLastAttempt;
    std::uint64_t exchangeWorldTextureBudgetCapForTest(std::uint64_t bytes) noexcept;

    struct D3D12WorldTextureDrawAgeCounts
    {
        static constexpr U32 windowViewerFrames = 300u;
        enum Group { Recent, PacketExpected, Other, GroupCount };
        std::array<U32, GroupCount> slots{};
        std::array<U64, GroupCount> bytes{};
        U32 neverSubmitted = 0u;

        Group note(U32 viewerFrame, U64 lastSubmitted, bool packetExpected, U64 slotBytes) noexcept
        {
            const bool recent = lastSubmitted != 0u &&
                viewerFrame - static_cast<U32>(lastSubmitted - 1u) <= windowViewerFrames;
            const Group group = recent ? Recent : (packetExpected ? PacketExpected : Other);
            ++slots[group];
            bytes[group] += slotBytes;
            neverSubmitted += (lastSubmitted == 0u);
            return group;
        }
    };

    inline U32 shadowCascadeDsvSlotIndex(U32 cascadeIndex) noexcept
    {
        return (cascadeIndex == 0u) ? 1u : (2u + std::min<U32>(cascadeIndex, kDirectNativeCsmCascadeCount - 1u));
    }

    // Helpers defined in firedodo_d3d12_cutover_core.cpp (non-inline, cross-TU)
    bool isPinnedWorldTexKey(U64 texKey) noexcept;
    void recordWorldTexDirtyResidencySlot(U32 wi) noexcept;
    void invalidateAllWorldTexResidencySnap() noexcept;
    void drainWorldTexDirtyResidencySlots(
        std::array<U32, kMaxWorldTexDirtyResidencySlots>& outSlots,
        U32& outCount,
        bool& outOverflow) noexcept;
    void bumpWorldTexResidencyMutationEpoch() noexcept;
    bool recordCacheOptEnabled() noexcept;
    void syncWorldTexGpuBc5BitLocked(U32 wi, bool isBc5) noexcept;
    std::recursive_mutex& renderFrameMutex() noexcept;
    void resetAllImpostorSlotEpochs() noexcept;
    void markAllMasterSrvSlotsFullSyncLocked() noexcept;
    void markMasterSrvDescriptorDirtyLocked(U32 descIdx) noexcept;
    U32 syncMasterSrvHeapToFrameSlotLocked(
        ID3D12Device* dev,
        ID3D12DescriptorHeap* masterHeap,
        ID3D12DescriptorHeap* shaderHeap,
        U32 descriptorSize,
        U32 slot) noexcept;
    void drainExternalDeferredReleasesLocked(FiredodoD3D12NativeCutoverState& st) noexcept;
    bool legacyAlphaNearGeometryEnabled() noexcept;
    bool riggedAlphaOrderedTrialEnabled() noexcept;
    bool riggedAlphaWboitEnabled() noexcept;
    bool exactRiggedOitEnabled() noexcept;
    const FiredodoRenderSettingsSnapshot& activeRenderSettings(
        FiredodoRenderSettingsSnapshot& fallbackStorage) noexcept;
    U32 activeViewerFrameCount32() noexcept;
    U64 activeViewerFrameCount64() noexcept;
    bool worldBc5TrialRawOnly() noexcept;
    U32 worldBc5TrialSceneLimit() noexcept;
    void clearWorldTexRoles() noexcept;
    bool worldTexRequiresLegacyEmissiveRgb(U64 key) noexcept;
    bool worldTexWantsBc7MaterialQuality(U64 key) noexcept;
    void noteWorldTexBc7MaterialQuality(U64 key) noexcept;
    bool worldTexIsLinearData(U64 key) noexcept;
    void noteWorldTexLinearData(U64 key) noexcept;
    WorldTexRole worldTexRoleOf(U64 key) noexcept;
    U32 worldTexRoleSlotOf(U64 key) noexcept;
    U32 worldTexTrackedRoleCount() noexcept;
    bool worldBc5TrialWantsNormal(U64 key) noexcept;
    U32 enrollWorldTexRole(U64 key, bool normalOnly, U32 limit = 0xFFFFFFFFu, bool* outInserted = nullptr) noexcept;
    bool markWorldTexFullChannelsRole(U64 key) noexcept;
    void requireWorldBc5TrialColorLocked(FiredodoD3D12NativeCutoverState& st, U64 key) noexcept;
    void traceWorldTextureGpu(U64 key, const char* stage, S32 extent, S32 detail,
        bool retainValueChanges = false) noexcept;
    void clearNativeCpuPeakWindowLocked() noexcept;
    bool alphaGroupOrderTrialEnabled() noexcept;
    bool pbrOpaqueMapOrderEnabled() noexcept;
    bool pbrBrdfLutTrialEnabled() noexcept;
    bool pbrCapturedIblTrialEnabled() noexcept;
    bool pbrAuthoredMaskTrialEnabled() noexcept;
    bool pbrRoleUvTrialEnabled() noexcept;
    bool hdrWorldColorEnabled() noexcept;
    bool pbrEmissiveRgbTrialEnabled() noexcept;
    bool nativeMainReverseZTrialEnabled() noexcept;
    bool worldBudgetSweepPaced() noexcept;
    bool isNativeCutoverStateDestroyed() noexcept;
    FiredodoD3D12NativeCutoverState& nativeCutoverState() noexcept;
    void clearWorldTextureMipCohortCandidateLocked() noexcept;
    void releaseActiveWorldTextureMipRestoreLocked() noexcept;
    bool enqueueAsyncWorldTexEncode(
        U64 textureKey,
        U32 width,
        U32 height,
        const std::uint8_t* rawPixels,
        U32 srcComponents,
        bool isAlphaOnlyFormat,
        U64 frameStamp,
        const WorldTextureSlotOwner& owner,
        bool forceCpuOnly = false,
        LLImageRaw* decoded = nullptr) noexcept;

    // Exports from firedodo_d3d12_core_world_tex_commit.cpp
    void clearWorldTextureMipRestoreLocked() noexcept;
    bool worldTextureMipRestoreOwnsSlotLocked(const FiredodoD3D12NativeCutoverState& st,
        const WorldTextureMipRestoreDemand& demand) noexcept;
    void removeWorldTextureMipRestoreLocked(U32 slot) noexcept;
    void activateWorldTextureMipRestoreLocked(WorldTextureMipRestoreDemand& demand,
        WorldTraceClock::time_point offerDeadline = {}) noexcept;
    WorldTextureMipRestoreDemand* activeWorldTextureMipRestoreLocked(U64 key) noexcept;
    S32 findWorldTextureMipSourceDiscard(U32 fullWidth, U32 fullHeight, S32 maxDiscard,
        U32 targetWidth, U32 targetHeight, U32 sourceExtent, bool exact) noexcept;
    bool beginWorldTextureMipRestoreEncodeLocked(FiredodoD3D12NativeCutoverState& st,
        U64 key, U32 width, U32 height, WorldTextureSlotOwner& owner) noexcept;
    void endWorldTextureMipRestoreEncodeLocked(const WorldTextureSlotOwner& owner) noexcept;
    bool skipStaleWorldTextureOwnerLocked(
        const FiredodoD3D12NativeCutoverState& st, U64 textureKey, const WorldTextureSlotOwner& owner) noexcept;
    bool skipLowerExtentWorldTextureResultLocked(
        FiredodoD3D12NativeCutoverState& st,
        const EncodedWorldTexturePayload& payload,
        U32* outSrvSlot = nullptr) noexcept;
    bool requireWorldTextureFullChannelsLocked(
        FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept;
    WorldTexEvictionRank classifyWorldTexSlotEvictionRank(
        const FiredodoD3D12NativeCutoverState& st,
        U32 wi,
        U64 curViewerFrame,
        const D3D12SceneTextureKeyPacket* optPacket,
        bool allowEmergencyTier = false) noexcept;
    bool isWorldTexSlotEvictableByTrueDrawAge(
        const FiredodoD3D12NativeCutoverState& st,
        U32 wi,
        U64 curViewerFrame,
        const D3D12SceneTextureKeyPacket* optPacket) noexcept;
    U32 selectEvictableWorldTexSlotClockLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 curViewerFrame,
        const D3D12SceneTextureKeyPacket* optPacket,
        bool allowEmergencyTier,
        const bool* optExcludeMask = nullptr) noexcept;
    void recordDiskBcnWarmCommitInfo(
        const U8 assetUuidBytes[16],
        U32 fullW,
        U32 fullH,
        U32 loadedW,
        U32 loadedH,
        U32 dxgiFmt,
        bool hasAlphaMaskPixels,
        bool hasSemiAlpha) noexcept;
    bool queryDiskBcnWarmCommitInfoInternal(
        const U8 assetUuidBytes[16],
        U32* outFullW,
        U32* outFullH,
        U32* outLoadedW,
        U32* outLoadedH,
        std::uint8_t* outComponents,
        bool* outIsAlphaMask) noexcept;
    bool queryWorldTexStagedMirror(U64 textureKey, WorldTexStagedMirrorInfo& outInfo) noexcept;
    void updateWorldTexStagedMirrorOnCommit(
        U64 evictedKey,
        U64 newKey,
        U32 targetW,
        U32 targetH,
        U32 srcExtent,
        DXGI_FORMAT fmt,
        bool preserveWarmFlag = true,
        bool isAlphaMask = false,
        bool hasSemiAlpha = false) noexcept;
    void eraseWorldTexStagedMirrorKey(U64 evictedKey) noexcept;
    void clearWorldTexStagedMirrorAndPendingQueue() noexcept;
    void refreshDirtyWorldTexBacklogAtomicsLocked(const FiredodoD3D12NativeCutoverState& st) noexcept;
    bool enqueuePendingWorldTexStaging(PendingWorldTexStagingItem&& item) noexcept;
    bool commitDirectNativeWorldTextureLocked(
        FiredodoD3D12NativeCutoverState& st,
        EncodedWorldTexturePayload& payload,
        U32& outSrvSlot,
        bool previewOnly = false) noexcept;
    void storeWorldTexAssetMeta(
        U64 textureKey,
        const U8 assetUuidBytes[16],
        U16 fullWidth,
        U16 fullHeight,
        bool isImmutableGridAsset) noexcept;
    bool lookupWorldTexAssetMeta(U64 textureKey, TaggedWorldTexAssetMeta& outMeta) noexcept;
    bool isWorldTexTaggedCoarsePreview(U64 textureKey, U32 width, U32 height) noexcept;
    bool queryDiskBcnWarmCommitInfoWithResidencyInternal(
        const U8 assetUuidBytes[16],
        U64 textureKey,
        U32* outFullW,
        U32* outFullH,
        U32* outLoadedW,
        U32* outLoadedH,
        std::uint8_t* outComponents = nullptr,
        bool* outIsAlphaMask = nullptr) noexcept;
    void drainPendingWorldTexStagingLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 maxItems = UINT32_MAX,
        U64 maxBytes = UINT64_MAX,
        double maxWallMs = 0.0,
        bool callerHoldsRegistryLock = true) noexcept;
    bool worldMediaOwnsSlot(const FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept;
    void clearWorldMediaLocked(FiredodoD3D12NativeCutoverState& st) noexcept;
    bool stageWorldMediaFrame(U64 owner, U32 epoch, U32 revision, U32 width, U32 height,
        std::span<const U8> bgra, U32& srvSlot, U64& bindingKey) noexcept;
    void publishWorldMediaSubmissionLocked(FiredodoD3D12NativeCutoverState& st,
        bool uploaded, U32 drawnRevision, U64 fence) noexcept;
    bool stageDirectNativeWorldTextureLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 textureKey,
        U32 srcWidth,
        U32 srcHeight,
        const std::uint8_t* srcRgbaPixels,
        U32& outSrvSlot,
        bool flipY,
        U32 srcComponents,
        bool isAlphaOnlyFormat) noexcept;

    // Exports from firedodo_d3d12_core_lifecycle.cpp
    bool drainDirectNativeQueueLocked(FiredodoD3D12NativeCutoverState& st, const char* phase, bool allowRemovedDevice = false) noexcept;
    bool resetDirectNativeCommandListLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept;
    void retireDirectNativeDeferredResourcesLocked(
        FiredodoD3D12NativeCutoverState& st, U64 completedFenceVal) noexcept;
    bool releaseDirectNativePresentTargetLocked(FiredodoD3D12NativeCutoverState& st) noexcept;

    // Round 39: a retired buffer of at least this size is released on the buffer factory's worker
    // (an arena buffer becomes a spare first, when the factory takes it).
    inline constexpr U64 kDeferredReleaseWorkerMinBytes = 16ull * 1024ull * 1024ull;
    // Round 39: the deferred releases of the calling thread ([D3D12RecordSlowPhases] relMs=...).
    // In the R38 club the render thread stalled where retireDirectNativeDeferredResourcesLocked
    // runs, before the frame's timed phases begin.
    struct DeferredReleaseTiming
    {
        double ms = 0.0;    // the retire loops
        double maxMs = 0.0; // the slowest Release() on this thread
        U64 maxBytes = 0u;  // its estimated size
        U32 released = 0u;  // released on this thread
        U32 toWorker = 0u;  // handed to the buffer factory's worker
        U32 toSpares = 0u;  // kept as buffer factory spares
    };
    // The calling thread's totals since the last call; the call resets them.
    DeferredReleaseTiming takeDeferredReleaseTiming() noexcept;

    // Exports from firedodo_d3d12_core_memory_and_mip.cpp
    bool isSystemRamUnderSeverePressure60FrameCached() noexcept;
    U64 directNativeWorldTexBudgetBytes(
        U64 dxgiBudget,
        U64 dxgiUsage = 0u,
        U64 worldResidentBytes = 0u,
        U64 explicitWorldBackedDxgiBytes = 0u,
        bool ignoreRamPressureForDiag = false) noexcept;
    U64 directNativeEffectiveWorldTexBudgetBytes(
        U64 dxgiBudget,
        U64 dxgiUsage = 0u,
        U64 worldResidentBytes = 0u) noexcept;
    bool worldTextureDrawAgeEnabled() noexcept;
    bool worldTextureMipTrialEnabled() noexcept;
    bool worldTextureMipCohortEnabled() noexcept;
    bool worldTextureMipCohortFenceReady(const FiredodoD3D12NativeCutoverState& st) noexcept;
    void recordWorldTextureDrawAge(
        FiredodoD3D12NativeCutoverState& st,
        const D3D12WorldTextureUseSample& sample,
        U32 viewerFrame) noexcept;
    void serviceWorldTextureMipRestoresLocked(FiredodoD3D12NativeCutoverState& st,
        const D3D12WorldTextureUseSample* submitted) noexcept;
    bool shouldMeasureWorldTextureMipCensus(const FiredodoD3D12NativeCutoverState& st,
        U64 budgetBytes, U32 viewerFrame) noexcept;
    void updateAndLogD3D12MemoryAccountingLocked(
        FiredodoD3D12NativeCutoverState& st,
        const D3D12WorldTextureUseSample* submittedWorldTextures,
        const D3D12SceneTextureKeyPacket& activeTextureKeyPacket,
        const char* reason) noexcept;
    bool worldTextureMipSourceCapturedByProbe(const FiredodoD3D12NativeCutoverState& st,
        ID3D12Resource* source) noexcept;
    bool worldTextureMipCohortCandidateIsCurrentLocked(const FiredodoD3D12NativeCutoverState& st,
        const WorldTextureMipCohortCandidate& candidate) noexcept;
    bool makeWorldTextureMipTrimDescLocked(const FiredodoD3D12NativeCutoverState& st, U32 wi,
        bool cohort, D3D12_RESOURCE_DESC& tail) noexcept;
    U64 worldTextureMipTrimAllocationSaving(U64 oldAllocation, U64 newAllocation, bool cohort) noexcept;
    U64 nextWorldTextureMipCohortKeyLocked(const FiredodoD3D12NativeCutoverState& st,
        const D3D12SceneTextureKeyPacket& packet, const D3D12WorldTextureUseSample& submitted, U32 frame) noexcept;
    void recordWorldTextureMipTail(ID3D12GraphicsCommandList* cmdList,
        ID3D12Resource* source, ID3D12Resource* destination, U32 mipCount) noexcept;
    bool worldTextureMipTrialHasHeadroom(ID3D12Device* device, U64 allocationBytes);

    struct WorldTextureMipReplacement
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> replacement;
        U32 wi = 0u;
        U32 oldExtent = 0u;
        U32 newExtent = 0u;
        U32 mipCount = 0u;
        U32 logicalBytes = 0u;
        U64 allocationBytes = 0u;
        WorldTextureMipRestoreDemand* trimDemand = nullptr;

        bool allocateLocked(FiredodoD3D12NativeCutoverState& st,
            const D3D12_RESOURCE_DESC& desc, U32 retirements) noexcept
        {
            try { st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + retirements); }
            catch (...) { return false; }
            ID3D12Resource* rawPending = nullptr;
            U64 allocatedBytes = 0u;
            if (!textureSlabAllocator().allocateTexture2D(
                    st.directPresentDevice,
                    desc,
                    D3D12_RESOURCE_STATE_COPY_DEST,
                    rawPending,
                    allocatedBytes) ||
                !rawPending)
            {
                return false;
            }
            replacement.Attach(rawPending);
            if (allocatedBytes != 0u && allocatedBytes != UINT64_MAX)
            {
                allocationBytes = allocatedBytes;
            }
            return true;
        }

        bool prepareTrimLocked(FiredodoD3D12NativeCutoverState& st, U64 key, bool cohort = false) noexcept
        {
            if (cohort && sWorldTextureMipCohortTrimmed >= kWorldTextureMipCohortLimit) return false;
            const auto it = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(key));
            if (it == st.directPresentWorldTexKeyToSlotIdx.end()) return false;
            wi = it->second;
            if (wi >= kDirectNativeWorldTexSlotCount || st.directPresentWorldTexKey[wi] != key ||
                st.directPresentWorldTexDirty[wi] || st.directPresentWorldTexSrcExtent[wi] == 0u ||
                st.directPresentWorldTexFirstResidentMip[wi] != 0u ||
                !st.directPresentWorldTexResourceInSrvState[wi]) return false;
            oldExtent = st.directPresentWorldTexSubmittedExtent[wi];
            auto* source = st.directPresentWorldTexD3D12[wi];
            if (oldExtent == 0u || !source || st.localProbePendingScene ||
                worldTextureMipSourceCapturedByProbe(st, source)) return false;

            D3D12_RESOURCE_DESC desc{};
            if (!makeWorldTextureMipTrimDescLocked(st, wi, cohort, desc)) return false;
            mipCount = desc.MipLevels;
            newExtent = static_cast<U32>(std::max<U64>(desc.Width, desc.Height));
            const U32 oldBytes = st.directPresentWorldTexGpuBytes[wi];
            logicalBytes = computeD3D12WorldTexUploadLayout(static_cast<U32>(desc.Width), desc.Height,
                desc.Format, mipCount).totalGpuBytes;
            const U64 oldAllocation = st.directPresentWorldTexAllocationBytes[wi];
            if (oldAllocation == 0u || oldAllocation == UINT64_MAX ||
                logicalBytes == 0u || logicalBytes >= oldBytes || oldAllocation > st.residentWorldTexGpuBytes) return false;
            allocationBytes = st.directPresentDevice->GetResourceAllocationInfo(0u, 1u, &desc).SizeInBytes;
            if (worldTextureMipTrimAllocationSaving(oldAllocation, allocationBytes, cohort) == 0u ||
                !worldTextureMipTrialHasHeadroom(st.directPresentDevice, allocationBytes)) return false;

            const auto entry = std::find_if(sWorldTextureMipRestores.begin(), sWorldTextureMipRestores.end(),
                [](const auto& demand) { return demand.key == 0u; });
            if (entry == sWorldTextureMipRestores.end()) return false;
            trimDemand = &*entry;

            // The static arena can append two retirements before this publication.
            return allocateLocked(st, desc, 3u);
        }

        bool prepareRestoreLocked(FiredodoD3D12NativeCutoverState& st, U32 slot,
            const D3D12_RESOURCE_DESC& desc, U32 gpuBytes, U32 remainingUploads) noexcept
        {
            if (replacement || !st.directPresentWorldTexD3D12[slot] ||
                !st.directPresentWorldTexResourceInSrvState[slot]) return false;
            if (worldTextureMipCohortEnabled() && !worldTextureMipCohortFenceReady(st)) return false;
            const U32 submittedExtent = st.directPresentWorldTexSubmittedExtent[slot];
            const U32 targetExtent = static_cast<U32>(std::max<U64>(desc.Width, desc.Height));
            const U32 oldBytes = st.directPresentWorldTexGpuBytes[slot];
            const U64 oldAlloc = (st.directPresentWorldTexAllocationBytes[slot] != 0u &&
                                  st.directPresentWorldTexAllocationBytes[slot] != UINT64_MAX)
                ? st.directPresentWorldTexAllocationBytes[slot]
                : static_cast<U64>(oldBytes);
            if (submittedExtent == 0u || targetExtent <= submittedExtent || gpuBytes == 0u ||
                oldAlloc > st.residentWorldTexGpuBytes) return false;
            const U64 bytes = st.directPresentDevice->GetResourceAllocationInfo(0u, 1u, &desc).SizeInBytes;
            if (bytes == 0u || bytes == UINT64_MAX || !worldTextureMipTrialHasHeadroom(st.directPresentDevice, bytes))
                return false;

            allocationBytes = bytes;
            // Later ordinary texture uploads and the static arena can also retire resources.
            if (!allocateLocked(st, desc, remainingUploads + 3u)) return false;
            wi = slot;
            oldExtent = submittedExtent;
            newExtent = targetExtent;
            mipCount = desc.MipLevels;
            logicalBytes = gpuBytes;
            return true;
        }

        void commitAfterExecute(FiredodoD3D12NativeCutoverState& st, U64 retireFence, U8 firstResidentMip,
            bool requiresDraw = false) noexcept
        {
            if (!replacement) return;
            const U32 oldBytes = st.directPresentWorldTexGpuBytes[wi];
            const U64 oldAllocation = st.directPresentWorldTexAllocationBytes[wi];
            const U64 oldPhys = (oldAllocation != 0u && oldAllocation != UINT64_MAX)
                ? oldAllocation
                : static_cast<U64>(oldBytes);
            const U64 newPhys = (allocationBytes != 0u && allocationBytes != UINT64_MAX)
                ? allocationBytes
                : static_cast<U64>(logicalBytes);
            auto* oldResource = st.directPresentWorldTexD3D12[wi];
            st.deferredReleaseQueue.push_back({oldResource, retireFence, oldBytes, oldAllocation});
            st.directPresentWorldTexD3D12[wi] = replacement.Detach();
            st.directPresentWorldTexAllocationBytes[wi] = newPhys;
            st.directPresentWorldTexGpuBytes[wi] = logicalBytes;
            st.residentWorldTexGpuBytes =
                ((st.residentWorldTexGpuBytes >= oldPhys) ? (st.residentWorldTexGpuBytes - oldPhys) : 0u) + newPhys;
            st.directPresentWorldTexSubmittedExtent[wi] = newExtent;
            st.directPresentWorldTexFirstResidentMip[wi] = firstResidentMip;
            // Invalidate bound encodes admitted before the intentional mip change.
            bumpWorldTexSlotGenerationLocked(st, wi);
            recordWorldTexDirtyResidencySlot(wi);
            bumpWorldTexResidencyMutationEpoch();

            D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
            view.Format = st.directPresentWorldTexD3D12[wi]->GetDesc().Format;
            syncWorldTexGpuBc5BitLocked(wi, view.Format == DXGI_FORMAT_BC5_UNORM);
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.Texture2D.MipLevels = mipCount;
            const U32 srvSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
            auto master = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            master.ptr += static_cast<SIZE_T>(srvSlot) * st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(st.directPresentWorldTexD3D12[wi], &view, master);
            markMasterSrvDescriptorDirtyLocked(srvSlot);
            if (firstResidentMip != 0u)
            {
                const auto oldDesc = oldResource->GetDesc();
                auto& demand = *trimDemand;
                demand = {};
                demand.key = st.directPresentWorldTexKey[wi];
                demand.owner = {wi, st.directPresentWorldTexSlotGeneration[wi], true};
                demand.width = static_cast<U32>(oldDesc.Width);
                demand.height = oldDesc.Height;
                demand.sourceExtent = st.directPresentWorldTexSrcExtent[wi];
                demand.allocationBytes = oldAllocation;
                demand.requiresDraw = requiresDraw;
                demand.nextAttempt = WorldTraceClock::now() + std::chrono::seconds(2);
                if (!requiresDraw)
                {
                    sWorldTextureMipTrialSubmitted = true;
                    activateWorldTextureMipRestoreLocked(demand);
                }
                else
                {
                    sWorldTextureMipCohortTrimmedKeys[sWorldTextureMipCohortTrimmed++] = demand.key;
                    sWorldTextureMipCohortFence = retireFence;
                }
            }
            else
            {
                removeWorldTextureMipRestoreLocked(wi);
                if (worldTextureMipCohortEnabled())
                {
                    ++sWorldTextureMipCohortRestored;
                    sWorldTextureMipCohortFence = retireFence;
                }
            }
            LL_INFOS("Firedodo") << "D3D12WorldMipTrial stage=" << (firstResidentMip == 0u ? "restored" : "submitted")
                << " key=" << st.directPresentWorldTexKey[wi]
                << " sourceExtent=" << st.directPresentWorldTexSrcExtent[wi] << " oldGpuExtent=" << oldExtent
                << " newGpuExtent=" << newExtent << " retainedMips=" << mipCount
                << " oldAllocationBytes=" << oldAllocation << " newAllocationBytes=" << allocationBytes
                << " cohort=" << worldTextureMipCohortEnabled() << LL_ENDL;
        }
    };
    void resetFramePacing300TrackerLocked() noexcept;
} // namespace firedodo_d3d12_cutover
