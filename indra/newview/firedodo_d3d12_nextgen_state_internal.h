// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_nextgen_state_internal.h
 * @brief Shared DirectNativeNextGenState, unified SV handle helpers, and RG defer helper (M2e).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_reserved_arena_internal.h"
#include "firedodo_d3d12_tiled_impostor_atlas_internal.h"
#include "firedodo_d3d12_root_sig_helper_internal.h"
#include "firedodo_d3d12_csm_indirect_internal.h"
#include "firedodo_d3d12_gpu_scene_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"
#include "firedodo_d3d12_water_ocean_sim.h"
#include "firedodo_weather_roofs.h"
#include "firedodo_weather_sea_bed.h"
struct FiredodoLocalProbePublicationProof;

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern thread_local FiredodoRenderFramePacket* tActiveRenderFramePacket;

#ifndef FIREDODO_SWAP_RIGGED_BIND_VERTEX64_DEFINED
#define FIREDODO_SWAP_RIGGED_BIND_VERTEX64_DEFINED
struct FiredodoSwapRiggedBindVertex64
{
    float pos[3];
    std::uint32_t colorPacked;
    float norm[3];
    std::uint32_t jointsPacked;
    float uv[2];
    std::uint32_t pad[2];
    float weights[4];
};
static_assert(sizeof(::FiredodoSwapRiggedBindVertex64) == 64u, "FiredodoSwapRiggedBindVertex64 must be 64 bytes");
#endif

namespace firedodo_d3d12_cutover
{
    inline constexpr U32 kFiredodoGpuSkinnedArenaFlag = (1u << 24u);
    inline constexpr U32 kSceneRiggedNoShadowFlag = (1u << 30u);
    inline constexpr U32 kFiredodoInternalDrawFlagsMask = kFiredodoGpuSkinnedArenaFlag | kSceneRiggedNoShadowFlag;
    inline constexpr U32 kNextGenHeapDescsPerSlot = 48u;
    inline constexpr U32 kNextGenMaxHiZMips = 14u;
    // R85 (A4): Clear HDR world RT alpha to 0.0 so .a cleanly carries the per-pixel SL prim-glow / emissive mask into bloom.
    inline constexpr float kDirectPresentHdrWorldClear[] = {0.0f, 0.0f, 0.0f, 0.0f};
    inline constexpr U32 kPbrBrdfLutSrvSlot = kDirectNativeLocalProbeSrvSlot + 5u;
    static_assert(kPbrBrdfLutSrvSlot < kDirectNativeSrvHeapDescriptors);
    inline constexpr U32 kPbrRoleUvSrvSlot = kPbrBrdfLutSrvSlot + 1u;
    static_assert(kPbrRoleUvSrvSlot < kDirectNativeSrvHeapDescriptors);
    inline constexpr U32 kDirectNativeLocalProbeIrradianceSrvSlot = kPbrRoleUvSrvSlot + 1u;
    static_assert(kDirectNativeLocalProbeIrradianceSrvSlot < kDirectNativeSrvHeapDescriptors);

    using GpuRiggedBindVertex64 = ::FiredodoSwapRiggedBindVertex64;
    static_assert(sizeof(GpuRiggedBindVertex64) == 64u, "GpuRiggedBindVertex64 must be 64 bytes");

    struct GpuSkinJob32
    {
        std::uint32_t bindBaseVert;
        std::uint32_t vertexCount;
        std::uint32_t outSkinnedBaseVert;
        std::uint32_t currPaletteRowOffset;
        std::uint32_t prevPaletteRowOffset;
        std::uint32_t maxPaletteJoints;
        std::uint32_t flags;
        std::uint32_t pad1;
    };
    static_assert(sizeof(GpuSkinJob32) == 32u, "GpuSkinJob32 must be 32 bytes");

    struct GpuCullAabb32
    {
        float minWorld[3];
        std::uint32_t flags;
        float maxWorld[3];
        std::uint32_t pad;
    };
    static_assert(sizeof(GpuCullAabb32) == 32u, "GpuCullAabb32 must be 32 bytes");

    inline constexpr U32 kDirectNativeShadowSrvSlot = 5u;
    inline constexpr U32 kDirectNativeSceneDepthSrvSlot = kDirectNativeWaterSceneDepthSrvSlot;
    inline constexpr U32 kDirectNativeMaxLocalProbeCubes = kFiredodoMaxActiveMultiProbes;
    inline constexpr U32 kDirectNativeLocalProbeCube0SrvSlot = kDirectNativeMultiProbeRadianceBaseSrvSlot;
    inline constexpr U32 kDirectNativeLocalProbeIrrCube0SrvSlot = kDirectNativeMultiProbeIrradianceBaseSrvSlot;

    struct DirectNativeNextGenState
    {
        // 1. Dedicated Async COPY Queue (COMMON implicit promotion & decay)
        ID3D12Device* copyDevice = nullptr;
        ID3D12CommandQueue* copyQueue = nullptr;
        ID3D12CommandAllocator* copyCmdAlloc[3] = {nullptr, nullptr, nullptr};
        ID3D12GraphicsCommandList* copyCmdList = nullptr;
        ID3D12Fence* copyFence = nullptr;
        HANDLE copyFenceEvent = nullptr;
        U64 copyFenceValue = 0u;
        U64 copySlotFenceValues[3] = {0u, 0u, 0u};
        bool copyCmdListOpen = false;
        U64 asyncCopyTexturesUploaded = 0u;
        U64 asyncCopyBytesUploaded = 0u;
        // Paket A (ARCH C10): optional copy-queue GPU timestamps (gated on OPTIONS3 CopyQueueTimestampQueriesSupported)
        static constexpr U32 kCopyTsSlotsPerFrame = 2u;
        ID3D12QueryHeap* copyTsQueryHeap = nullptr;
        ID3D12Resource* copyTsReadback = nullptr;
        U64 copyTsFreq = 0u;
        U8 copyTsValidMask[3] = {0u, 0u, 0u};
        firedodo_d3d12_caps::QueueClockCalibration copyClockCal{};
        firedodo_d3d12_caps::QueueClockCalibration directClockCal{};

        // 2. Thread-safe Staging Packet from firedodo_d3d12_cutover_scene.cpp
        std::mutex packetMutex;
        U64 stagedRiggedGen = 0u;
        U32 stagedTotalBindVerts = 0u;
        U32 stagedTotalRiggedIndices = 0u;
        U32 stagedDeltaBindStartVert = 0u;
        U32 stagedDeltaIndexStart = 0u;
        std::vector<GpuRiggedBindVertex64> stagedDeltaBindVerts;
        std::vector<std::uint32_t> stagedDeltaRiggedIndices;
        std::vector<FiredodoRiggedBindCopySpan> stagedBindVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> stagedRiggedIdxSpans;
        U32 stagedLastBatchVertBase = 0u;
        U32 stagedLastBatchIdxBase = 0u;
        bool stagedBatchHasDataForTrailingSpans = false;
        bool stagedPendingSpansForNextPacket = false;
        std::vector<GpuSkinJob32> stagedSkinJobs;
        U32 stagedTotalSkinnedOutputVerts = 0u;
        std::vector<float> stagedCurrBonePaletteFloat4;
        std::vector<float> stagedPrevBonePaletteFloat4;
        std::vector<float> stagedPrevDrawWorldMatrices16f;
        U32 stagedPrevDrawWorldMatrixCount = 0u;
        U64 stagedSkinPacketSerial = 0u;
        bool hasPublishedSkinPacket = false;

        // 3. GPU DEFAULT Buffers for Compute Avatar Skinning
        ID3D12Resource* riggedBindVertexDefault = nullptr;
        U64 riggedBindVertexCapBytes = 0u;
        ID3D12Resource* riggedIndexDefault = nullptr;
        U64 riggedIndexCapBytes = 0u;
        ID3D12Resource* skinnedCurrVertexDefault = nullptr;
        U64 skinnedCurrVertexCapBytes = 0u;
        ID3D12Resource* skinnedPrevPosDefault = nullptr;
        U64 skinnedPrevPosCapBytes = 0u;
        // Paket D2 (ARCH C2): Reserved Tiled Buffer Arenas backing the 4 rigged DEFAULT arenas
        // via incremental 16/32 MiB ID3D12Heap chunks (zero-copy grow/trim, no 2x VRAM spikes).
        firedodo_d3d12_reserved_arena::ReservedTiledBufferArena reservedRiggedBindVb;
        firedodo_d3d12_reserved_arena::ReservedTiledBufferArena reservedRiggedIb;
        firedodo_d3d12_reserved_arena::ReservedTiledBufferArena reservedSkinnedCurrVb;
        firedodo_d3d12_reserved_arena::ReservedTiledBufferArena reservedSkinnedPrevPos;
        bool reservedBindVbInCommon = true;
        bool reservedRiggedIbInCommon = true;
        // Round 57 (Gap G5/G6 + ARCH C2 part 2): Reserved Tiled Static Arena (VB + IB)
        firedodo_d3d12_reserved_arena::ReservedTiledBufferArena reservedStaticVb;
        firedodo_d3d12_reserved_arena::ReservedTiledBufferArena reservedStaticIb;
        bool reservedStaticVbInCommon = true;
        bool reservedStaticIbInCommon = true;
        // Round 58 (Gap G13): Dedicated 12 B position-only static shadow vertex buffer
        firedodo_d3d12_reserved_arena::ReservedTiledBufferArena reservedStaticPosVb;
        ID3D12Resource* directPresentStaticPosVertexDefault = nullptr;
        U32 directPresentStaticPosVertexCapBytes = 0u;
        bool reservedStaticPosVbInCommon = true;
        U64 gpuUploadedRiggedGen = 0u;
        U32 gpuUploadedBindVerts = 0u;
        U32 gpuUploadedRiggedIndices = 0u;
        U64 gpuResidentSkinnedGen = 0u;
        U32 gpuResidentSkinnedVerts = 0u;
        U32 lastDispatchedSkinnedVerts = 0u;

        ID3D12Resource* riggedDeltaUpload[3] = {nullptr, nullptr, nullptr};
        U32 riggedDeltaUploadCapBytes[3] = {0u, 0u, 0u};
        void* riggedDeltaUploadMapped[3] = {nullptr, nullptr, nullptr};
        U32 riggedDeltaUploadLowDemandFrames[3] = {0u, 0u, 0u};

        ID3D12Resource* skinFrameUpload[3] = {nullptr, nullptr, nullptr};
        U32 skinFrameUploadCapBytes[3] = {0u, 0u, 0u};
        void* skinFrameUploadMapped[3] = {nullptr, nullptr, nullptr};
        U32 skinFrameUploadLowDemandFrames[3] = {0u, 0u, 0u};

        ID3D12Resource* skinInputDefault = nullptr;
        U64 skinInputDefaultCapBytes = 0u;
        bool skinInputDefaultInSrvState = false;
        std::atomic<U32> diagLastSkinDefaultCopyBytes{0u};

        std::atomic<U32> diagLastRawJobCount{0u};
        std::atomic<U32> diagLastSubJobCount{0u};
        std::atomic<U32> diagLastDispatchGroupsX{0u};
        std::atomic<U32> diagLastDispatchGroupsY{0u};
        std::atomic<U32> diagLastDispatchedSkinVerts{0u};
        std::atomic<U32> diagLastResidentSkinnedVerts{0u};
        std::atomic<U64> diagSkinnedCurrCapBytes{0u};
        std::atomic<U64> diagRiggedBindCapBytes{0u};

        // 4. Viewport-sized Thin G-Buffer, Primary Albedo G-Buffer (R153), Motion Vectors, Hi-Z Pyramid & Predication
        ID3D12Resource* directPresentVelocityD3D12 = nullptr;
        ID3D12Resource* directPresentThinGBufferD3D12 = nullptr;
        ID3D12Resource* directPresentPrimaryAlbedoD3D12 = nullptr;
        ID3D12Resource* directPresentHiZPyramidD3D12 = nullptr;
        ID3D12Resource* directPresentHiZPredicationDefault = nullptr;
        U32 targetsWidth = 0u;
        U32 targetsHeight = 0u;
        U32 hiZMipCount = 0u;
        U32 predicationCapDraws = 0u;

        ID3D12DescriptorHeap* prepassRtvHeap = nullptr;
        U32 prepassRtvStride = 0u;

        ID3D12Resource* cullAabbUpload[3] = {nullptr, nullptr, nullptr};
        U32 cullAabbUploadCapBytes[3] = {0u, 0u, 0u};
        void* cullAabbUploadMapped[3] = {nullptr, nullptr, nullptr};

        // 5. Specialized Zero-Overdraw Lit PSOs, Prepass PSOs, Skinning CS PSO, Hi-Z CS PSOs
        ID3D12PipelineState* litOpaqueZeroWritePso[4] = {nullptr, nullptr, nullptr, nullptr};
        ID3D12PipelineState* alphaMaskZeroWritePso = nullptr;
        DXGI_FORMAT builtZeroWriteRtvFormat = DXGI_FORMAT_UNKNOWN;
        bool builtZeroWriteReverseZ = false;
        bool builtZeroWriteEmissiveRgb = false;

