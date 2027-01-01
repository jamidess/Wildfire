// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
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
    bool renderD3D12ExactRiggedOit = true;
    bool renderD3D12PersistentGpuScene = true;
    bool renderD3D12EnhancedBarriers = true;
    bool renderD3D12TransientAliasing = true;
    bool renderD3D12GpuBc7 = true;
    bool renderD3D12GpuMipFeedback = true;
    bool renderNativeTaa = false;
    float renderNativeRenderScale = 1.0f;
    float renderDynamicResolutionFps = 0.0f; // the drawn pictures a second to aim at, 0 = dynamic resolution is off
    bool renderNativeVrs = false;

    bool renderRtxReplaceShadows = false;
    bool renderDxrTraceShadowMask = false;
    bool renderDxrRestirDi = true;
    bool renderDxrRestirGi = true;
    bool renderDxrMultiBounceGi = true;
    bool renderDxrOpacityMicromaps = true;
    bool renderRtxSkipHandDenoiseForRr = true; // Skip hand-tuned ReBLUR + legacy 1-pass ReSTIR when DLSS-RR evaluates (3x3 firefly clamp active in PSDxrHdrComposite)
    bool renderDxrRestirTemporalDenoise = true; // Temporal + 2-pass À-trous ReSTIR DI denoiser (false = live fallback to legacy 1-pass spatial CSRestirDiDenoiseMain)
    bool renderDxrNeuralRadianceCache = false;  // Experimental Multi-Res Hash-Grid + FP16 MLP NRC (false = default 24 MB Spatial Radiance Cache; true = live A/B NRC for future dx::linalg)
    bool renderDxrEmissiveLights = true;        // Club-safe directional emissive area-light proxies in DXR Path Tracing (Tier >= 2)
    float renderDxrEmissiveLightStrength = 0.85f;
    float renderDxrRoomLight = 0.0f; // 0 to 100: how far path tracing raises dark rooms
    std::int32_t renderDxrPathTracingQuality = 3; // 1=Hybrid, 2=PT Balanced (Direct), 3=PT Full, 0=Legacy Auto
    bool renderDxrAutoReduceQuality = false;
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
    bool renderUseScreenSpaceSss = true;
    bool renderUseFoliageSss = true;
    float renderSssSkinIntensity = 1.0f;
    float renderSssFoliageIntensity = 1.0f;
    float renderSkinGlossIntensity = 1.0f;
    float renderSkinPeachFuzzStrength = 1.0f;
    float renderSkinEarTransmissionStrength = 1.0f;
    bool renderEyeEnhancement = true;
    bool renderSkinSharpShadowFloor = true;
    bool renderSkinDirectSpecLayer = true;
    bool renderSkinPlanarMirrorParity = true;
    bool renderDlssRrSssGuide = true;
    bool renderLitParticles = false;
    bool renderSoftParticles = true;
    bool renderSmoothLodTransitions = true;
    bool renderHairAnisotropicSpecular = true;
    float renderHairAnisoIntensity = 1.0f;
    bool renderGlassRefraction = true;
    bool renderFurFluffEnhancement = true;
    float renderFurFluffIntensity = 1.0f;
    bool renderFurShellUpsample = true;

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
    bool renderIndoorDust = true;
    float renderIndoorDustIntensity = 0.75f;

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

    // Scattering in skin and the shine on it. Both belong to soft skin lighting and are 0 when that is off.
    float skinScatterStrength() const noexcept { return renderUseSss ? std::clamp(renderSssSkinIntensity, 0.0f, 3.0f) : 0.0f; }
    float skinGlossStrength() const noexcept { return renderUseSss ? std::clamp(renderSkinGlossIntensity, 0.0f, 2.0f) : 0.0f; }
    float eyeGlossStrength() const noexcept { return renderEyeEnhancement ? 1.0f : 0.0f; }
    bool skinSharpShadowBlurActive() const noexcept
    {
        return renderSkinSharpShadowFloor && renderUseSss && renderUseScreenSpaceSss &&
               skinScatterStrength() > 1e-3f;
    }
    float avatarSunShadowFloorM() const noexcept { return skinSharpShadowBlurActive() ? 0.11f : 0.32f; }
    float skinPeachFuzzStrength() const noexcept
    {
        return renderUseSss
            ? std::clamp(std::min(skinScatterStrength(), 1.5f) * std::clamp(renderSkinPeachFuzzStrength, 0.0f, 2.0f), 0.0f, 2.0f)
            : 0.0f;
    }
    float skinEarTransmissionStrength() const noexcept
    {
        return renderUseSss
            ? std::clamp(std::min(skinScatterStrength(), 1.5f) * std::clamp(renderSkinEarTransmissionStrength, 0.0f, 2.0f), 0.0f, 2.0f)
            : 0.0f;
    }
    float hairAnisoStrength() const noexcept
    {
        return renderHairAnisotropicSpecular ? std::clamp(renderHairAnisoIntensity, 0.0f, 2.0f) : 0.0f;
    }
    float furFluffStrength() const noexcept
    {
        return renderFurFluffEnhancement ? std::clamp(renderFurFluffIntensity, 0.0f, 2.0f) : 0.0f;
    }
    // Light that comes through leaves, controlled independently from avatar skin lighting.
    float leafScatterStrength() const noexcept { return renderUseFoliageSss ? std::clamp(renderSssFoliageIntensity, 0.0f, 3.0f) : 0.0f; }
    float roomLightStrength() const noexcept { return std::clamp(renderDxrRoomLight * 0.01f, 0.0f, 1.0f); }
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
    bool waitForNextPicture = false; // when this one is presented, until the screen has room for the next

    bool nativeDxrRequested = false;
    bool makeDxrPipelines = false; // ray tracing is wanted, and the picture does without until it is ready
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
