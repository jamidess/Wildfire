// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

struct FiredodoRenderSettingsSnapshot
{
    bool renderD3D12RenderThread = true;
    bool renderD3D12AsyncCompute = false;
    bool renderD3D12AlphaIndirect = false;
    bool renderD3D12HashedHairAlpha = false;
    bool renderD3D12Wboit = false;
    bool renderD3D12PersistentGpuScene = true;
    bool renderD3D12EnhancedBarriers = true;
    bool renderD3D12TransientAliasing = true;
    bool renderD3D12GpuBc7 = true;
    bool renderD3D12GpuMipFeedback = true;
    bool renderNativeTaa = false;
    float renderNativeRenderScale = 1.0f;
    bool renderNativeVrs = false;

    bool renderRtxReplaceShadows = false;
    bool renderDxrTraceShadowMask = false;
    bool renderDxrRestirDi = true;
    bool renderDxrMultiBounceGi = true;
    bool renderDxrOpacityMicromaps = true;
    bool renderRtxSkipHandDenoiseForRr = false; // TODO(I1-cleanup): diagnostic A/B toggle for RR-only denoising (default false; raw 1-spp flickers in dark shadows under RR)
    std::int32_t renderDxrPathTracingQuality = 0; // 0=Auto, 1=Hybrid, 2=PT Direct, 3=PT Full
    float renderRtxShadowPenumbra = 1.0f;
    float renderRtxShadowClarity = 0.5f;

    std::int32_t renderShadowDetail = 2;
    float renderShadowResolutionScale = 1.0f;
    std::int32_t renderHeroProbeResolution = 1024;
    std::int32_t renderHeroProbeUpdateRate = 2;

    bool renderWaterCaustics = false;
    float renderWaterCausticsIntensity = 0.45f;
    bool renderWaterPbrFresnel = false;
    bool renderWaterSunGlint = false;
    float renderWaterSunGlintIntensity = 1.0f;
    float renderWaterMoonGlintIntensity = 0.75f;

    bool renderClusteredForwardLights = false;
    bool renderSpecularAa = false;
    bool renderSpecularOcclusion = true;

    bool renderCloudShadows = false;
    float renderCloudShadowStrength = 0.65f;
    bool renderUseSss = false;
    float renderSssSkinIntensity = 1.0f;
    float renderSssFoliageIntensity = 1.0f;
    bool renderLitParticles = false;

    bool renderCameraJitter = true;
    bool renderDirectXRaytracing = false;
    bool renderRtxIndirectLighting = false;
    bool renderRtxReflections = false;
    bool renderDlssRayReconstruction = false;
    std::uint32_t renderDlssMode = 0u;
    bool renderDlssFrameGen = false;
    std::uint32_t renderFsr3Mode = 1u;
    float renderFsr3Sharpness = 0.25f;
    bool renderFsr3FrameGen = false;

    bool renderContactShadows = false;
    bool renderUseSsgi = false;
    float renderSsgiBounceIntensity = 1.0f;
    float renderSsgiRadius = 3.5f;
    float renderSsgiEmissiveBounce = 1.0f;

    bool renderReflectionsEnabled = true;
    bool renderScreenSpaceReflections = false;
    bool renderVolumetricRays = false;
    float renderVolumetricDensity = 1.0f;
    bool renderVolumetricFog = false;
    float renderVolumetricFogDensity = 0.75f;

    float renderHdr10PaperWhiteNits = 203.0f;
    bool renderHdrEnabled = false;
    float renderSkySunlightScale = 1.0f;
    float renderHdrSkySunlightScale = 1.0f;

    std::uint32_t renderFsaaType = 3u;
    float renderCasSharpness = 0.4f;
    bool renderVSyncEnable = false;
    std::uint32_t renderNvidiaReflex = 1u;
    bool renderDynamicExposureEnabled = true;
    bool zeroGlModeActive = false;
};

struct FiredodoCameraAndWindowSnapshot
{
    std::array<float, 3> cameraPosition{0.0f, 0.0f, 0.0f};
    std::array<float, 3> cameraForward{0.0f, 1.0f, 0.0f};
    float nearClip = 0.1f;
    float farClip = 512.0f;
    float fieldOfViewRad = 1.04719755f;
    std::array<float, 16> currentViewProj{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f};
    std::array<float, 16> previousViewProj{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f};
    std::array<float, 2> cameraJitter{0.0f, 0.0f};
    float zoomFactor = 1.0f;
    bool hasCamera = false;

    void* hwnd = nullptr;
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    bool minimized = false;
    bool windowVisible = true;