        ID3D12RootSignature* skinCsRootSig = nullptr;
        ID3D12PipelineState* skinCsPso = nullptr;
        ID3D12RootSignature* skinnedTangentCsRootSig = nullptr;
        ID3D12PipelineState* skinnedTangentClearCsPso = nullptr;
        ID3D12PipelineState* skinnedTangentAccumCsPso = nullptr;
        ID3D12PipelineState* skinnedTangentFinalizeCsPso = nullptr;
        ID3D12Resource* skinnedTangentAccumDefault = nullptr;
        U64 skinnedTangentAccumCapBytes = 0u;
        bool skinnedTangentAccumInUav = false;
        ID3D12Resource* skinnedTangentJobsUpload[3] = {nullptr, nullptr, nullptr};
        U32 skinnedTangentJobsCapBytes[3] = {0u, 0u, 0u};
        void* skinnedTangentJobsMapped[3] = {nullptr, nullptr, nullptr};

        ID3D12RootSignature* prepassRootSig = nullptr;
        ID3D12PipelineState* prepassOpaquePso = nullptr;
        ID3D12PipelineState* prepassMaskPso = nullptr;
        bool builtPrepassReverseZ = false;
        bool builtPrepassAuthoredMask = false;

        ID3D12RootSignature* hiZCsRootSig = nullptr;
        ID3D12PipelineState* hiZMip0CsPso = nullptr;
        ID3D12PipelineState* hiZDownCsPso = nullptr;
        ID3D12PipelineState* hiZCullCsPso = nullptr;

        // DLSS Reactive Mask scratch & compute pipeline (render-size pre-alpha HDR + R8_UNORM reactive mask + RR transparency hint)
        ID3D12Resource* directPresentPreAlphaHdrD3D12 = nullptr;
        ID3D12Resource* directPresentDlssReactiveMaskD3D12 = nullptr;
        ID3D12Resource* directPresentDlssTransparencyHintD3D12 = nullptr;
        U32 dlssReactiveTargetsWidth = 0u;
        U32 dlssReactiveTargetsHeight = 0u;
        ID3D12Resource* rrDiffuseAlbedoD3D12 = nullptr;
        ID3D12Resource* rrSpecularAlbedoD3D12 = nullptr;
        ID3D12Resource* rrNormalRoughnessD3D12 = nullptr;
        ID3D12Resource* rrHitDistanceD3D12 = nullptr; // R16_FLOAT DLSS-RR RayTracingHitDistance (R155)
        U32 rrGuideTargetsWidth = 0u;
        U32 rrGuideTargetsHeight = 0u;
        ID3D12RootSignature* dlssReactiveCsRootSig = nullptr;
        ID3D12PipelineState* dlssReactiveCsPso = nullptr;
        bool dlssReactiveInitFailed = false;

        // Wave 10 Track 3B: Opt-in Hardware VRS Tier 2 (RenderNativeVRS)
        ID3D12Resource* vrsShadingRateD3D12 = nullptr;
        ID3D12Resource* vrsPrevLumaD3D12 = nullptr;
        U32 vrsTargetsWidth = 0u;
        U32 vrsTargetsHeight = 0u;
        U32 vrsSriWidth = 0u;
        U32 vrsSriHeight = 0u;
        U32 vrsTileSize = 0u;
        bool vrsPrevLumaValid = false;
        ID3D12RootSignature* vrsCsRootSig = nullptr;
        ID3D12PipelineState* vrsBuildSriPso = nullptr;
        ID3D12PipelineState* vrsDownsampleLumaPso = nullptr;
        bool vrsInitFailed = false;

        // Wave 10 Track 4C: Opt-in Vendor-Agnostic Temporal AA (RenderNativeTAA)
        std::array<ID3D12Resource*, 2> nativeTaaHistoryD3D12{};
        U32 nativeTaaWidth = 0u;
        U32 nativeTaaHeight = 0u;
        U32 nativeTaaLastRenderW = 0u;
        U32 nativeTaaLastRenderH = 0u;
        U32 nativeTaaPingPongIdx = 0u;
        bool nativeTaaHistoryValid = false;
        ID3D12RootSignature* nativeTaaRootSig = nullptr;
        ID3D12PipelineState* nativeTaaResolvePso = nullptr;
        bool nativeTaaInitFailed = false;

        // Package B: Native D3D12 Volumetric Light Shafts (RenderVolumetricRays)
        ID3D12Resource* volRaysHalfResD3D12 = nullptr;
        U32 volRaysWidth = 0u;
        U32 volRaysHeight = 0u;
        ID3D12RootSignature* volRaysRootSig = nullptr;
        ID3D12PipelineState* volRaysTracePso = nullptr;
        ID3D12PipelineState* volRaysCompositePso = nullptr;
        bool volRaysInitFailed = false;

        // Package C: Native D3D12 Screen-Space Global Illumination (RenderUseSSGI)
        ID3D12Resource* ssgiPrevHdrD3D12 = nullptr;
        ID3D12Resource* ssgiRawD3D12 = nullptr;
        ID3D12Resource* ssgiHistoryD3D12[2] = {nullptr, nullptr};
        U32 ssgiWidth = 0u;
        U32 ssgiHeight = 0u;
        U32 ssgiHistoryPingPongIdx = 0u;
        bool ssgiPrevHdrValid = false;
        bool ssgiHistoryValid = false;
        ID3D12RootSignature* ssgiRootSig = nullptr;
        ID3D12PipelineState* ssgiTracePso = nullptr;
        ID3D12PipelineState* ssgiDenoisePso = nullptr;
        ID3D12PipelineState* ssgiDownsamplePrevPso = nullptr;
        ID3D12PipelineState* ssgiCompositePso = nullptr;
        bool ssgiInitFailed = false;

        // Package D3 + R96 (B8): Native D3D12 Hi-Z Accelerated + Temporal Variance-Clipped Screen-Space Reflections
        ID3D12Resource* ssrHalfResD3D12 = nullptr;
        ID3D12Resource* ssrHistoryD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* ssrMinHiZD3D12 = nullptr;
        U32 ssrWidth = 0u;
        U32 ssrHeight = 0u;
        U32 ssrMinHiZWidth = 0u;
        U32 ssrMinHiZHeight = 0u;
        U32 ssrHistoryPingPongIdx = 0u;
        bool ssrHistoryValid = false;
        ID3D12RootSignature* ssrHiZRootSig = nullptr;
        ID3D12RootSignature* ssrRootSig = nullptr;
        ID3D12PipelineState* ssrBuildHiZPso = nullptr;
        ID3D12PipelineState* ssrTracePso = nullptr;
        ID3D12PipelineState* ssrTemporalPso = nullptr;
        ID3D12PipelineState* ssrCompositePso = nullptr;
        bool ssrInitFailed = false;

        // Package F1: Native D3D12 Screen-Space Contact Shadows (RenderContactShadows)
        ID3D12RootSignature* contactShadowsRootSig = nullptr;
        ID3D12PipelineState* contactShadowsPso = nullptr;
        bool contactShadowsInitFailed = false;

        // Phase 5: Native D3D12 Separable Screen-Space Subsurface Scattering (Jimenez / UE5 Burley)
        ID3D12RootSignature* skinSsssRootSig = nullptr;
        ID3D12PipelineState* skinSsssHPso = nullptr;
        ID3D12PipelineState* skinSsssVPso = nullptr;
        ID3D12Resource* skinSsssScratchD3D12 = nullptr;
        U32 skinSsssWidth = 0u;
        U32 skinSsssHeight = 0u;
        bool skinSsssInitFailed = false;
        // Skin Steg 4: Direct-only skin specular+fuzz overlay (R11G11B10_FLOAT, written only on verified skinClass == 1)
        ID3D12Resource* skinDirectSpecOverlayD3D12 = nullptr;
        ID3D12DescriptorHeap* skinDirectSpecClearCpuHeap = nullptr;
        U32 skinDirectSpecWidth = 0u;
        U32 skinDirectSpecHeight = 0u;
        bool skinDirectSpecValidThisFrame = false;
        // Skin Steg 5: DLSS-RR kBufferTypeScreenSpaceSubsurfaceScatteringGuide (58), signed 1-ch R16_FLOAT
        ID3D12Resource* rrSssGuideD3D12 = nullptr;
        U32 rrSssGuideWidth = 0u;
        U32 rrSssGuideHeight = 0u;
        bool rrSssGuideValidThisFrame = false;

        // Package F2 + R83/R91 (B9): Native D3D12 3D Froxel Volumetric Fog (160x90x64 Texture3D) & Temporal History
        static constexpr U32 kVolFogFroxelW = 160u;
        static constexpr U32 kVolFogFroxelH = 90u;
        static constexpr U32 kVolFogFroxelD = 64u;
        ID3D12Resource* volFogHalfResD3D12 = nullptr;
        ID3D12Resource* volFogHistoryD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* volFogFroxelIntegratedD3D12 = nullptr;
        ID3D12Resource* volFogCsmUpload[3] = {nullptr, nullptr, nullptr};
        void* volFogCsmMapped[3] = {nullptr, nullptr, nullptr};
        U32 volFogWidth = 0u;
        U32 volFogHeight = 0u;
        U32 volFogDepth = 0u;
        U32 volFogHistoryPingPongIdx = 0u;
        bool volFogHistoryValid = false;
        bool volFogFroxelIntegratedValid = false;
        U64 lastWeatherFogHistoryResetSerial = 0u;

        // Weather Phase 1/2: Procedural GPU precipitation (rain + snow) & 512x512 top-down shelter heightmap
        ID3D12RootSignature* weatherPrecipRootSig = nullptr;
        ID3D12PipelineState* weatherPrecipPsoStdZ = nullptr;
        ID3D12PipelineState* weatherPrecipPsoRevZ = nullptr;
        ID3D12Resource* weatherSnowAtlasD3D12 = nullptr;
        ID3D12Resource* weatherSnowAtlasUpload = nullptr;
        bool weatherSnowAtlasUploaded = false;
        bool weatherPrecipInitFailed = false;

        // Weather Phase 4b: Procedural 3D animated forked lightning bolts (additive HDR ribbons + depth occlusion)
        ID3D12RootSignature* weatherLightningRootSig = nullptr;
        ID3D12PipelineState* weatherLightningPsoRgba16 = nullptr;
        ID3D12PipelineState* weatherLightningPsoR11 = nullptr;
        ID3D12Resource* weatherLightningSegUpload[3] = {nullptr, nullptr, nullptr};
        void* weatherLightningSegMapped[3] = {nullptr, nullptr, nullptr};
        bool weatherLightningInitFailed = false;
        U64 weatherLightningCachedBoltId = 0u;
        U32 weatherLightningCachedSegCount = 0u;
        std::array<float, 256u * 12u> weatherLightningCachedSegData{};

        ID3D12Resource* weatherShelterDepthD3D12 = nullptr;
        ID3D12Resource* weatherShelterMergedD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* weatherShelterActiveSrvD3D12 = nullptr;
        ID3D12DescriptorHeap* weatherShelterDsvHeap = nullptr;
        ID3D12DescriptorHeap* weatherShelterSrvHeap = nullptr;
        ID3D12RootSignature* weatherShelterRootSig = nullptr;
        ID3D12PipelineState* weatherShelterPso = nullptr;
        ID3D12RootSignature* weatherShelterMergeRootSig = nullptr;
        ID3D12PipelineState* weatherShelterMergePso = nullptr;
        ID3D12PipelineState* weatherSkyOpennessPso = nullptr;
        bool weatherShelterInitFailed = false;
        bool weatherShelterMergeInitFailed = false;
        bool weatherShelterValid = false;
        bool weatherShelterMergeValid = false;
        bool weatherSkyOpennessValid = false; // mip 1 of the merged map tells how much of the sky is seen
        U32 weatherShelterMergeWriteIdx = 0u;
        std::array<float, 3> weatherShelterAnchorWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> weatherShelterPrevAnchorWorld{0.0f, 0.0f, 0.0f};
        U64 weatherShelterLastUpdateFrame = 0u;
        // Roofs further away than that map reaches, for the light under the clouds (firedodo_weather_roofs.h)
        ID3D12Resource* weatherRoofSquareDepthD3D12 = nullptr; // one square, drawn from above
        ID3D12DescriptorHeap* weatherRoofSquareDsvHeap = nullptr;
        ID3D12Resource* weatherRoofsAroundD3D12 = nullptr;     // all 16 of them, as heights in the region
        ID3D12PipelineState* weatherRoofsAroundPso = nullptr;
        bool weatherRoofsAroundInitFailed = false;
        firedodo_weather::RoofsAround weatherRoofsAround;
        ID3D12Resource* lastBoundWeatherShelterDepth = nullptr;
        ID3D12DescriptorHeap* lastBoundWeatherShelterHeap = nullptr;
        // Phase 4: 1-thread CS shelter probe -> 16B async GPU->CPU readback (zero depth-stencil copy violations).
        ID3D12RootSignature* weatherShelterAudioProbeRootSig = nullptr;
        ID3D12PipelineState* weatherShelterAudioProbePso = nullptr;
        ID3D12Resource* weatherShelterAudioStatsD3D12 = nullptr;
        bool weatherShelterAudioProbeInitFailed = false;
        std::array<ID3D12Resource*, 3> weatherShelterReadback{};
        std::array<void*, 3> weatherShelterReadbackMapped{};
        std::array<bool, 3> weatherShelterReadbackValid{};
        std::atomic<float> weatherAudioUnderRoof{0.0f};
        std::atomic<float> weatherAudioEnclosure{0.0f};
        std::atomic<float> weatherAudioRoofDistM{32.0f};

