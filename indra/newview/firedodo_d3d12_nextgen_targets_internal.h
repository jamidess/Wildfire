// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_nextgen_targets_internal.h
 * @brief Native D3D12 NextGen render target, water, GTAO, WBOIT, and post-compute allocators (M2g).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

namespace firedodo_d3d12_cutover
{
    void releaseDirectNativeNextGenTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        bool immediate,
        U32 groupMask = DirectNativeNextGenState::kNgGroupAll) noexcept;

    void pruneInactiveDirectNativeNextGenTargetsLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept;

    bool ensureProjectorShadowTargetsLocked(
        ID3D12Device* dev,
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept;

    bool ensureWave2BMappedUploadBufferLocked(
        ID3D12Device* dev,
        FiredodoD3D12NativeCutoverState& st,
        ID3D12Resource*& ioRes,
        void*& ioMapped,
        U32& ioCapBytes,
        U32 requiredBytes) noexcept;

    bool ensureDirectNativeWave2BWaterTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        DXGI_FORMAT worldHdrFormat) noexcept;

    bool ensureDirectNativePlanarMirrorTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 baseWidth,
        U32 baseHeight,
        DXGI_FORMAT worldHdrFormat,
        bool reverseMainDepth) noexcept;

    struct WaveCGtaoConstants
    {
        float viewRow0[4];   // upper-left 3x3 row 0 of viewMatrix (world -> right-handed GL view space); [3] = projMatrix[2]
        float viewRow1[4];   // upper-left 3x3 row 1 of viewMatrix; [3] = projMatrix[6], the picture's middle is not the camera's
        float viewRow2[4];   // upper-left 3x3 row 2 of viewMatrix
        float projScaleX;    // abs(projMatrix[0])
        float projScaleY;    // abs(projMatrix[5])
        float nearZ;
        float farZ;
        U32   renderW;
        U32   renderH;
        U32   reverseZ;
        U32   frameIndex;
        float ssaoFactor;
        float ssaoEffect;
        float gtaoRadiusMeters;
        float ssaoMaxScale;
    };
    static_assert(sizeof(WaveCGtaoConstants) == 96u, "WaveCGtaoConstants must be 24 DWORDs");

    bool ensureDirectNativeWaveCGtaoTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 renderW,
        U32 renderH) noexcept;

    bool ensureDirectNativeSkyVelocityPsoLocked(ID3D12Device* dev) noexcept;

    bool ensureDirectNativeWaveCResolveDepthPsoLocked(ID3D12Device* dev) noexcept;
    bool ensureDirectNativeDxrCompositePsoLocked(ID3D12Device* dev) noexcept;
    bool ensureDirectNativePhase2TargetsReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        bool needIndirectSplit) noexcept;

    bool ensureDirectNativeWboitReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        U32 slot) noexcept;

    bool ensureDirectNativePpllOitReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        U32 slot) noexcept;

    struct WaveCMeshOutlineConstants
    {
        float worldOrClipMat[16]; // worldMatrixCamRel (world) OR hudRootToClipMat (HUD)
        float viewProjMat[16];    // unjitteredViewProj (world)
        float outlineColor[4];    // RGBA
        float ndcPerPixelX;       // 2.0f / outputW
        float ndcPerPixelY;       // 2.0f / outputH
        float thicknessPx;
        U32   reverseZ;
    };
    static_assert(sizeof(WaveCMeshOutlineConstants) == 160u, "WaveCMeshOutlineConstants must be 40 DWORDs");

    bool ensureDirectNativeWaveCMeshOutlinePsoLocked(ID3D12Device* dev) noexcept;

    bool ensureDirectNativeNextGenTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        U32 requiredPredDraws) noexcept;

    bool ensureDirectNativeDlssReactiveMaskPipelineLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept;

    bool ensureDirectNativeDlssReactiveMaskTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept;

    bool ensureDirectNativeRrGuideTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept;

    bool createNativeComputeRootSigLocked(
        ID3D12Device* dev,
        U32 numConstants,
        U32 numSrvs,
        U32 numUavs,
        bool addLinearClampSampler,
        ID3D12RootSignature*& ioRootSig) noexcept;

    bool compileAndCreateNativeComputePsoLocked(
        ID3D12Device* dev,
        ID3D12RootSignature* rootSig,
        const char* cacheTag,
        const char* hlslSrc,
        const char* entryPoint,
        ID3D12PipelineState*& ioPso) noexcept;

    // The same with the older compiler (cs_5_0), for the sea and the weather.
    bool compileAndCreateSm50ComputePsoLocked(
        ID3D12Device* dev,
        ID3D12RootSignature* rootSig,
        const char* cacheTag,
        const char* hlslSrc,
        const char* entryPoint,
        ID3D12PipelineState*& ioPso) noexcept;

    bool ensureDirectNativeVrsTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept;

    bool ensureDirectNativeTaaTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept;

    bool ensureDirectNativeVolRaysTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept;

    bool ensureDirectNativeSsgiTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept;

    bool ensureDirectNativeDxrDenoiseReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept;

    bool ensureDirectNativeDxrRestirDenoiseReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept;

    void retireDirectNativeDxrRestirDenoiseTargetsLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept;

    bool ensureDirectNativeSsrTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept;

    bool ensureDirectNativeContactShadowsReadyLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept;
    bool ensureDirectNativeSkinSsssTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept;

    bool ensureDirectNativeSkinDirectSpecTargetLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept;

    void retireDirectNativeSkinDirectSpecTargetLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept;

    bool ensureDirectNativeRrSssGuideTargetLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept;

    bool ensureDirectNativeVolFogTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept;

    struct ScreenShadowFrameDataCpu
    {
        float csmViewProj[4][16];
        float invViewProj[16];
        float prevViewProjForCurrCamRel[16];
        float sunDirAndMaxDist[4];
        float csmSplits[4];
        float shadowParams[4];
        float rtxShadowParams[4];
        float camNearFar[4];
    };
    static_assert(sizeof(ScreenShadowFrameDataCpu) == 464u, "ScreenShadowFrameDataCpu must be 464 bytes");

    bool ensureDirectNativeScreenShadowTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 renderW,
        U32 renderH) noexcept;

    bool ensureDirectNativeMultiProbeCubeArraysLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 radDim,
        U32 radMips,
        DXGI_FORMAT radFmt,
        U32 irrDim,
        U32 irrMips,
        DXGI_FORMAT irrFmt) noexcept;
} // namespace firedodo_d3d12_cutover