    bool startupStarted = false;
    bool worldStarted = false;
    bool isFullCutoverActive = false;
    bool showProgress = false;
    bool hasSavedFinalSnapshot = false;
    bool disconnected = false;
    bool snapshot = false;
    bool cubeSnapshot = false;
    bool reflectionRender = false;
    bool shadowRender = false;
    bool impostorRender = false;
    bool renderingHUDs = false;
    bool headlessClient = false;
    std::uint32_t curCameraId = 0u;

    std::uint64_t viewerFrame = 0u;
    double elapsedSeconds = 0.0;
    bool systemMemoryLow = false;
    std::uint64_t imageGlBytes = 0u;
    std::uint64_t vboBytes = 0u;

    bool reflexActive = false;
    std::int32_t reflexMode = 0;
    bool reflexBackendStreamline = false;
    std::uint64_t reflexSubmitFrameId = 0u;
    std::uint64_t reflexPresentCount = 0u;
    double reflexStartQpcMs = 0.0;
    void* streamlineFrameToken = nullptr;

    bool nativeDxrRequested = false;
    bool gpuBudgetSuppressed = false;
    bool runNativeDxr = false;
    bool runNativeDlssRr = false;
    bool runNativeFrameGen = false;
    bool activePilot = false;
    bool deliveryTest = false;
    bool suppressSwapChainPresentForSnapshot = false;
};

struct FiredodoRenderPacketUiBuffer
{
    std::vector<std::uint8_t> batchBytes;
    std::vector<std::uint8_t> vertexBytes;
    std::array<float, 16> orthoMatrix{};
    std::size_t batchCount = 0u;
    std::size_t vertexCount = 0u;

    void clearKeepCapacity() noexcept
    {
        batchBytes.clear();
        vertexBytes.clear();
        batchCount = 0u;
        vertexCount = 0u;
    }
};

struct FiredodoRenderPacketSceneBuffer
{
    std::vector<std::uint8_t> vertexBytes;
    std::vector<std::uint8_t> indexBytes;
    std::vector<std::uint8_t> drawBytes;
    std::vector<std::uint8_t> skinBytes;
    std::size_t vertexCount = 0u;
    std::size_t indexCount = 0u;
    std::size_t drawCount = 0u;
    std::size_t skinCount = 0u;

    void clearKeepCapacity() noexcept
    {
        vertexBytes.clear();
        indexBytes.clear();
        drawBytes.clear();
        skinBytes.clear();
        vertexCount = 0u;
        indexCount = 0u;
        drawCount = 0u;
        skinCount = 0u;
    }
};

struct FiredodoRenderFramePacket
{
    std::uint64_t frameId = 0u;
    std::uint32_t slotIndex = 0u;
    bool valid = false;
    bool synchronousWait = false;
    bool presentRequested = true;
    bool maintSweepRanOnMainThread = false;
    double mainMaintScanMs = 0.0;

    std::array<std::uint32_t, 8> proactiveDrainTexNames{};
    std::uint32_t proactiveDrainCount = 0u;

    FiredodoRenderSettingsSnapshot settings{};
    FiredodoCameraAndWindowSnapshot camera{};
    FiredodoRenderPacketSceneBuffer scene{};
    FiredodoRenderPacketUiBuffer ui{};

    void* bridgeContext = nullptr;
    void* opaqueCutoverPayload = nullptr;
    std::uint64_t userTag = 0u;
    bool executionSucceeded = false;

    void beginReuse(std::uint32_t slotIdx) noexcept
    {
        frameId = 0u;
        slotIndex = slotIdx;
        valid = false;
        synchronousWait = false;
        presentRequested = true;
        maintSweepRanOnMainThread = false;
        mainMaintScanMs = 0.0;
        proactiveDrainTexNames.fill(0u);
        proactiveDrainCount = 0u;
        settings = FiredodoRenderSettingsSnapshot{};
        camera = FiredodoCameraAndWindowSnapshot{};
        scene.clearKeepCapacity();
        ui.clearKeepCapacity();
        bridgeContext = nullptr;
        userTag = 0u;
        executionSucceeded = false;
    }
};

struct FiredodoRenderFrameRing
{
    static constexpr std::size_t kSlotCount = 2u;
    std::array<FiredodoRenderFramePacket, kSlotCount> slots{};

    FiredodoRenderFramePacket& slotAt(std::size_t idx) noexcept
    {
        return slots[idx % kSlotCount];
    }

    const FiredodoRenderFramePacket& slotAt(std::size_t idx) const noexcept
    {
        return slots[idx % kSlotCount];
    }
};