        // Phase 4: 256x256 world-space 2D cloud coverage map (SRV 8253u) + Quarter-Res Volumetric 3D Clouds (SRV 8254u)
        ID3D12Resource* weatherCloudMapD3D12 = nullptr;
        ID3D12RootSignature* weatherCloudMapRootSig = nullptr;
        ID3D12PipelineState* weatherCloudMapPso = nullptr;
        bool weatherCloudMapInitFailed = false;
        bool weatherCloudMapValid = false;
        std::array<float, 2> weatherCloudMapOriginXY{0.0f, 0.0f};
        ID3D12Resource* lastBoundWeatherCloudMap = nullptr;
        ID3D12DescriptorHeap* lastBoundWeatherCloudMapHeap = nullptr;

        ID3D12Resource* weatherCloudShapeNoise3D = nullptr;  // 64x64x64 RGBA8_UNORM (~1 MiB)
        ID3D12Resource* weatherCloudDetailNoise3D = nullptr; // 32x32x32 RGBA8_UNORM (128 KiB)
        bool weatherCloudNoiseBaked = false;
        ID3D12RootSignature* weatherCloudBakeRootSig = nullptr;
        ID3D12PipelineState* weatherCloudBakePso = nullptr;

        std::array<ID3D12Resource*, 2> weatherVolCloudsHistoryD3D12{}; // Quarter-res R16G16B16A16_FLOAT ping-pong
        U32 weatherVolCloudsWidth = 0u;
        U32 weatherVolCloudsHeight = 0u;
        U32 weatherVolCloudsPingPongIdx = 0u;
        bool weatherVolCloudsHistoryValid = false;
        U64 lastWeatherCloudsHistoryResetSerial = 0u;
        ID3D12RootSignature* weatherVolCloudsRootSig = nullptr;
        ID3D12RootSignature* weatherVolCloudsCompRootSig = nullptr;
        ID3D12PipelineState* weatherVolCloudsRaymarchPso = nullptr;
        ID3D12PipelineState* weatherVolCloudsCompositePso = nullptr;
        bool weatherVolCloudsInitFailed = false;
        ID3D12Resource* lastBoundWeatherVolClouds = nullptr;
        ID3D12DescriptorHeap* lastBoundWeatherVolCloudsHeap = nullptr;

        // The land around the camera in two maps of 256x256 R32_FLOAT heights (SRV 8255u, SeaLandMap)
        ID3D12Resource* waterTerrainHeightD3D12 = nullptr;
        ID3D12Resource* waterTerrainHeightUpload = nullptr;
        std::array<U64, 2> waterTerrainHeightUploadedGen{0u, 0u}; // SeaLandMap::version, 0 = nothing there yet
        // The bed of the sea where it is made of things (firedodo_weather_sea_bed.h)
        ID3D12Resource* waterSeaBedPictureD3D12 = nullptr; // one square, drawn from above
        ID3D12DescriptorHeap* waterSeaBedPictureDsvHeap = nullptr;
        ID3D12Resource* waterSeaBedD3D12 = nullptr;        // all 64 of them, as heights in the region
        ID3D12Resource* waterSeaLandD3D12 = nullptr;       // waterTerrainHeightD3D12 raised to them
        ID3D12RootSignature* waterSeaBedThingRootSig = nullptr;
        ID3D12PipelineState* waterSeaBedThingPso = nullptr;
        ID3D12PipelineState* waterSeaBedSquarePso = nullptr;
        ID3D12PipelineState* waterSeaLandPso = nullptr;
        bool waterSeaBedInitFailed = false;
        firedodo_weather::SeaBedAround waterSeaBedAround;
        std::array<U64, 5> waterSeaLandMadeOf{};           // the ground, the squares with things and where they begin
        ID3D12Resource* boundWaterLandD3D12 = nullptr;     // what SRV 8255u shows, one of the two
        ID3D12DescriptorHeap* boundWaterLandHeap = nullptr;
        // Region Water AAA Foam: 512x512 mipmapped RGBA8_UNORM multi-channel lacy sea-foam texture (SRV 8220u)
        ID3D12Resource* weatherWaterFoamD3D12 = nullptr;
        ID3D12Resource* weatherWaterFoamUpload = nullptr;
        bool weatherWaterFoamUploaded = false;
        ID3D12Resource* lastBoundWaterFoam = nullptr;
        ID3D12DescriptorHeap* lastBoundWaterFoamHeap = nullptr;

        // Ocean: 3 tiles of 256x256 waves added up with FFT (SRV 8192u) + two foam maps of 512x512 around the
        // camera (SRV 8193u), written in turn into one of two textures
        ID3D12RootSignature* waterOceanSimRootSig = nullptr;
        ID3D12PipelineState* waterFftInitPso = nullptr;
        ID3D12PipelineState* waterFftTimePso = nullptr;
        ID3D12PipelineState* waterFftHorizPso = nullptr;
        ID3D12PipelineState* waterFftVertAssemblePso = nullptr;
        ID3D12PipelineState* waterFftMipDownPso = nullptr;
        ID3D12PipelineState* waterFoamSimPso = nullptr;
        ID3D12PipelineState* waterSpraySimPso = nullptr;
        ID3D12RootSignature* waterSprayDrawRootSig = nullptr;
        ID3D12PipelineState* waterSprayDrawPsoRgba16 = nullptr;
        ID3D12PipelineState* waterSprayDrawPsoR11 = nullptr;
        ID3D12Resource* waterSprayD3D12 = nullptr;          // what is in the air right now (OceanSprayDrop)
        U32 waterSprayDice = 0u;
        bool waterSprayInitFailed = false;
        bool waterSprayThisFrame = false;                   // the ocean pass has moved it on, so it can be drawn
        ID3D12Resource* waterFftH0D3D12 = nullptr;       // 256x256x3 RGBA16F initial spectrum h0(k), h0*(-k)
        ID3D12Resource* waterFftSpecAD3D12 = nullptr;    // 256x256x3 RGBA16F (Dz+iDx, Dy+iSx)
        ID3D12Resource* waterFftSpecBD3D12 = nullptr;    // 256x256x3 RGBA16F (Sy+iJxx, Jyy+iJxy)
        ID3D12Resource* waterFftTempAD3D12 = nullptr;    // 256x256x3 RGBA16F post-horizontal IFFT A
        ID3D12Resource* waterFftTempBD3D12 = nullptr;    // 256x256x3 RGBA16F post-horizontal IFFT B
        ID3D12Resource* waterFftAtlasD3D12 = nullptr;    // 256x256x6 5-mip RGBA16F (0..2 move + jXX, 3..5 slope + jYY + jXY)
        ID3D12Resource* waterFoamSimD3D12[2] = {nullptr, nullptr}; // 512x512x2 RG16F (near, far) fresh + old foam
        ID3D12Resource* waterOceanCbUpload[3] = {nullptr, nullptr, nullptr};
        void* waterOceanCbMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* waterWakeStampsUpload[3] = {nullptr, nullptr, nullptr};
        void* waterWakeStampsMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* waterOceanCamHeightStatsD3D12 = nullptr;
        ID3D12Resource* waterOceanCamHeightReadback[3] = {nullptr, nullptr, nullptr};
        bool waterOceanCamHeightReadbackValid[3] = {false, false, false};
        bool waterOceanSimInitFailed = false;
        bool waterFftH0Valid = false;
        bool waterFftAtlasValid = false;
        bool waterFoamSimValid = false;
        U32 waterFoamSimWriteIdx = 0u;
        OceanFoamTrack waterFoamTrack{};                    // where the foam maps lie
        OceanFoamView waterFoamView{};                      // the same for the water shaders
        firedodo_weather::RegionSeaState waterSeaDrawn{};   // the sea and the direction that the spectrum holds
        std::array<float, 2> waterSeaDrawnDir{0.0f, 0.0f};
        firedodo_weather::SeaSpectrum waterSeaSpectrum{};
        U64 waterOceanLastResetSerial = 0u;
        ID3D12Resource* lastBoundWaterFftAtlas = nullptr;
        ID3D12DescriptorHeap* lastBoundWaterFftAtlasHeap = nullptr;
        ID3D12Resource* lastBoundWaterFoamSim = nullptr;
        ID3D12DescriptorHeap* lastBoundWaterFoamSimHeap = nullptr;

        // Weather Phase 5: Persistent World-Anchored RGBA16_FLOAT Ping-Pong Snow Trail Map (SRV 8199u)
        ID3D12RootSignature* weatherSnowTrailRootSig = nullptr;
        ID3D12PipelineState* weatherSnowTrailSimPso = nullptr;
        ID3D12Resource* weatherSnowTrailD3D12[2] = {nullptr, nullptr}; // 512x512 or 1024x1024 RGBA16F ping-pong
        // Weather Phase 5++: Compute-Baked 512x264 RGBA32_FLOAT 2-Ring 3D Draped Snow Blanket Grid (SRV 8200u)
        ID3D12RootSignature* weatherSnowBlanketBakeRootSig = nullptr;
        ID3D12PipelineState* weatherSnowBlanketBakePso = nullptr;
        ID3D12Resource* weatherSnowBlanketBakeD3D12 = nullptr;
        ID3D12Resource* weatherSnowBlanketBakeCbUpload[3] = {nullptr, nullptr, nullptr};
        void* weatherSnowBlanketBakeCbMapped[3] = {nullptr, nullptr, nullptr};
        bool weatherSnowBlanketBakeInitFailed = false;
        bool weatherSnowBlanketBakeValid = false;
        ID3D12Resource* lastBoundWeatherSnowBlanketBake = nullptr;
        ID3D12DescriptorHeap* lastBoundWeatherSnowBlanketBakeHeap = nullptr;
        ID3D12Resource* weatherSnowTrailCbUpload[3] = {nullptr, nullptr, nullptr};
        void* weatherSnowTrailCbMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* weatherSnowTrailStampUpload[3] = {nullptr, nullptr, nullptr};
        void* weatherSnowTrailStampMapped[3] = {nullptr, nullptr, nullptr};
        U32 weatherSnowTrailDim = 0u;        // 512u (Standard) or 1024u (Ultra)
        float weatherSnowTrailSpanM = 32.0f; // 32.0f (Standard) or 40.0f (Ultra)
        bool weatherSnowTrailInitFailed = false;
        bool weatherSnowTrailValid = false;
        U32 weatherSnowTrailWriteIdx = 0u;
        U32 weatherSnowTrailFrameCount = 0u;
        std::array<float, 2> weatherSnowTrailOriginXY{0.0f, 0.0f};
        float weatherSnowTrailRefZ = 0.0f;
        float weatherSnowTrailLastTimeSec = -1.0f;
        U64 weatherSnowTrailLastResetSerial = 0u;
        ID3D12Resource* lastBoundWeatherSnowTrail = nullptr;
        ID3D12DescriptorHeap* lastBoundWeatherSnowTrailHeap = nullptr;
        ID3D12Resource* lastBoundVolFogFroxel = nullptr;
        ID3D12DescriptorHeap* lastBoundVolFogFroxelHeap = nullptr;
        std::array<U32, 4> volFogProjCookieSlots{0u, 0u, 0u, 0u};
        ID3D12RootSignature* volFogRootSig = nullptr;
        ID3D12PipelineState* volFogTracePso = nullptr;
        ID3D12PipelineState* volFogAccumulatePso = nullptr;
        ID3D12PipelineState* volFogCompositePso = nullptr;
        bool volFogInitFailed = false;

        // R85 (DXR 6.2 + Screen-Space 16-tap PCSS): Unified Screen-Space Sun Shadow Mask (slot 8230u)
        ID3D12RootSignature* screenShadowRootSig = nullptr;
        ID3D12PipelineState* screenShadowPso = nullptr;
        ID3D12Resource* screenShadowMaskTex = nullptr;
        ID3D12Resource* screenShadowLinDepthTex[2] = {nullptr, nullptr};
        U32 screenShadowLinDepthPingPongIdx = 0u;
        bool screenShadowLinDepthValid = false;
        U32 screenShadowMaskW = 0u;
        U32 screenShadowMaskH = 0u;
        ID3D12Resource* screenShadowCbUpload[3] = {nullptr, nullptr, nullptr};
        void* screenShadowCbMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* lastBoundScreenShadowMask = nullptr;
        ID3D12DescriptorHeap* lastBoundScreenShadowMaskHeap = nullptr;
        bool screenShadowInitFailed = false;
        std::atomic<U32> r85ScreenShadowActiveLastFrame{0u};
        std::atomic<U32> r85ScreenShadowDxrFusedLastFrame{0u};

        // R86: 16-Probe TextureCubeArray (radiance + irradiance) and StructuredBuffer<FiredodoGpuLocalProbeMeta>
        ID3D12Resource* multiProbeRadCubeArrayD3D12 = nullptr;
        U32 multiProbeRadArrayDim = 0u;
        U32 multiProbeRadArrayMips = 0u;
        DXGI_FORMAT multiProbeRadArrayFmt = DXGI_FORMAT_UNKNOWN;
        ID3D12Resource* multiProbeIrrCubeArrayD3D12 = nullptr;
        U32 multiProbeIrrArrayDim = 0u;
        U32 multiProbeIrrArrayMips = 0u;
        DXGI_FORMAT multiProbeIrrArrayFmt = DXGI_FORMAT_UNKNOWN;
        ID3D12Resource* multiProbeMetaUpload[3] = {nullptr, nullptr, nullptr};
        void* multiProbeMetaMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12DescriptorHeap* lastBoundMultiProbeArrayHeap = nullptr;
        ID3D12Resource* lastBoundMultiProbeMetaRes = nullptr;
        ID3D12DescriptorHeap* lastBoundMultiProbeMetaHeap = nullptr;

        // Same-frame Pre-Post DXR split + HDR Reflection/GI Denoiser & Composite
        ID3D12CommandAllocator* dxrPreLitPhase1BCmdAlloc[3] = {nullptr, nullptr, nullptr};
        ID3D12GraphicsCommandList* dxrPreLitPhase1BCmdList = nullptr;
        ID3D12CommandAllocator* dxrPrePostCmdAlloc[3] = {nullptr, nullptr, nullptr};
        ID3D12GraphicsCommandList* dxrPrePostCmdList = nullptr;
        ID3D12RootSignature* dxrCompositeRootSig = nullptr;
        ID3D12PipelineState* dxrCompositePso = nullptr;
        bool dxrCompositeInitFailed = false;
        ID3D12Resource* dxrDenoiseHistoryD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrSpecFastHistD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrSpecMomentsD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrDiffHistoryD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrDiffFastHistD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrDiffMomentsD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrRestirHistoryD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrRestirFastHistD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrRestirMomentsD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrRestirOutScratch_D3D12 = nullptr;
        ID3D12Resource* dxrDenoiseVarScratchD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrDiffOutScratch_D3D12 = nullptr;
        ID3D12Resource* dxrDenoiseLinDepthD3D12[2] = {nullptr, nullptr};
        ID3D12Resource* dxrDenoiseTileClassD3D12[3] = {nullptr, nullptr, nullptr}; // R8_UINT (groupsX x groupsY) per channel (Spec, Diff, ReSTIR)
        ID3D12Resource* dxrDenoiseTileListsD3D12 = nullptr;                        // StructuredBuffer<uint> 12 disjoint/active tile lists
        ID3D12Resource* dxrDenoiseIndirectArgsD3D12 = nullptr;                     // 256B buffer holding 12 D3D12_DISPATCH_ARGUMENTS
        ID3D12Resource* dxrDenoiseScratchA_D3D12 = nullptr;
        ID3D12Resource* dxrDenoiseScratchB_D3D12 = nullptr;
        U32 dxrDenoiseWidth = 0u;
        U32 dxrDenoiseHeight = 0u;
        U32 dxrDenoiseTileGridW = 0u;
        U32 dxrDenoiseTileGridH = 0u;
        U32 dxrRestirDenoiseWidth = 0u;
        U32 dxrRestirDenoiseHeight = 0u;
        U32 dxrRestirFailedWidth = 0u;
        U32 dxrRestirFailedHeight = 0u;
        U32 dxrDenoisePingPongIdx = 0u;
        bool dxrDenoiseHistoryValid = false;
        bool dxrRestirDenoiseHistoryValid = false;
        bool dxrDenoiseLastHadDiffGi = false;
        U32 dxrDenoiseLastQualityTier = 0u;
        bool dlssRrFallbackToHandDenoise = false;
        bool restirDiOpaqueHandledThisFrame = false;
        U32 lastFramePunctualLightCount = 0u;
        std::array<U32, kFiredodoPunctualLightMaskWords> lastFramePunctualLightSlotChangedMask{};
        float lastFrameCamNearZ = 0.1f;
        float lastFrameCamFarZ = 1024.0f;
        ID3D12RootSignature* dxrDenoiseRootSig = nullptr;
        ID3D12PipelineState* dxrDenoiseResetIndirectPso = nullptr;
        ID3D12PipelineState* dxrDenoiseTemporalPso = nullptr;
        ID3D12PipelineState* dxrDenoiseAtrousPso = nullptr;
        ID3D12PipelineState* dxrDenoiseAtrousStep1LdsPso = nullptr;
        ID3D12PipelineState* dxrDenoiseAtrousStep2LdsPso = nullptr;
        ID3D12PipelineState* dxrDenoiseFastCopyPso = nullptr;
        ID3D12CommandSignature* dxrDenoiseDispatchCmdSig = nullptr;
        bool dxrDenoiseInitFailed = false;
        std::atomic<U32> dxrHdrCompositeCount{0u};
        enum NextGenTargetGroupBit : U32
        {
            kNgGroupDlssReactive = 1u << 0u,
            kNgGroupRrGuide      = 1u << 1u,
            kNgGroupVrs          = 1u << 2u,
            kNgGroupNativeTaa    = 1u << 3u,
            kNgGroupVolRays      = 1u << 4u,
            kNgGroupSsgi         = 1u << 5u,
            kNgGroupDxrDenoise   = 1u << 6u,
            kNgGroupSsr          = 1u << 7u,
            kNgGroupVolFog       = 1u << 8u,
            kNgGroupPlanarMirror = 1u << 9u,
            kNgGroupGtao         = 1u << 10u,
            kNgGroupCore         = 1u << 11u,
            kNgGroupWboit        = 1u << 12u,
            kNgGroupPpllOit      = 1u << 13u,
            kNgGroupAll          = ~0u
        };
        U32 activeTargetGroupsFrameMask = 0u;
        std::array<U32, 13> inactiveTargetGroupFrames{};

        // Wave W6: Weighted Blended OIT (RenderD3D12Wboit)
        ID3D12Resource* wboitAccumD3D12 = nullptr;
        ID3D12Resource* wboitRevealD3D12 = nullptr;
        ID3D12DescriptorHeap* wboitRtvHeap = nullptr;
        U32 wboitRtvStride = 0u;
        U32 wboitTargetsWidth = 0u;
        U32 wboitTargetsHeight = 0u;
        ID3D12Resource* wboitBoundSrvAccumTex[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* wboitBoundSrvRevealTex[3] = {nullptr, nullptr, nullptr};
        ID3D12RootSignature* wboitResolveRootSig = nullptr;
        ID3D12PipelineState* wboitResolvePso = nullptr;
        bool wboitInitFailed = false;

        // Exact Per-Pixel Linked-List (PPLL / A-Buffer) OIT for close-up rigged avatar alpha (RenderD3D12ExactRiggedOit)
        ID3D12Resource* ppllHeadTexD3D12 = nullptr;
        ID3D12Resource* ppllNodesBufD3D12 = nullptr;
        U32 ppllTargetsWidth = 0u;
        U32 ppllTargetsHeight = 0u;
        U32 ppllMaxNodes = 0u;
        bool ppllHeadNeedsFullClear = true;
        ID3D12Resource* ppllBoundUavHeadTex[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* ppllBoundUavNodesBuf[3] = {nullptr, nullptr, nullptr};
        ID3D12RootSignature* ppllClearRootSig = nullptr;
        ID3D12PipelineState* ppllClearPso = nullptr;
        ID3D12RootSignature* ppllResolveRootSig = nullptr;
        ID3D12PipelineState* ppllResolvePso = nullptr;
        bool ppllInitFailed = false;
        U32 ppllFailedWidth = 0u;
        U32 ppllFailedHeight = 0u;
        U32 ppllFailedMaxNodes = 0u;
        std::vector<FiredodoDxrStaticPartV1> submittedDxrStaticParts;
        U64 submittedDxrStaticSnapshotEpoch = 0u;
        U32 submittedDxrDrawTexMatrixCount = 0u;
        std::vector<FiredodoDxrStaticPartV1> submittedDxrSkinnedParts;
        std::vector<U64> submittedDxrSkinnedSliceKeys;
        std::vector<U64> submittedDxrSkinnedPoseHashes;
        std::vector<FiredodoGpuInstanceMetaV1> submittedDxrProxySubMeta;
        std::vector<std::array<float, 4>> submittedDxrProxySubExtras;
        ID3D12Resource* submittedDxrSkinnedVbResource = nullptr;
        ID3D12Resource* submittedDxrRiggedIbResource = nullptr;
        ID3D12Resource* submittedDxrDynamicVbResource = nullptr;
        ID3D12Resource* submittedDxrDynamicIbResource = nullptr;

        // 6. Previous-frame Camera & Unjittered ViewProj History + Exported Snapshot
        bool hasPrevCameraHistory = false;
        std::array<float, 3> prevCameraOrigin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> prevCameraDelta{0.0f, 0.0f, 0.0f};
        std::array<float, 3> prevCameraForward{0.0f, 1.0f, 0.0f};
        float prevProjScaleY = 0.0f;
        std::array<float, 16> prevUnjitteredViewProj{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        U64 prevWorldRegion = 0u;

        bool renderedWorldTargetsValid = false;
        U64 rrGuideFrameSerial = 0u;
        U32 renderedWorldWidth = 0u;
        U32 renderedWorldHeight = 0u;
        float motionVecScaleX = -1.0f;
        float motionVecScaleY = -1.0f;
        U32 exportedCameraCutReset = 1u;
        bool exportedReverseZ = true;
        std::array<float, 16> exportedCurrProj{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 16> exportedClipToPrevClip{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};

        // 7. Phase 11 Domain 2: Dedicated GPU Compute BCn Mip + BC1/BC3/BC5 Pipeline
        ID3D12Device* bcnDevice = nullptr;
        ID3D12CommandQueue* bcnComputeQueue = nullptr;
        ID3D12CommandAllocator* bcnComputeCmdAlloc[3] = {};
        ID3D12GraphicsCommandList* bcnComputeCmdList = nullptr;
        ID3D12Fence* bcnComputeFence = nullptr;
        HANDLE bcnComputeFenceEvent = nullptr;
        U64 bcnComputeFenceValue = 0u;
        U64 bcnComputeSlotFenceValues[3] = {};
        bool bcnComputeCmdListOpen = false;
        bool bcnComputeInitFailed = false;

        ID3D12RootSignature* bcnRootSig = nullptr;
        ID3D12PipelineState* bcnUnpackMip0Pso = nullptr;
        ID3D12PipelineState* bcnDownsampleMipPso = nullptr;
        ID3D12PipelineState* bcnEncodeBc1Pso = nullptr;
        ID3D12PipelineState* bcnEncodeBc3Pso = nullptr;
        ID3D12PipelineState* bcnEncodeBc5Pso = nullptr;
        ID3D12PipelineState* bcnEncodeBc7Pso = nullptr;

        ID3D12DescriptorHeap* bcnLastBoundSrvHeap = nullptr;

        ID3D12Resource* bcnRawUploadRing[3] = {};
        void* bcnRawUploadMapped[3] = {};
        U32 bcnRawUploadCapBytes[3] = {};
        ID3D12Resource* bcnRawUploadBoundRes[3] = {};

        ID3D12Resource* bcnMipScratchDefault = nullptr;
        U32 bcnMipScratchCapBytes = 0u;
        ID3D12Resource* bcnCompressedBlockDefault = nullptr;
        U32 bcnCompressedBlockCapBytes = 0u;
        // R116 + R125 (Granskning 3.7): Track both last submit frame and steady_clock timestamp so
        // the 96 MiB GPU BCn scratch pool only reclaims after true wall-clock idleness (>= 30 s)
        // instead of 5 s at 240 FPS.
        U64 bcnLastSubmitFrame = 0u;
        std::chrono::steady_clock::time_point bcnLastSubmitTime{};
        std::atomic<U64> bcnPoolIdleReclaimsTotal{0u};

        ID3D12Resource* bcnReadbackRing[3] = {};
        U32 bcnReadbackCapBytes[3] = {};

        std::atomic<U64> gpuBcnEncodedTotal{0u};
        std::atomic<U64> gpuBcnBc7EncodedTotal{0u};
        std::atomic<U64> gpuBcnDiskQueuedTotal{0u};

        // 8. Phase 11 Domain 1: SM 6.6 Bindless Scene + Two-Stage Prefix-Sum ExecuteIndirect + DXR InstanceMeta
        bool bindlessHardwareChecked = false;
        bool bindlessHardwareSupported = false;
        bool bindlessPipelineInitFailed = false;
        bool indirectPipelineInitFailed = false;
        ID3D12Device* bindlessCheckedDevice = nullptr;

        ID3D12DescriptorHeap* bindlessSamplerHeap = nullptr;
        ID3D12RootSignature* bindlessSceneRootSig = nullptr;
        ID3D12CommandSignature* bindlessIndirectCmdSig = nullptr;

        DXGI_FORMAT builtBindlessWorldRtvFormat = DXGI_FORMAT_UNKNOWN;
        bool builtBindlessReverseZ = false;
        bool builtBindlessAuthoredMask = false;
        bool builtBindlessEmissiveRgb = false;
        bool builtBindlessCapturedIbl = false;
        bool builtBindlessRoleUv = false;
        bool builtBindlessGeometricAlpha = false;
        bool builtBindlessAlphaSidedness = false;
        bool builtBindlessRiggedGeometricAlpha = false;
        bool opaqueBackCullActive = false;

        ID3D12PipelineState* bindlessShadowPso = nullptr;
        ID3D12PipelineState* bindlessShadowDoubleSidedPso = nullptr;
        ID3D12PipelineState* bindlessShadowAlphaMaskPso = nullptr;
        ID3D12PipelineState* bindlessPrepassOpaquePso = nullptr;
        ID3D12PipelineState* bindlessPrepassOpaqueDoubleSidedPso = nullptr;
        ID3D12PipelineState* bindlessPrepassMaskPso = nullptr;
        ID3D12PipelineState* bindlessPrepassMaskDoubleSidedPso = nullptr;
        ID3D12PipelineState* bindlessPrepassSnowBlanketPso = nullptr;
        ID3D12PipelineState* bindlessPrepassFurShellPso = nullptr;
        ID3D12PipelineState* bindlessLitOpaqueZeroWritePso[4] = {};
        ID3D12PipelineState* bindlessLitOpaqueZeroWriteDoubleSidedPso[4] = {};
        ID3D12PipelineState* bindlessLitMeshFallbackPso = nullptr;
        ID3D12PipelineState* bindlessLitMeshFallbackDoubleSidedPso = nullptr;
        ID3D12PipelineState* bindlessAlphaMaskZeroWritePso = nullptr;
        ID3D12PipelineState* bindlessAlphaMaskZeroWriteDoubleSidedPso = nullptr;
        ID3D12PipelineState* bindlessAlphaMaskDepthWritePso = nullptr;
        ID3D12PipelineState* bindlessAlphaMaskDepthWriteDoubleSidedPso = nullptr;
        ID3D12PipelineState* bindlessPlanarMirrorOpaquePso = nullptr;
        ID3D12PipelineState* bindlessPlanarMirrorAlphaMaskPso = nullptr;
        ID3D12PipelineState* bindlessSkyPso = nullptr;
        ID3D12PipelineState* bindlessLitSnowBlanketZeroWritePso = nullptr;
        ID3D12PipelineState* bindlessLitSnowBlanketDepthWritePso = nullptr;
        ID3D12PipelineState* bindlessLitFurShellZeroWritePso = nullptr;
        ID3D12PipelineState* bindlessLitFurShellDepthWritePso = nullptr;
        ID3D12PipelineState* bindlessWaterPso = nullptr;
        ID3D12PipelineState* bindlessRiggedAlphaCorePso = nullptr;
        ID3D12PipelineState* bindlessRiggedAlphaFringePso = nullptr;
        ID3D12PipelineState* bindlessAlphaPso = nullptr;
        ID3D12PipelineState* bindlessAlphaUnlitPso = nullptr;
        ID3D12PipelineState* bindlessAlphaUnlitBackCullPso = nullptr;
        ID3D12PipelineState* bindlessAlphaUnlitAddSrcAlphaPso = nullptr;
        ID3D12PipelineState* bindlessAlphaUnlitAddOneOnePso = nullptr;
        ID3D12PipelineState* bindlessAlphaLegacyWorldPso = nullptr;
        ID3D12PipelineState* bindlessAlphaLegacyWorldBackCullPso = nullptr;
        ID3D12PipelineState* bindlessAlphaPbrWorldPso = nullptr;
        ID3D12PipelineState* bindlessAlphaPbrWorldBackCullPso = nullptr;
        ID3D12PipelineState* bindlessFurShellAlphaPso = nullptr;
        ID3D12PipelineState* bindlessMirrorGlassAlphaPso = nullptr;
        ID3D12PipelineState* bindlessAlphaDepthPrepassPso = nullptr;
        ID3D12PipelineState* bindlessPbrGeometricAlphaPso = nullptr;
        ID3D12PipelineState* bindlessPbrAlphaBackCullPso = nullptr;
        ID3D12PipelineState* bindlessRiggedPbrGeometricAlphaPso = nullptr;
        ID3D12PipelineState* bindlessWboitPso = nullptr;
        ID3D12PipelineState* bindlessRiggedPpllPso = nullptr;
        ID3D12PipelineState* bindlessRiggedFurShellPpllPso = nullptr;

        ID3D12RootSignature* indirectCullRootSig = nullptr;
        ID3D12PipelineState* indirectClassifyStage1Pso = nullptr;
        ID3D12PipelineState* indirectClassifyStage2Pso = nullptr;
        ID3D12PipelineState* indirectBucketPrefixScanPso = nullptr;
        ID3D12PipelineState* indirectEmitOrderedPso = nullptr;

        ID3D12Resource* bindlessPassCbUpload[3] = {};
        void* bindlessPassCbMapped[3] = {};
        U32 bindlessPassCbCapBytes[3] = {};
        // Fas 3: Lazily allocated per-frame GPU comb buffer (SRV kDirectNativeFurCombSrvSlot) & collapsed IB
        ID3D12Resource* furCombUpload[3] = {};
        void* furCombMapped[3] = {};
        U32 furCombCapBytes[3] = {};
        ID3D12Resource* furCombBoundSrvBuf[3] = {};
        U32 furCombBoundSrvElems[3] = {};
        ID3D12DescriptorHeap* furCombBoundSrvHeap[3] = {};
        ID3D12Resource* furCollapsedIbUpload[3] = {};
        void* furCollapsedIbMapped[3] = {};
        U32 furCollapsedIbCapBytes[3] = {};

        ID3D12Resource* gpuDrawPacketUpload[3] = {};
        void* gpuDrawPacketUploadMapped[3] = {};
        U32 gpuDrawPacketUploadCapBytes[3] = {};
        ID3D12Resource* staticCsmIndirectUpload[3] = {};
        void* staticCsmIndirectUploadMapped[3] = {};
        U32 staticCsmIndirectUploadCapBytes[3] = {};
        ID3D12Resource* gpuDrawPacketDefault = nullptr;
        U32 gpuDrawPacketDefaultCapBytes = 0u;
        bool gpuDrawPacketDefaultInSrvState = false;

        ID3D12Resource* gpuCullBoundsUpload[3] = {};
        void* gpuCullBoundsUploadMapped[3] = {};
        U32 gpuCullBoundsUploadCapBytes[3] = {};
        ID3D12Resource* gpuCullBoundsDefault = nullptr;
        U32 gpuCullBoundsDefaultCapBytes = 0u;
        bool gpuCullBoundsDefaultInSrvState = false;

        // Wave W7: Persistent GPU Scene buffers, triple-buffered dirty scatter upload rings, and scatter PSO.
        ID3D12RootSignature* scatterSceneRootSig = nullptr;
        ID3D12PipelineState* scatterScenePso = nullptr;
        bool scatterPipelineInitFailed = false;
        ID3D12Resource* gpuSceneDrawPacketsDefault = nullptr;
        U32 gpuSceneDrawPacketsCapSlots = 0u;
        bool gpuSceneDrawPacketsInSrvState = false;
        ID3D12Resource* gpuSceneCullBoundsDefault = nullptr;
        U32 gpuSceneCullBoundsCapSlots = 0u;
        bool gpuSceneCullBoundsInSrvState = false;
        ID3D12Resource* gpuSceneLodTableDefault = nullptr;
        U32 gpuSceneLodTableCapSlots = 0u;
        bool gpuSceneLodTableInSrvState = false;
        ID3D12Resource* gpuSceneDirtyPktUpload[3] = {};
        void* gpuSceneDirtyPktMapped[3] = {};
        U32 gpuSceneDirtyPktCapBytes[3] = {};
        ID3D12Resource* gpuSceneDirtyBoundsUpload[3] = {};
        void* gpuSceneDirtyBoundsMapped[3] = {};
        U32 gpuSceneDirtyBoundsCapBytes[3] = {};
        ID3D12Resource* gpuSceneDirtyLodUpload[3] = {};
        void* gpuSceneDirtyLodMapped[3] = {};
        U32 gpuSceneDirtyLodCapBytes[3] = {};
        ID3D12Resource* gpuSceneOrderedSlotsUpload[3] = {};
        void* gpuSceneOrderedSlotsMapped[3] = {};
        U32 gpuSceneOrderedSlotsCapBytes[3] = {};
        firedodo_d3d12_gpu_scene::FiredodoPersistentSceneSlotAllocator persistentSceneAllocator{};
        U32 lastPersistentDirtyPackets = 0u;
        U32 lastPersistentDirtyBounds = 0u;
        U32 lastPersistentDirtyLods = 0u;
        U64 lastPersistentDirtyBytes = 0u;

        ID3D12Resource* indirectVisFlagsDefault[2] = {};
        U32 indirectVisFlagsCapDraws = 0u;
        bool indirectVisFlagsInSrvState[2] = {};

        ID3D12Resource* indirectGroupCountsDefault = nullptr;
        ID3D12Resource* indirectGroupOffsetsDefault = nullptr;
        U32 indirectGroupCapGroups = 0u;
        bool indirectGroupCountsInSrvState = false;
        bool indirectGroupOffsetsInSrvState = false;

        ID3D12Resource* indirectBucketCountsDefault = nullptr;
        bool indirectBucketCountsInArgState = false;

        ID3D12Resource* indirectArgsDefault = nullptr;
        U32 indirectArgsMaxDrawsPerBucket = 0u;
        bool indirectArgsInArgState = false;

        bool prevHiZPyramidValid = false;
        ID3D12Resource* indirectBoundHiZPyramid = nullptr;

        ID3D12Resource* dxrInstanceMetaUpload[3] = {};
        void* dxrInstanceMetaMapped[3] = {};
        U32 dxrInstanceMetaCapBytes[3] = {};
        U32 dxrInstanceCountSlot[3] = {};
        std::array<float, 16> dxrSlotInvViewProj[3] = {};
        std::array<float, 16> dxrSlotViewProj[3] = {};

        std::atomic<U32> phase11BindlessActive{0u};
        std::atomic<U32> phase11IndirectActive{0u};
        std::atomic<U32> phase11IndirectBucketsDrawn{0u};

        // 9. Wave 1A: Ring-Buffered DLSS MipLODBias Samplers + GPU Multi-Angle Avatar Impostor Atlas
        std::array<float, 3> bindlessSamplerBankMipBias{0.0f, 0.0f, 0.0f};
        std::atomic<float> activeDlssMipBias{0.0f};
        std::atomic<U32> activeSamplerBankIndex{0u};
        std::atomic<U64> activeSamplerBankGpuHandlePtr{0u};

        ID3D12Resource* impostorAlbedoAtlasD3D12 = nullptr;
        ID3D12Resource* impostorNormalAtlasD3D12 = nullptr;
        std::array<ID3D12Heap*, kFiredodoAvatarImpostorAtlasSlices> impostorAlbedoSliceHeaps{};
        std::array<ID3D12Heap*, kFiredodoAvatarImpostorAtlasSlices> impostorNormalSliceHeaps{};
        firedodo_d3d12_tiled_impostor_atlas::TiledImpostorSliceLayout impostorAtlasAlbedoLayout{};
        firedodo_d3d12_tiled_impostor_atlas::TiledImpostorSliceLayout impostorAtlasNormalLayout{};
        ID3D12Fence* reservedTileMapSyncFence = nullptr;
        U64 reservedTileMapSyncFenceValue = 0u;
        ID3D12Resource* impostorBakeScratchAlbedoD3D12 = nullptr;
        ID3D12Resource* impostorBakeScratchNormalD3D12 = nullptr;
        ID3D12Resource* impostorBakeDepthD3D12 = nullptr;
        ID3D12DescriptorHeap* impostorBakeRtvHeap = nullptr;
        ID3D12DescriptorHeap* impostorBakeDsvHeap = nullptr;
        U32 impostorBakeRtvStride = 0u;
        U32 impostorAtlasAllocatedSlices = 0u;
        U64 impostorAtlasGrowFailBackoffUntilFrame = 0u;
        U64 impostorAtlasGrowFailLastLogFrame = 0u;
        bool impostorAtlasIsTiled = false;
        bool impostorAtlasInSrvState = false;
        bool impostorAtlasSrvsBound = false;
        bool impostorPsoInitFailed = false;

        ID3D12PipelineState* impostorBakePso = nullptr;
        ID3D12PipelineState* impostorBakeSoftAlphaPso = nullptr;
        ID3D12PipelineState* impostorBillboardShadowPso = nullptr;
        ID3D12PipelineState* impostorBillboardPrepassPso = nullptr;
        ID3D12PipelineState* impostorBillboardLitZeroWritePso = nullptr;
        ID3D12PipelineState* impostorBillboardLitDepthWritePso = nullptr;

        ID3D12Resource* impostorBakePacketUpload[3] = {};
        void* impostorBakePacketMapped[3] = {};
        U32 impostorBakePacketCapBytes[3] = {};
        ID3D12Resource* impostorBakePassCbUpload[3] = {};
        void* impostorBakePassCbMapped[3] = {};
        U32 impostorBakePassCbCapBytes[3] = {};
        ID3D12Resource* impostorBakeDynVbUpload[3] = {};
        void* impostorBakeDynVbMapped[3] = {};
        U32 impostorBakeDynVbCapBytes[3] = {};
        ID3D12Resource* impostorBakeDynIbUpload[3] = {};
        void* impostorBakeDynIbMapped[3] = {};
        U32 impostorBakeDynIbCapBytes[3] = {};
        ID3D12Resource* impostorBillboardInstUpload[3] = {};
        void* impostorBillboardInstMapped[3] = {};
        U32 impostorBillboardInstCapBytes[3] = {};

        std::atomic<U64> impostorBakesCompletedTotal{0u};
        std::atomic<U32> impostorBakesLastFrame{0u};
        std::atomic<U32> impostorSoftAlphaDrawsBakedLastFrame{0u};
        std::atomic<U64> impostorSoftAlphaDrawsBakedTotal{0u};
        std::atomic<U32> impostorBillboardsDrawnLastFrame{0u};
        std::atomic<U32> impostorShadowBillboardsDrawnLastFrame{0u};
        std::atomic<U32> uiReversePainterDemotionsLastFrame{0u};
        std::atomic<U64> uiReversePainterDemotionsTotal{0u};

        // 10. Wave 2B: World Visuals (Punctual Lights, Additive Alpha, Terrain Splatting, Water Refraction/Exclusion, 4-Cascade CSM, Multi-Probe & Planar Hero Mirror)
        ID3D12Resource* punctualLightsUpload[3] = {};
        void* punctualLightsMapped[3] = {};
        U32 punctualLightsCapBytes[3] = {};

        ID3D12Resource* terrainRegionsUpload[3] = {};
        void* terrainRegionsMapped[3] = {};
        U32 terrainRegionsCapBytes[3] = {};

        ID3D12Resource* waterExclusionVbUpload[3] = {};
        void* waterExclusionVbMapped[3] = {};
        U32 waterExclusionVbCapBytes[3] = {};
        ID3D12Resource* waterExclusionIbUpload[3] = {};
        void* waterExclusionIbMapped[3] = {};
        U32 waterExclusionIbCapBytes[3] = {};

        ID3D12PipelineState* bindlessAlphaAdditiveSrcAlphaPso = nullptr;
        ID3D12PipelineState* bindlessAlphaAdditiveOneOnePso = nullptr;
        ID3D12PipelineState* bindlessAlphaModulatePso = nullptr;

        ID3D12PipelineState* fallbackAlphaAdditiveSrcAlphaPso = nullptr;
        ID3D12PipelineState* fallbackAlphaAdditiveOneOnePso = nullptr;
        ID3D12PipelineState* fallbackAlphaModulatePso = nullptr;

        ID3D12Resource* waterPreAlphaHdrD3D12 = nullptr;
        ID3D12Resource* waterExclusionMaskD3D12 = nullptr;
        ID3D12DescriptorHeap* waterExclusionRtvHeap = nullptr;
        ID3D12DescriptorHeap* waterOpaqueShoreDepthDsvHeap = nullptr;
        ID3D12Resource* alphaOpticalDepthD3D12 = nullptr;
        ID3D12Resource* rasterDiffAmbD3D12 = nullptr;
        ID3D12Resource* rasterSpecIblD3D12 = nullptr;
        ID3D12Resource* waterRtSurfD3D12 = nullptr;
        ID3D12Resource* waterRtPrevReflD3D12 = nullptr;
        ID3D12Resource* waterRtHalfReflD3D12 = nullptr;
        ID3D12DescriptorHeap* phase2ClearCpuHeap = nullptr;
        U32 phase2TargetsWidth = 0u;
        U32 phase2TargetsHeight = 0u;
        U32 waterRtHalfWidth = 0u;
        U32 waterRtHalfHeight = 0u;
        bool alphaOpticalDepthValidThisFrame = false;
        bool indirectSplitValidThisFrame = false;
        bool ptReplaceIndirectActiveThisFrame = false;
        bool waterRtTargetsValidThisFrame = false;
        bool waterRtDrawnThisFrame = false;
        ID3D12PipelineState* waterExclusionPso = nullptr;
        U32 waterTargetsWidth = 0u;
        U32 waterTargetsHeight = 0u;
        DXGI_FORMAT waterPreAlphaFormat = DXGI_FORMAT_UNKNOWN;
        bool waterExclusionReverseZ = false;
        bool waterExclusionMaskWasNonZero = false;

        ID3D12Resource* planarMirrorHdrD3D12 = nullptr;
        ID3D12Resource* planarMirrorDepthD3D12 = nullptr;
        ID3D12DescriptorHeap* planarMirrorRtvHeap = nullptr;
        ID3D12DescriptorHeap* planarMirrorDsvHeap = nullptr;
        U32 planarMirrorWidth = 0u;
        U32 planarMirrorHeight = 0u;
        DXGI_FORMAT planarMirrorHdrFormat = DXGI_FORMAT_UNKNOWN;

        ID3D12Resource* projectorShadowDepthD3D12 = nullptr;
        ID3D12DescriptorHeap* projectorShadowDsvHeap = nullptr;
        ID3D12DescriptorHeap* lastBoundProjectorShadowSrvHeap = nullptr;

        std::array<std::shared_ptr<struct CutoverLocalProbeState>, kDirectNativeMaxLocalProbeCubes> multiProbeStates{};
        U32 multiProbeTickCursor = 0u;

        std::atomic<U32> wave2bPunctualLightCountLastFrame{0u};
        std::atomic<U32> wave2bAdditiveAlphaDrawsLastFrame{0u};
        std::atomic<U32> wave2bBloomActiveLastFrame{0u};
        std::atomic<U32> wave2bBloomPassesLastFrame{0u};
        std::atomic<float> wave2bBloomIntensityLastFrame{0.0f};
        std::atomic<U32> wave2bTerrainRegionCountLastFrame{0u};
        std::atomic<U32> wave2bWaterPreAlphaCopiesLastFrame{0u};
        std::atomic<U32> wave2bWaterDepthSrvBoundLastFrame{0u};
        std::atomic<U32> wave2bWaterExclusionDrawsLastFrame{0u};
        std::atomic<U32> wave2bCsmCascadeCountLastFrame{0u};
        std::atomic<U32> wave2bMultiProbeCountLastFrame{0u};
        std::atomic<U32> wave2bPlanarMirrorRenderedLastFrame{0u};
        std::atomic<U64> wave2bBloomPassesTotal{0u};
        std::atomic<U64> wave2bPlanarMirrorPassesTotal{0u};
        std::atomic<U64> wave2bWaterExclusionPassesTotal{0u};

        // 11. Wave 3C: Screen-Space GTAO (8226u), World Depth -> UI Depth Resolve, Rigged/HUD Outlines,
        //              DoF, FXAA 3.11 / SMAA, RTT 3D Previews, Depth/Silent Snapshots & FrameGen V2
        ID3D12Resource* gtaoRawTex = nullptr;
        ID3D12Resource* gtaoOcclusionTex = nullptr;
        ID3D12DescriptorHeap* gtaoRtvHeap = nullptr;
        ID3D12RootSignature* gtaoRootSig = nullptr;
        ID3D12PipelineState* gtaoHorizonPso = nullptr;
        ID3D12PipelineState* gtaoBlurPso = nullptr;
        U32 gtaoWidth = 0u;
        U32 gtaoHeight = 0u;
        U32 gtaoRtvStride = 0u;
        bool gtaoPsoInitFailed = false;

        ID3D12RootSignature* resolveWorldDepthRootSig = nullptr;
        ID3D12PipelineState* resolveWorldDepthStdPso = nullptr;
        ID3D12PipelineState* resolveWorldDepthRevPso = nullptr;
        std::array<ID3D12Resource*, 3> boundResolveWorldDepthTex{nullptr, nullptr, nullptr};
        bool resolveWorldDepthPsoInitFailed = false;

        // R79 (A2): Hardware-Early-Z full-screen sky rotational velocity fill pass (far-plane EQUAL)
        ID3D12RootSignature* skyVelocityRootSig = nullptr;
        ID3D12PipelineState* skyVelocityPso = nullptr;
        bool skyVelocityPsoInitFailed = false;

        ID3D12RootSignature* meshOutlineRootSig = nullptr;
        ID3D12PipelineState* meshOutlineWorldStdPso = nullptr;
        ID3D12PipelineState* meshOutlineWorldRevPso = nullptr;
        ID3D12PipelineState* meshOutlineHudPso = nullptr;
        ID3D12Resource* selectionMeshVbUpload[3] = {};
        void* selectionMeshVbMapped[3] = {};
        U32 selectionMeshVbCapBytes[3] = {};
        ID3D12Resource* selectionMeshIbUpload[3] = {};
        void* selectionMeshIbMapped[3] = {};
        U32 selectionMeshIbCapBytes[3] = {};
        ID3D12Resource* selectionHudVbUpload[3] = {};
        void* selectionHudVbMapped[3] = {};
        U32 selectionHudVbCapBytes[3] = {};
        bool meshOutlinePsoInitFailed = false;

        std::atomic<U32> wave3cGtaoActiveLastFrame{0u};
        std::atomic<float> wave3cGtaoEffectLastFrame{0.0f};
        std::atomic<U32> wave3cDofActiveLastFrame{0u};
        std::atomic<float> wave3cDofFocusDistLastFrame{0.0f};
        std::atomic<float> wave3cDofMaxCoCLastFrame{0.0f};
        std::atomic<U32> wave3cNoPostActiveLastFrame{0u};
        std::atomic<U32> wave3cFsaaModeLastFrame{0u};
        std::atomic<U32> wave3cDlaaActiveLastFrame{0u};
        std::atomic<U32> wave3cUiDepthResolvedLastFrame{0u};
        std::atomic<U32> wave3cUiDepthClearedBeforeHudLastFrame{0u};
        std::atomic<U32> wave3cRiggedOutlineDrawsLastFrame{0u};
        std::atomic<U32> wave3cHudOutlineDrawsLastFrame{0u};
        std::atomic<U32> wave3cDebugAlphaDrawsLastFrame{0u};
        std::atomic<U32> wave3cRtt3DPreviewDrawsLastFrame{0u};
        std::atomic<U64> wave3cGtaoPassesTotal{0u};
        std::atomic<U64> wave3cDofPassesTotal{0u};
        std::atomic<U64> wave3cFxaaSmaaPassesTotal{0u};
        std::atomic<U64> wave3cRtt3DPreviewDrawsTotal{0u};
        std::atomic<U64> wave3cRtt3DSkinnedDrawsTotal{0u};
        std::atomic<U64> wave3cRtt3DGltfPreviewDrawsTotal{0u};
        std::atomic<U64> wave3cDepthSnapshotReadbacksTotal{0u};
        std::atomic<U64> wave3cSuppressedSwapChainPresentsTotal{0u};
        std::atomic<U64> wave3cSwapChainPresentsDuringSuppressedTotal{0u};

        // 12. Wave 8 Q4/Q5: Forward+ 16x9x24 Clustered Punctual Lights & Specular AA
        ID3D12RootSignature* clusterBuildRootSig = nullptr;
        ID3D12PipelineState* clusterBuildPso = nullptr;
        bool clusterPsoInitFailed = false;
        ID3D12Resource* clusterGridDefault[3] = {};
        ID3D12Resource* clusterIndexDefault[3] = {};
        ID3D12Resource* clusterStatsDefault[3] = {};
        ID3D12Resource* clusterStatsZeroUpload = nullptr;
        ID3D12Resource* clusterStatsReadback[3] = {};
        std::array<D3D12_RESOURCE_STATES, 3> clusterDataState{
            D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_COMMON};
        std::array<D3D12_RESOURCE_STATES, 3> clusterStatsState{
            D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_COMMON};
        std::array<U64, 3> clusterStatsSlotFenceValues{};
        std::atomic<U32> wave3cClusteredActiveLastFrame{0u};
        std::atomic<U32> wave3cSpecularAaActiveLastFrame{0u};
        std::atomic<U32> wave3cClusterNonEmptyLastFrame{0u};
        std::atomic<U32> wave3cClusterTotalRefsLastFrame{0u};
        std::atomic<U32> wave3cClusterMaxPerClusterLastFrame{0u};

        // 13. Fas 1 (Wave T): Dedicated Async Scene Compute Queue & Split Synchronization
        ID3D12Device* sceneComputeDevice = nullptr;
        ID3D12CommandQueue* sceneComputeQueue = nullptr;
        ID3D12CommandAllocator* sceneComputeCmdAlloc[3] = {};
        ID3D12GraphicsCommandList* sceneComputeCmdList = nullptr;
        U64 sceneComputeSlotFenceValues[3] = {};
        bool sceneComputeCmdListOpen = false;
        ID3D12CommandAllocator* sceneComputeEpilogueCmdAlloc[3] = {};
        ID3D12GraphicsCommandList* sceneComputeEpilogueCmdList = nullptr;
        U64 sceneComputeEpilogueSlotFenceValues[3] = {};
        bool sceneComputeEpilogueCmdListOpen = false;
        ID3D12Fence* sceneComputeFence = nullptr;
        HANDLE sceneComputeFenceEvent = nullptr;
        U64 sceneComputeFenceValue = 0u;
        bool sceneComputeInitFailed = false;
        ID3D12Fence* directToComputeFence = nullptr;
        U64 directToComputeFenceValue = 0u;
        // Paket A (ARCH C10): scene compute queue GPU timestamps (0/1=preGfx, 2/3=epilogue) & clock calibration
        static constexpr U32 kSceneComputeTsSlotsPerFrame = 4u;
        ID3D12QueryHeap* sceneComputeTsQueryHeap = nullptr;
        ID3D12Resource* sceneComputeTsReadback = nullptr;
        U64 sceneComputeTsFreq = 0u;
        U8 sceneComputeTsValidMask[3] = {0u, 0u, 0u};
        firedodo_d3d12_caps::QueueClockCalibration sceneComputeClockCal{};

        // Stage B DIRECT epilogue command list (distinct from Stage A & dxrPrePost allocators)
        ID3D12CommandAllocator* asyncEpilogueDirectBAlloc[3] = {};
        ID3D12GraphicsCommandList* asyncEpilogueDirectBList = nullptr;

        // True Async Compute overlap: independent DIRECT UI layer command list (distinct from Stage A / Stage B)
        ID3D12CommandAllocator* uiOverlapDirectAlloc[3] = {};
        ID3D12GraphicsCommandList* uiOverlapDirectList = nullptr;

        // Cross-queue buffer COMMON-handoff tracking for SkinnedOutputArena
        bool skinnedCurrInCommon = true;
        bool skinnedPrevInCommon = true;

        struct DeferredAsyncTexToSrvBarrier
        {
            U32 wi = 0u;
            ID3D12Resource* resource = nullptr;
            U64 fenceVal = 0u;
            bool isBcn = false;
        };
        std::vector<DeferredAsyncTexToSrvBarrier> deferredAsyncTexToSrvBarriers;

        // 14. Fas 2 (Wave U): GPU-Driven Alpha/Water ExecuteIndirect + Distant VRS / Two-Pass Trim
        ID3D12Resource* alphaIndirectArgsUpload[3] = {};
        void* alphaIndirectArgsUploadMapped[3] = {};
        U32 alphaIndirectArgsUploadCapBytes[3] = {};
        ID3D12Resource* alphaIndirectArgsDefault = nullptr;
        U32 alphaIndirectArgsDefaultCapBytes = 0u;
        bool vrsSupportChecked = false;
        bool vrsSupported = false;
        ID3D12Device* vrsCheckedDevice = nullptr;

        // 15. Wave W8: RenderGraph DAG, D3D12 Enhanced Barriers & Transient Placed-Heap Aliasing
        bool enhancedBarriersChecked = false;
        bool enhancedBarriersSupported = false;
        ID3D12Device* enhancedBarriersCheckedDevice = nullptr;
        firedodo_d3d12_render_graph::FiredodoTransientHeapPool directTransientPool{};
        firedodo_d3d12_render_graph::FiredodoTransientHeapPool epilogueComputeTransientPool{};
        firedodo_d3d12_render_graph::FiredodoRenderGraph frameRenderGraph{};
        firedodo_d3d12_render_graph::FiredodoRenderGraph epilogueComputeRenderGraph{};
        bool gtaoOcclusionInCommon = true;

        // 16. Wave W9a (Streaming v2): GPU Mip-Usage Feedback (96 KB buffer + 3-slot non-blocking readback ring)
        ID3D12Resource* mipFeedbackBuf = nullptr;
        ID3D12Resource* mipFeedbackClearUpload = nullptr;
        ID3D12Resource* mipFeedbackReadback[3] = {};
        U64 mipFeedbackFenceValue[3] = {};
        ID3D12DescriptorHeap* mipFeedbackBoundSrvHeap = nullptr;
        bool mipFeedbackInitFailed = false;
    };

    DirectNativeNextGenState& nextGenState() noexcept;

    inline D3D12_CPU_DESCRIPTOR_HANDLE unifiedSvCpuHandle(
        ID3D12DescriptorHeap* unifiedSrvHeap,
        U32 descriptorSize,
        U32 frameSlot,
        U32 subBase,
        U32 localOffset = 0u) noexcept
    {
        D3D12_CPU_DESCRIPTOR_HANDLE h = unifiedSrvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(unifiedSvSlotIndex(frameSlot, subBase, localOffset)) * descriptorSize;
        return h;
    }

    inline D3D12_GPU_DESCRIPTOR_HANDLE unifiedSvGpuHandle(
        ID3D12DescriptorHeap* unifiedSrvHeap,
        U32 descriptorSize,
        U32 frameSlot,
        U32 subBase,
        U32 localOffset = 0u) noexcept
    {
        D3D12_GPU_DESCRIPTOR_HANDLE h = unifiedSrvHeap->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<UINT64>(unifiedSvSlotIndex(frameSlot, subBase, localOffset)) * descriptorSize;
        return h;
    }

    struct RgDeferReleaseCtx
    {
        FiredodoD3D12NativeCutoverState* st = nullptr;
        U64 retireFence = 0u;
    };

    inline void rgDeferReleaseToQueue(void* rawCtx, IUnknown* obj, std::uint64_t bytes) noexcept
    {
        if (!obj)
        {
            return;
        }
        auto* ctx = static_cast<RgDeferReleaseCtx*>(rawCtx);
        if (ctx && ctx->st && ctx->st->directPresentDevice && ctx->st->directPresentFence)
        {
            try
            {
                ctx->st->deferredReleaseQueue.push_back({obj, ctx->retireFence, bytes});
                return;
            }
            catch (...)
            {
            }
        }
        obj->Release();
    }

    struct GpuMipFeedbackTable
    {
        std::array<std::atomic<std::uint8_t>, kDirectNativeWorldTexSlotCount> minMip{};
        std::array<std::atomic<std::uint8_t>, kDirectNativeWorldTexSlotCount> hasSemiAlpha{};
        std::atomic<U64> harvestCount{0u};
        std::atomic<U64> lastHarvestFrame{0u};

        GpuMipFeedbackTable() noexcept
        {
            resetAll();
        }

        void resetAll() noexcept
        {
            for (auto& entry : minMip)
            {
                entry.store(0xFFu, std::memory_order_relaxed);
            }
            for (auto& entry : hasSemiAlpha)
            {
                entry.store(0u, std::memory_order_relaxed);
            }
        }
    };

    GpuMipFeedbackTable& gpuMipFeedbackTable() noexcept;

    inline D3D12_CPU_DESCRIPTOR_HANDLE nextGenSvCpuHandle(
        const DirectNativeNextGenState& ng, U32 slot, U32 localOffset) noexcept
    {
        (void)ng;
        const auto& st = nativeCutoverState();
        if (!st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u) return {};
        return unifiedSvCpuHandle(
            st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slot, kUnifiedSkinHiZBase, localOffset);
    }

    inline D3D12_GPU_DESCRIPTOR_HANDLE nextGenSvGpuHandle(
        const DirectNativeNextGenState& ng, U32 slot, U32 localOffset) noexcept
    {
        (void)ng;
        const auto& st = nativeCutoverState();
        if (!st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u) return {};
        return unifiedSvGpuHandle(
            st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slot, kUnifiedSkinHiZBase, localOffset);
    }

    typedef HRESULT (WINAPI * PFN_WaveCD3D12SerializeRootSignature)(
        const D3D12_ROOT_SIGNATURE_DESC*,
        D3D_ROOT_SIGNATURE_VERSION,
        ID3DBlob**,
        ID3DBlob**);

    inline PFN_WaveCD3D12SerializeRootSignature resolveWaveCSerializeRootSigFn() noexcept
    {
        return &firedodo_d3d12_root_sig::serializeRootSignature1_1Adapter;
    }

    struct D3D12ScopedPixEvent
    {
        ID3D12GraphicsCommandList* cmdList = nullptr;
        D3D12ScopedPixEvent(ID3D12GraphicsCommandList* list, const wchar_t* label) noexcept
            : cmdList(list)
        {
            if (cmdList && label)
            {
                const UINT byteCount = static_cast<UINT>((std::wcslen(label) + 1u) * sizeof(wchar_t));
                cmdList->BeginEvent(0u, label, byteCount);
            }
        }
        ~D3D12ScopedPixEvent() noexcept
        {
            if (cmdList)
            {
                cmdList->EndEvent();
            }
        }
    };

    struct CutoverScenePacketSlot
    {
        bool active = false;
        bool hasSkinPacket = false;

        decltype(FiredodoD3D12NativeCutoverState::sceneVertices) sceneVertices;
        decltype(FiredodoD3D12NativeCutoverState::sceneIndices) sceneIndices;
        decltype(FiredodoD3D12NativeCutoverState::sceneDraws) sceneDraws;
        std::vector<firedodo_d3d12_gpu_scene::FiredodoCpuDrawPersistentMeta> drawPersistentMeta;
        float volumeLodFactor = 1.0f;
        decltype(FiredodoD3D12NativeCutoverState::pickableObjects) pickableObjects;
        decltype(FiredodoD3D12NativeCutoverState::sceneTextureKeyPacket) sceneTextureKeyPacket{};
        decltype(FiredodoD3D12NativeCutoverState::scenePbrRoleUvPairs) scenePbrRoleUvPairs;

        decltype(FiredodoD3D12NativeCutoverState::impostorBakeVertices) impostorBakeVertices;
        decltype(FiredodoD3D12NativeCutoverState::impostorBakeIndices) impostorBakeIndices;
        decltype(FiredodoD3D12NativeCutoverState::impostorBakeDraws) impostorBakeDraws;
        decltype(FiredodoD3D12NativeCutoverState::impostorBakeJobs) impostorBakeJobs;
        decltype(FiredodoD3D12NativeCutoverState::impostorBillboards) impostorBillboards;
        decltype(FiredodoD3D12NativeCutoverState::proxyMaterialDraws) proxyMaterialDraws;
        bool proxyMaterialDrawsAnyTexMatrix = false;

        decltype(FiredodoD3D12NativeCutoverState::waterExclusionVertices) waterExclusionVertices;
        decltype(FiredodoD3D12NativeCutoverState::waterExclusionIndices) waterExclusionIndices;
        decltype(FiredodoD3D12NativeCutoverState::waterExclusionDraws) waterExclusionDraws;

        decltype(FiredodoD3D12NativeCutoverState::selectionOutlineVertices) selectionOutlineVertices;
        decltype(FiredodoD3D12NativeCutoverState::selectionFaceOverlay) selectionFaceOverlay{};
        decltype(FiredodoD3D12NativeCutoverState::selectionOutlines) selectionOutlines;
        decltype(FiredodoD3D12NativeCutoverState::selectionOutlineMeshVertices) selectionOutlineMeshVertices;
        decltype(FiredodoD3D12NativeCutoverState::selectionOutlineMeshIndices) selectionOutlineMeshIndices;
        decltype(FiredodoD3D12NativeCutoverState::selectionOutlineHudVertices) selectionOutlineHudVertices;
        U64 selectionOutlineSourceTriangles = 0u;
        U32 selectionMoveHandleTriangles = 0u;
        U32 selectionRotateHandleTriangles = 0u;
        U32 selectionScaleHandleTriangles = 0u;

        decltype(FiredodoD3D12NativeCutoverState::punctualLights) punctualLights;
        std::array<U32, kFiredodoPunctualLightMaskWords> punctualLightSlotChangedMask{};
        decltype(FiredodoD3D12NativeCutoverState::terrainRegions) terrainRegions;
        decltype(FiredodoD3D12NativeCutoverState::regionWaterEntries) regionWaterEntries;
        U32 projectorShadowCount = 0u;
        decltype(FiredodoD3D12NativeCutoverState::projectorShadowSphereCamRel) projectorShadowSphereCamRel{};
        decltype(FiredodoD3D12NativeCutoverState::projectorShadowViewProj) projectorShadowViewProj{};

        decltype(FiredodoD3D12NativeCutoverState::viewMatrix) viewMatrix{};
        decltype(FiredodoD3D12NativeCutoverState::projMatrix) projMatrix{};
        decltype(FiredodoD3D12NativeCutoverState::viewProjMatrix) viewProjMatrix{};
        decltype(FiredodoD3D12NativeCutoverState::invViewProjMatrix) invViewProjMatrix{};
        decltype(FiredodoD3D12NativeCutoverState::cameraOrigin) cameraOrigin{};
        decltype(FiredodoD3D12NativeCutoverState::sunDirection) sunDirection{};
        decltype(FiredodoD3D12NativeCutoverState::jitterPixels) jitterPixels{};

        decltype(FiredodoD3D12NativeCutoverState::eepSkyParams) eepSkyParams{};
        bool eepSkyParamsReady = false;
        decltype(FiredodoD3D12NativeCutoverState::eepSunColorAndIntensity) eepSunColorAndIntensity{};
        decltype(FiredodoD3D12NativeCutoverState::eepAmbientColorAndProbeAmb) eepAmbientColorAndProbeAmb{};
        decltype(FiredodoD3D12NativeCutoverState::eepSkyZenithAndMoon) eepSkyZenithAndMoon{};
        decltype(FiredodoD3D12NativeCutoverState::eepSkyHorizonAndHaze) eepSkyHorizonAndHaze{};
        decltype(FiredodoD3D12NativeCutoverState::eepCloudColorAndDensity) eepCloudColorAndDensity{};
        decltype(FiredodoD3D12NativeCutoverState::eepWaterFogColorAndDensity) eepWaterFogColorAndDensity{};

        decltype(FiredodoD3D12NativeCutoverState::pbrSkyLighting) pbrSkyLighting{};
        U64 pbrSkyLightingFrame = 0u;
        bool pbrSkyLightingReady = false;
        firedodo_weather::WeatherDaylight weatherDaylight{};
        float waterHeight = 20.0f;
        SeaSurfaceFrame seaSurface{};
        bool cameraInsideWaterExclusion = false;
        bool planarMirrorActive = false;
        decltype(FiredodoD3D12NativeCutoverState::planarMirrorViewProj) planarMirrorViewProj{};
        decltype(FiredodoD3D12NativeCutoverState::planarMirrorPlaneWorld) planarMirrorPlaneWorld{};
        float planarMirrorIntensity = 1.0f;
        decltype(FiredodoD3D12NativeCutoverState::csmViewProj) csmViewProj{};
        decltype(FiredodoD3D12NativeCutoverState::csmSplits) csmSplits{};
        U32 cloudNoiseTexSlot = 0u;
        U32 sunTexSlot = 0u;
        U32 moonTexSlot = 0u;
        decltype(FiredodoD3D12NativeCutoverState::cloudScrollXY) cloudScrollXY{};
        decltype(FiredodoD3D12NativeCutoverState::cloudScaleCoverageDensity) cloudScaleCoverageDensity{};
        decltype(FiredodoD3D12NativeCutoverState::cloudColorRGB) cloudColorRGB{};
        decltype(FiredodoD3D12NativeCutoverState::moonDirection) moonDirection{};
        decltype(FiredodoD3D12NativeCutoverState::moonPhaseAndBrightness) moonPhaseAndBrightness{};
        decltype(FiredodoD3D12NativeCutoverState::starBrightnessAndTime) starBrightnessAndTime{};
        decltype(FiredodoD3D12NativeCutoverState::sunBillboardUpAndScale) sunBillboardUpAndScale{};
        decltype(FiredodoD3D12NativeCutoverState::moonBillboardUpAndScale) moonBillboardUpAndScale{};
        float timeSeconds = -1.0f;
        U64 frameIndex = 0u;
        U32 localProbeCount = 0u;
        decltype(FiredodoD3D12NativeCutoverState::localProbePosAndRadius) localProbePosAndRadius{};
        decltype(FiredodoD3D12NativeCutoverState::localProbeExtentsAndAmbiance) localProbeExtentsAndAmbiance{};
        decltype(FiredodoD3D12NativeCutoverState::localProbeKeys) localProbeKeys{};
        decltype(FiredodoD3D12NativeCutoverState::localProbeInvQuat) localProbeInvQuat{{
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}}};
        U64 localProbeSceneRegion = 0u;
        bool gtaoEnabled = false;
        float ssaoFactor = 1.0f;
        float ssaoEffect = 0.8f;
        float gtaoRadiusMeters = 1.0f;
        float ssaoMaxScale = 64.0f;
        U32 viewportWidth = 0u;
        U32 viewportHeight = 0u;
        decltype(FiredodoD3D12NativeCutoverState::displayAndExposurePolicy) displayAndExposurePolicy{};
        bool displayAndExposurePolicyReady = false;
        bool noPost = false;
        bool bloomEnabled = false;
        float bloomIntensity = 0.0f;
        float bloomThreshold = 1.0f;
        float bloomKnee = 0.5f;
        U32 bloomIterations = 5u;
        bool dofEnabled = false;
        float dofFocusDistance = 10.0f;
        float dofFNumber = 5.6f;
        float dofFocalLengthMm = 50.0f;
        float dofMaxCoCPixels = 8.0f;
        float dofFovRadians = 1.04719755f;
        U32 fsaaMode = 0u;
        bool debugAlphaActive = false;

        decltype(FiredodoD3D12NativeCutoverState::staticArenaDeltaVertices) staticArenaDeltaVertices;
        decltype(FiredodoD3D12NativeCutoverState::staticArenaDeltaIndices) staticArenaDeltaIndices;
        std::vector<FiredodoRiggedBindCopySpan> staticArenaStagedVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> staticArenaStagedIdxSpans;
        U64 staticArenaStagedSpanGeneration = 0u;
        U64 staticArenaGeneration = 0u;
        U32 staticArenaTotalVerts = 0u;
        U32 staticArenaTotalIndices = 0u;
        bool staticArenaForceShrinkOrReset = false;

        std::vector<GpuSkinJob32> skinJobs;
        std::vector<float> currBonePaletteFloat4;
        std::vector<float> prevBonePaletteFloat4;
        std::vector<float> prevDrawWorldMatrices16f;
        std::vector<GpuRiggedBindVertex64> riggedDeltaBindVerts;
        std::vector<U32> riggedDeltaRiggedIndices;
        std::vector<FiredodoRiggedBindCopySpan> riggedBindVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> riggedIdxSpans;
        U64 stagedSkinPacketSerial = 0u;
        U32 stagedPrevDrawWorldMatrixCount = 0u;
        U64 stagedRiggedGen = 0u;
        U32 stagedTotalBindVerts = 0u;
        U32 stagedTotalRiggedIndices = 0u;
        U32 stagedTotalSkinnedOutputVerts = 0u;

        std::vector<D3D12UiDrawBatch> uiBatches;
        std::vector<D3D12UiVertex> uiVertices;
        std::array<float, 16> uiOrthoMatrix{};
    };

    inline std::array<CutoverScenePacketSlot, 2>& cutoverScenePacketSlots() noexcept
    {
        static std::array<CutoverScenePacketSlot, 2>* const sSlots = new std::array<CutoverScenePacketSlot, 2>();
        return *sSlots;
    }

    inline CutoverScenePacketSlot* activeCutoverScenePacketSlot() noexcept
    {
        if (!tActiveRenderFramePacket || !tActiveRenderFramePacket->opaqueCutoverPayload)
        {
            return nullptr;
        }
        auto* slot = static_cast<CutoverScenePacketSlot*>(tActiveRenderFramePacket->opaqueCutoverPayload);
        return slot->active ? slot : nullptr;
    }

    struct DirectNativeMasterSrvCacheState
    {
        ID3D12Resource* lastBoundLocalProbeRadRes = nullptr;
        U64 lastBoundLocalProbeRadGen = 0u;
        ID3D12Resource* lastBoundLocalProbeIrrRes = nullptr;
        U64 lastBoundLocalProbeIrrGen = 0u;
        bool hasInitializedNullLocalProbeSrvs = false;
        std::array<ID3D12Resource*, kDirectNativeMaxLocalProbeCubes> lastBoundMultiProbeRadRes{};
        std::array<U64, kDirectNativeMaxLocalProbeCubes> lastBoundMultiProbeRadGen{};
        std::array<ID3D12Resource*, kDirectNativeMaxLocalProbeCubes> lastBoundMultiProbeIrrRes{};
        std::array<U64, kDirectNativeMaxLocalProbeCubes> lastBoundMultiProbeIrrGen{};
        bool hasInitializedNullMultiProbeSrvs = false;
        ID3D12DescriptorHeap* lastWave2BFallbackInitMasterHeap = nullptr;
        ID3D12Resource* lastBoundWaterSceneDepth = nullptr;
        ID3D12DescriptorHeap* lastBoundWaterSceneDepthHeap = nullptr;
        ID3D12Resource* lastBoundWaterOpaqueShoreDepth = nullptr;
        ID3D12DescriptorHeap* lastBoundWaterOpaqueShoreDepthHeap = nullptr;
        ID3D12DescriptorHeap* lastBoundWaterTargetsHeap = nullptr;
        ID3D12DescriptorHeap* lastBoundPlanarMirrorHeap = nullptr;
        ID3D12DescriptorHeap* lastBoundGtaoTargetsHeap = nullptr;
        bool nextGenPredicationInPredState = false;
        ID3D12Resource* nextGenBoundDepthSrvRes = nullptr;
    };

    DirectNativeMasterSrvCacheState& masterSrvCacheState() noexcept;

    void firedodoCoreMarkMasterSrvDescriptorDirtyLocked(U32 descIdx) noexcept;
    void firedodoCoreMarkAllMasterSrvSlotsFullSyncLocked() noexcept;
    void firedodoCoreResetAllImpostorSlotEpochs() noexcept;
    bool firedodoCoreIsTransientAliasingEnabled() noexcept;
    bool firedodoCoreActiveIsSnapshot() noexcept;
    bool firedodoCoreActiveIsCubeSnapshot() noexcept;
    const FiredodoRenderSettingsSnapshot& firedodoCoreActiveRenderSettings(
        FiredodoRenderSettingsSnapshot& fallbackStorage) noexcept;
    bool firedodoCoreBindlessSceneTrialEnabled() noexcept;
    bool firedodoCoreExecuteIndirectTrialEnabled() noexcept;
    bool firedodoCoreNativeMainReverseZTrialEnabled() noexcept;
    bool firedodoCorePbrAlphaSidednessTrialEnabled() noexcept;
    bool firedodoCorePbrAuthoredMaskTrialEnabled() noexcept;
    bool firedodoCorePbrBrdfLutTrialEnabled() noexcept;
    bool firedodoCorePbrCapturedIblTrialEnabled() noexcept;
    bool firedodoCorePbrEmissiveRgbTrialEnabled() noexcept;
    bool firedodoCorePbrGeometricAlphaTrialEnabled() noexcept;
    bool firedodoCorePbrRoleUvTrialEnabled() noexcept;
    bool firedodoCorePersistentGpuSceneEnabled() noexcept;
    bool firedodoCoreRiggedPbrGeometricDepthTrialEnabled() noexcept;
    bool firedodoCoreWboitTrialEnabled() noexcept;
    bool firedodoCoreRiggedAlphaWboitEnabled() noexcept;
    bool firedodoCoreExactRiggedOitEnabled() noexcept;

    inline void bindUnifiedDescriptorHeaps(
        ID3D12GraphicsCommandList* cmdList,
        ID3D12DescriptorHeap* unifiedSrvHeap,
        ID3D12DescriptorHeap* samplerHeap,
        D3D12FramePerfStats* perf = nullptr) noexcept
    {
        if (!cmdList || !unifiedSrvHeap) return;
        ID3D12DescriptorHeap* heaps[2] = {unifiedSrvHeap, samplerHeap};
        cmdList->SetDescriptorHeaps(samplerHeap ? 2u : 1u, heaps);
        if (perf)
        {
            ++perf->heapSwitchCount;
        }
    }

    struct WarmUpShaderSpec
    {
        const char* relPath;
        const char* vsEntry;
        const char* psEntry;
        const char* csEntry;
    };

    // Paket A (ARCH C8): only warm up disk HLSL files actually loaded by production PSOs.
    // All world/avatar/lighting/post shaders are compiled from inline C++ HLSL strings.
    inline constexpr WarmUpShaderSpec kWarmUpShaderSpecs[] = {
        {"ui/d3d12_ui_batch_uber.hlsl", "VSMain", "PSMain", nullptr},
    };
    inline constexpr std::size_t kWarmUpShaderSpecCount =
        sizeof(kWarmUpShaderSpecs) / sizeof(kWarmUpShaderSpecs[0]);

    bool firedodoCoreGpuBc7Enabled() noexcept;
    bool firedodoCoreWorldBc5TrialWantsNormal(U64 key) noexcept;
    bool firedodoCoreWorldMediaOwnsSlot(const FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept;
    bool firedodoCoreWorldTexRequiresLegacyEmissiveRgb(U64 key) noexcept;
    bool firedodoCoreWorldTexIsLinearData(U64 key) noexcept;
    U32 firedodoCoreWorldTextureTargetDimension(U32 sourceDimension) noexcept;
    U32 firedodoCoreWarmUpShaderLibraryStep(U32 maxSteps) noexcept;
    enum class WorldTexRole : U8
    {
        Unknown = 0u,
        NormalOnly = 1u,
        FullChannelsRequired = 2u
    };

    inline constexpr float kZeroGlStartupClear[4] = {0.0f, 0.0f, 0.0f, 1.0f};

    extern std::atomic<bool> sLastFrameDlssEvaluated;
    extern std::atomic<bool> sLastFrameDirectSwapChainComposite;
    extern std::atomic<bool> sSuppressSwapChainPresentForSnapshot;

    void firedodoCoreTraceWorldTextureGpu(U64 key, const char* stage, S32 extent, S32 detail) noexcept;
    FiredodoLocalProbePublicationProof* firedodoCoreGetLocalProbePublicationProof() noexcept;
    bool firedodoCoreResetDirectNativeCommandListLocked(FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept;
    void firedodoCoreSetDirectNativeCmdListOpen(bool open) noexcept;
    bool firedodoCorePbrSdrColorTrialRequested() noexcept;
    bool firedodoCoreGpuMipFeedbackEnabled() noexcept;

    constexpr std::size_t kWorldBitWords = (kDirectNativeWorldTexSlotCount + 63u) / 64u;
    using WorldSlotBitset = std::array<U64, kWorldBitWords>;

    struct alignas(64) WorkerSceneRecordStats
    {
        U32 drawIndexedCount = 0u;
        U32 drawInstancedCount = 0u;
        U32 shadowDrawCount = 0u;
        U32 shadowPassesRecorded = 0u;
        U32 psoSwitchCount = 0u;
        U32 rootDescTableCalls = 0u;
        U32 redundantDescTableSkipped = 0u;
        U32 resourceBarrierCalls = 0u;
        U32 resourceTransitionsCount = 0u;
        U32 textureKeyRejectChecks = 0u;
        U32 staticDrawsFromArena = 0u;
        U32 dynamicDrawsUploaded = 0u;
        U32 threeDDrawCalls = 0u;
        U32 indirectBucketsDrawn = 0u;
        U32 recordedWorldMediaRevision = 0u;
        U32 additiveAlphaDraws = 0u;
        U32 waterExclusionDraws = 0u;
        U32 waterPreAlphaCopies = 0u;
        U32 planarMirrorRendered = 0u;
        U32 gtaoExecuted = 0u;
        U32 debugAlphaDraws = 0u;
        U32 preWaterBodyDepthDraws = 0u;
        U32 csmDynamicOverlayDraws = 0u;
        U32 csmStaticIndirectBatches = 0u;
        U32 csmStaticIndirectDraws = 0u;
        double csmDrawRecordMs = 0.0;
        bool shoreDepthSaved = false;
        U64 legacyAlphaNearGeometryDraws = 0u;
        U64 pbrGeometricAlphaDraws = 0u;
        U64 pbrAlphaSidednessDraws = 0u;
        U64 pbrEmissiveRgbDraws = 0u;
        U64 pbrCapturedIblEligibleDraws = 0u;
        U64 pbrAuthoredMaskDraws = 0u;
        U64 pbrRoleUvDraws = 0u;
        U64 riggedAlphaOrderedDraws = 0u;
        U64 riggedAlphaTwoPassDraws = 0u;
        U64 riggedAlphaWboitDraws = 0u;
        U64 riggedAlphaPpllDraws = 0u;
        U64 riggedPbrGeometricAlphaDraws = 0u;
        std::array<U32, 2> tracedWorldDrawSlots{};
        U32 bc5TrialNormalDrawSlot = 0u;
        WorldSlotBitset roleUpgradeBits{};
        WorldSlotBitset usedNormalSlotBits{};
        WorldSlotBitset usedOtherSlotBits{};
    };
} // namespace firedodo_d3d12_cutover
