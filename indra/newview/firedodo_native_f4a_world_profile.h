// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_world_object_registry.h"

#if defined(_WIN32)
#if !defined(FIREDODO_SKIP_CONTINUOUS_WORLD_STRESS_HEADERS)
#define FIREDODO_SKIP_CONTINUOUS_WORLD_STRESS_HEADERS 1
#endif
#include "firedodo_native_continuous_world.h"
#include "firedodo_native_temporal_motion.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace firedodo_native
{
// ============================================================================
// Phase F4a — Bounded Live Opaque, Lighting, Shadow & Native DLSS/Temporal Profile
// ============================================================================

enum class NativeF4aProfileCheck : unsigned
{
    Inactive = 0,
    AdmittedNativeF4a = 1,
    HybridFallbackImportedGlDependency = 2,
    HybridFallbackUnsupportedPassOrMaterial = 3,
    HybridFallbackSeparateGlToolFeedsDlss = 4,
    HybridFallbackBridgeUnavailable = 5,
    RejectedEpochOrExtentMismatch = 6,
    RejectedInvalidOutputContract = 7,
    RejectedMissingShadowCasterOrScene = 8,
    PendingCopy = 9,
    BackpressureBusy = 10,
    PausedOrSkipped = 11,
    Closing = 12,
    Poisoned = 13,
};

inline const char* nativeF4aProfileCheckName(NativeF4aProfileCheck c) noexcept
{
    switch (c)
    {
    case NativeF4aProfileCheck::Inactive: return "Inactive";
    case NativeF4aProfileCheck::AdmittedNativeF4a: return "AdmittedNativeF4a";
    case NativeF4aProfileCheck::HybridFallbackImportedGlDependency: return "HybridFallbackImportedGlDependency";
    case NativeF4aProfileCheck::HybridFallbackUnsupportedPassOrMaterial: return "HybridFallbackUnsupportedPassOrMaterial";
    case NativeF4aProfileCheck::HybridFallbackSeparateGlToolFeedsDlss: return "HybridFallbackSeparateGlToolFeedsDlss";
    case NativeF4aProfileCheck::HybridFallbackBridgeUnavailable: return "HybridFallbackBridgeUnavailable";
    case NativeF4aProfileCheck::RejectedEpochOrExtentMismatch: return "RejectedEpochOrExtentMismatch";
    case NativeF4aProfileCheck::RejectedInvalidOutputContract: return "RejectedInvalidOutputContract";
    case NativeF4aProfileCheck::RejectedMissingShadowCasterOrScene: return "RejectedMissingShadowCasterOrScene";
    case NativeF4aProfileCheck::PendingCopy: return "PendingCopy";
    case NativeF4aProfileCheck::BackpressureBusy: return "BackpressureBusy";
    case NativeF4aProfileCheck::PausedOrSkipped: return "PausedOrSkipped";
    case NativeF4aProfileCheck::Closing: return "Closing";
    case NativeF4aProfileCheck::Poisoned: return "Poisoned";
    }
    return "InvalidNativeF4aProfileCheck";
}

inline constexpr bool isNativeF4aHybridFallback(NativeF4aProfileCheck c) noexcept
{
    return c == NativeF4aProfileCheck::HybridFallbackImportedGlDependency ||
           c == NativeF4aProfileCheck::HybridFallbackUnsupportedPassOrMaterial ||
           c == NativeF4aProfileCheck::HybridFallbackSeparateGlToolFeedsDlss ||
           c == NativeF4aProfileCheck::HybridFallbackBridgeUnavailable;
}

enum class NativeF4aDependencySource : unsigned
{
    Absent = 0,
    NativeSelfContained = 1,
    ImportedFromOpenGL = 2,
};

inline const char* nativeF4aDependencySourceName(NativeF4aDependencySource s) noexcept
{
    switch (s)
    {
    case NativeF4aDependencySource::Absent: return "Absent";
    case NativeF4aDependencySource::NativeSelfContained: return "NativeSelfContained";
    case NativeF4aDependencySource::ImportedFromOpenGL: return "ImportedFromOpenGL";
    }
    return "InvalidNativeF4aDependencySource";
}

enum class NativeF4aOutputColorSpace : unsigned
{
    LinearHdrPreTonemap = 0,
    LinearSdrPostTonemap = 1,
    SrgbDisplayEncoded = 2,
};

enum class NativeF4aOperationStage : unsigned
{
    None = 0,
    NativePreDlss = 1,
    NativePostDlss = 2,
    OpenGlPostDlssFinalizer = 3,
};

// Explicit output contract for F4a/F4b: format bytes-per-pixel, render/output
// resolution, color space, and single-owner stage assignment for exposure,
// tonemapping, and final color conversion relative to DLSS.
struct NativeF4aOutputContract
{
    std::uint32_t renderWidth = 0;
    std::uint32_t renderHeight = 0;
    std::uint32_t outputWidth = 0;
    std::uint32_t outputHeight = 0;
    std::uint32_t bytesPerPixel = 4u;
    NativeF4aOutputColorSpace colorSpace = NativeF4aOutputColorSpace::LinearHdrPreTonemap;
    NativeF4aOperationStage exposureStage = NativeF4aOperationStage::NativePreDlss;
    NativeF4aOperationStage tonemappingStage = NativeF4aOperationStage::OpenGlPostDlssFinalizer;
    NativeF4aOperationStage finalColorConversionStage = NativeF4aOperationStage::OpenGlPostDlssFinalizer;
    bool exposureAppliedInD3d12Output = true;
    bool tonemappingAppliedInD3d12Output = false;
    bool finalColorConversionAppliedInD3d12Output = false;

    static constexpr bool isD3d12Stage(NativeF4aOperationStage stage) noexcept
    {
        return stage == NativeF4aOperationStage::NativePreDlss ||
               stage == NativeF4aOperationStage::NativePostDlss;
    }

    bool valid() const noexcept
    {
        if (renderWidth == 0 || renderHeight == 0 || outputWidth == 0 || outputHeight == 0)
            return false;
        if (bytesPerPixel != 4u && bytesPerPixel != 8u)
            return false;
        if (exposureStage == NativeF4aOperationStage::None ||
            tonemappingStage == NativeF4aOperationStage::None ||
            finalColorConversionStage == NativeF4aOperationStage::None)
        {
            return false;
        }
        if (exposureAppliedInD3d12Output != isD3d12Stage(exposureStage))
            return false;
        if (tonemappingAppliedInD3d12Output != isD3d12Stage(tonemappingStage))
            return false;
        if (finalColorConversionAppliedInD3d12Output != isD3d12Stage(finalColorConversionStage))
            return false;
        return true;
    }

    std::uint64_t outputByteSize() const noexcept
    {
        return static_cast<std::uint64_t>(outputWidth) *
               static_cast<std::uint64_t>(outputHeight) *
               static_cast<std::uint64_t>(bytesPerPixel);
    }
};

// Contract for GL overlays and tools that consume scene depth or picking IDs.
// A separate GL tool pass is permitted as an explicitly named F4b/F4c exception
// ONLY if it never feeds world DLSS inputs (`feedsWorldDlssInput == false`).
struct NativeF4aToolDepthSurfaceContract
{
    bool enabled = false;
    std::uint64_t deviceEpoch = 0;
    std::uint64_t frameNumber = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float jitterRenderPixelsX = 0.0f;
    float jitterRenderPixelsY = 0.0f;
    bool topLeftOriginNdc = true;
    bool forwardZeroToOneDepth = true;
    std::uint64_t producerFenceValue = 0;
    bool separateGlToolExceptionPass = false;
    const char* exceptionPassName = nullptr;
    bool feedsWorldDlssInput = false;

    bool validForEpochAndExtent(
        std::uint64_t expectedEpoch,
        std::uint64_t expectedFrame,
        std::uint32_t expectedWidth,
        std::uint32_t expectedHeight) const noexcept
    {
        if (!enabled)
            return true;
        if (separateGlToolExceptionPass)
        {
            if (!exceptionPassName || exceptionPassName[0] == '\0')
                return false;
            if (feedsWorldDlssInput)
                return false;
        }
        return deviceEpoch == expectedEpoch &&
               frameNumber == expectedFrame &&
               width == expectedWidth &&
               height == expectedHeight &&
               topLeftOriginNdc &&
               forwardZeroToOneDepth;
    }
};

// Scene dependency declaration audited before admitting a frame to the F4a native path.
struct NativeF4aSceneDependencies
{
    NativeF4aDependencySource skyAmbientSource = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource reflectionProbeSource = NativeF4aDependencySource::Absent;
    NativeF4aDependencySource irradianceProbeSource = NativeF4aDependencySource::Absent;
    NativeF4aDependencySource directionalShadowSource = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource projectorShadowSource = NativeF4aDependencySource::Absent;

    // Any unmigrated F4b pass (water, blended alpha, particles, in-world media)
    // forces a clean full-frame hybrid fallback before any native GPU work is recorded.
    bool hasUnmigratedWaterOrTransparentPass = false;
    bool hasUnmigratedParticleOrMediaPass = false;

    NativeF4aOutputContract outputContract{};
    NativeF4aToolDepthSurfaceContract toolDepthContract{};

    bool hasImportedGlDependency() const noexcept
    {
        return skyAmbientSource == NativeF4aDependencySource::ImportedFromOpenGL ||
               reflectionProbeSource == NativeF4aDependencySource::ImportedFromOpenGL ||
               irradianceProbeSource == NativeF4aDependencySource::ImportedFromOpenGL ||
               directionalShadowSource == NativeF4aDependencySource::ImportedFromOpenGL ||
               projectorShadowSource == NativeF4aDependencySource::ImportedFromOpenGL;
    }
};

// Separated CPU preparation timing and shadow-caster reuse counters (F4a Section 10).
struct NativeF4aCpuPreparationBreakdown
{
    std::uint64_t meshDeliveryMicroseconds = 0;
    std::uint64_t geometryRebuildAndStageMicroseconds = 0;
    std::uint64_t cullAndStateSortMicroseconds = 0;
    std::uint64_t commandRecordAndSubmitMicroseconds = 0;

    std::uint64_t stateSortedMainDraws = 0;
    std::uint64_t reusedShadowCasterPackets = 0;
    std::uint64_t rebuiltShadowCasterPackets = 0;
    std::uint64_t skippedUnchangedShadowPasses = 0;
    std::uint64_t executedShadowPasses = 0;
    std::uint64_t mandatoryShadowCastersBound = 0;
    std::uint64_t casterSetRevisionHash = 0;

    std::uint64_t totalCpuPreparationMicroseconds() const noexcept
    {
        return meshDeliveryMicroseconds +
               geometryRebuildAndStageMicroseconds +
               cullAndStateSortMicroseconds +
               commandRecordAndSubmitMicroseconds;
    }
};

// Separated Input-Handoff vs. Output-Handoff and Temporal/Resize telemetry for F4a.
struct NativeF4aHandoffTelemetry
{
    std::uint64_t admittedNativeF4aFrames = 0;
    std::uint64_t hybridFallbackFrames = 0;
    std::uint64_t rejectedInvalidFrames = 0;

    // Input handoff before DLSS on admitted F4a frames (must remain 0).
    std::uint64_t glToD3d12InputCopiesOnAdmittedF4a = 0;
    std::uint64_t glToD3d12InputBytesOnAdmittedF4a = 0;
    std::uint64_t glPreDlssSyncCountOnAdmittedF4a = 0;

    // Output handoff after D3D12/DLSS to GL UI/presenter stage.
    std::uint64_t d3d12ToGlOutputHandoffs = 0;
    std::uint64_t outputHandoffBytes = 0;

    // Separate accounting when a non-F4a frame takes the hybrid GL-world path.
    std::uint64_t hybridGlToD3d12InputCopies = 0;
    std::uint64_t hybridGlPreDlssSyncCount = 0;

    // Temporal history, auxiliary pass isolation, and live resize counters.
    std::uint64_t temporalHistorySteps = 0;
    std::uint64_t temporalResetsOnFirstFrame = 0;
    std::uint64_t temporalResetsOnResize = 0;
    std::uint64_t temporalResetsOnCameraCut = 0;
    std::uint64_t temporalResetsOnModeChange = 0;
    std::uint64_t auxPassesIsolatedFromTemporalHistory = 0;
    std::uint64_t liveResizesHandled = 0;
    std::uint64_t gpuTemporalResolvesExecuted = 0;

    // Cumulative CPU preparation and shadow reuse counters.
    std::uint64_t cumulativeMeshDeliveryMicroseconds = 0;
    std::uint64_t cumulativeGeometryRebuildMicroseconds = 0;
    std::uint64_t cumulativeCullAndSortMicroseconds = 0;
    std::uint64_t cumulativeCommandRecordMicroseconds = 0;
    std::uint64_t cumulativeReusedShadowCasterPackets = 0;
    std::uint64_t cumulativeRebuiltShadowCasterPackets = 0;
    std::uint64_t cumulativeSkippedUnchangedShadowPasses = 0;

    std::uint64_t lastAdmittedFrame = 0;
    std::uint32_t lastRenderWidth = 0;
    std::uint32_t lastRenderHeight = 0;
    std::uint32_t lastOutputWidth = 0;
    std::uint32_t lastOutputHeight = 0;
};

#if defined(_WIN32)
struct NativeF4aShadowPassRequest
{
    NativeCameraProfileKind profileKind = NativeCameraProfileKind::ShadowCascade;
    Id publishedAssetId = 0;
    std::uint64_t explicitContentRevision = 0;
    Extent shadowExtent{512u, 512u};
    NativeCameraStateContract lightCamera{};
    NativeSceneDrawCommand prototypeCasterDraw{};
    bool mandatoryEveryFrame = false;
};

struct NativeF4aExecutionRequest
{
    NativeSceneProfilePacket mainScenePass{};
    NativeSceneDrawCommand prototypeMainDraw{};
    std::vector<NativeF4aShadowPassRequest> shadowRequests{};
    NativeF4aSceneDependencies dependencies{};

    NativeUpscaleMode upscaleMode = NativeUpscaleMode::NativeTemporalUpscale;
    DlssQuality dlssQuality = DlssQuality::Quality;
    float targetExposure = 1.0f;
    float targetGlowEnergy = 0.2f;
    float dtSeconds = 1.0f / 60.0f;
    float cameraCutTranslationThreshold = 8.0f;
    float cameraCutCosAngleThreshold = 0.5f;
    bool executeGpuTemporalResolve = false;
};

struct NativeF4aTickReceipt
{
    NativeF4aProfileCheck check = NativeF4aProfileCheck::Inactive;
    bool requiresFullHybridGlPath = false;
    bool coherentFrameCameraEpochVerified = false;
    std::uint64_t deviceEpoch = 0;
    std::uint64_t frameNumber = 0;
    Reset effectiveReset = Reset::None;
    float jitterRenderPixelsX = 0.0f;
    float jitterRenderPixelsY = 0.0f;
    float preExposure = 1.0f;
    float adaptedExposure = 1.0f;
    std::uint32_t activeM3FeatureMask = 0;

    NativeF4aCpuPreparationBreakdown cpuBreakdown{};
    NativeContinuousTickReceipt worldTickReceipt{};
    NativeTemporalMotionFrameReceipt temporalResolveReceipt{};
    NativeF4aOutputContract verifiedOutputContract{};
    NativeF4aToolDepthSurfaceContract verifiedToolDepthContract{};
    std::uint64_t outputHandoffBytesThisFrame = 0;
};

namespace f4a_detail
{
inline void mixHash64(std::uint64_t& h, std::uint64_t v) noexcept
{
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
}

inline void mixFloatBytes(std::uint64_t& h, const float* data, std::size_t count) noexcept
{
    for (std::size_t i = 0; i < count; ++i)
    {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &data[i], sizeof(bits));
        if (bits == 0x80000000u)
            bits = 0u;
        mixHash64(h, bits);
    }
}

inline std::uint64_t hashCameraState(
    const NativeCameraStateContract& cam,
    Extent extent) noexcept
{
    std::uint64_t h = 14695981039346656037ull;
    mixHash64(h, extent.width);
    mixHash64(h, extent.height);
    mixFloatBytes(h, cam.view.data(), cam.view.size());
    mixFloatBytes(h, cam.projection.data(), cam.projection.size());
    return h ? h : 1ull;
}

inline std::uint64_t hashShadowCasterDraw(const NativeSceneDrawCommand& d) noexcept
{
    std::uint64_t h = 14695981039346656037ull;
    mixHash64(h, d.drawId);
    mixHash64(h, d.vertexBufferId);
    mixHash64(h, d.vertexBufferRevision);
    mixHash64(h, d.firstIndex);
    mixHash64(h, d.indexCount);
    mixFloatBytes(h, d.modelMatrix.data(), d.modelMatrix.size());
    mixFloatBytes(h, &d.material.alphaCutoff, 1u);
    mixHash64(h, d.skinJoints.size());
    for (const auto& j : d.skinJoints)
    {
        mixFloatBytes(h, j.data(), j.size());
    }
    return h ? h : 1ull;
}

// Returns true if the draw belongs to the bounded F4a opaque/alpha-mask/rigged/terrain/PBR/legacy profile.
// Returns false if it uses water, alpha-blending, particles, or post-DoF (reserved for F4b).
inline bool isDrawSupportedInBoundedF4aProfile(const NativeSceneDrawCommand& d) noexcept
{
    switch (d.passStage)
    {
    case NativeScenePassStage::WaterSurfaceAndOptics:
    case NativeScenePassStage::WorldAlphaBeforeWater:
    case NativeScenePassStage::WorldAlphaAfterWater:
    case NativeScenePassStage::PostProcessAndDisplay:
        return false;
    default:
        break;
    }

    if (d.shader.program == NativeShaderProgramKind::PostProcessDofAndEnv ||
        d.shader.program == NativeShaderProgramKind::WaterSurface ||
        d.shader.program == NativeShaderProgramKind::ParticleLight)
    {
        return false;
    }

    switch (d.material.family)
    {
    case NativeMaterialFamily::WaterSurface:
    case NativeMaterialFamily::ParticleAlpha:
    case NativeMaterialFamily::ParticleAdditive:
    case NativeMaterialFamily::PbrAlphaBlend:
    case NativeMaterialFamily::SimpleAlphaBlend:
    case NativeMaterialFamily::LegacyAlphaBlend:
        return false;
    default:
        break;
    }

    if (d.renderState.blendMode != NativeBlendMode::Opaque)
        return false;

    return true;
}

inline void sortF4aSceneDrawsDeterministically(std::vector<NativeSceneDrawCommand>& ioDraws)
{
    std::stable_sort(
        ioDraws.begin(),
        ioDraws.end(),
        [](const NativeSceneDrawCommand& a, const NativeSceneDrawCommand& b) noexcept
        {
            if (a.passStage != b.passStage)
                return static_cast<unsigned>(a.passStage) < static_cast<unsigned>(b.passStage);
            if (a.material.family != b.material.family)
                return static_cast<unsigned>(a.material.family) < static_cast<unsigned>(b.material.family);
            if (a.shader.program != b.shader.program)
                return static_cast<unsigned>(a.shader.program) < static_cast<unsigned>(b.shader.program);
            if (a.vertexBufferId != b.vertexBufferId)
                return a.vertexBufferId < b.vertexBufferId;
            if (a.firstIndex != b.firstIndex)
                return a.firstIndex < b.firstIndex;
            return a.drawId < b.drawId;
        });
}
} // namespace f4a_detail

// Evaluate bounded F4a profile admission before any GPU state or command list is touched.
inline NativeF4aProfileCheck evaluateNativeF4aProfileAdmission(
    std::uint64_t expectedDeviceEpoch,
    const NativeSceneProfilePacket& mainScenePass,
    const std::vector<NativeF4aShadowPassRequest>& shadowRequests,
    const NativeF4aSceneDependencies& dependencies,
    std::uint32_t* outActiveFeatureMask = nullptr) noexcept
{
    if (outActiveFeatureMask)
        *outActiveFeatureMask = 0u;

    if (dependencies.toolDepthContract.enabled &&
        dependencies.toolDepthContract.separateGlToolExceptionPass &&
        dependencies.toolDepthContract.feedsWorldDlssInput)
    {
        return NativeF4aProfileCheck::HybridFallbackSeparateGlToolFeedsDlss;
    }

    if (dependencies.hasImportedGlDependency())
    {
        return NativeF4aProfileCheck::HybridFallbackImportedGlDependency;
    }

    if (dependencies.hasUnmigratedWaterOrTransparentPass ||
        dependencies.hasUnmigratedParticleOrMediaPass ||
        mainScenePass.waterOptics.enabled ||
        mainScenePass.depthOfField.enabled)
    {
        return NativeF4aProfileCheck::HybridFallbackUnsupportedPassOrMaterial;
    }

    if (!dependencies.outputContract.valid())
    {
        return NativeF4aProfileCheck::RejectedInvalidOutputContract;
    }

    const auto& basePkt = mainScenePass.basePacket;
    if (mainScenePass.profileKind != NativeCameraProfileKind::MainScene ||
        expectedDeviceEpoch == 0 ||
        basePkt.epoch != expectedDeviceEpoch ||
        basePkt.frame.number == 0 ||
        !basePkt.sceneTarget.extent.valid())
    {
        return NativeF4aProfileCheck::RejectedEpochOrExtentMismatch;
    }

    if (dependencies.outputContract.renderWidth != basePkt.sceneTarget.extent.width ||
        dependencies.outputContract.renderHeight != basePkt.sceneTarget.extent.height)
    {
        return NativeF4aProfileCheck::RejectedEpochOrExtentMismatch;
    }

    if (!dependencies.toolDepthContract.validForEpochAndExtent(
            expectedDeviceEpoch,
            basePkt.frame.number,
            dependencies.outputContract.renderWidth,
            dependencies.outputContract.renderHeight))
    {
        return NativeF4aProfileCheck::RejectedEpochOrExtentMismatch;
    }

    for (const auto& draw : basePkt.sceneDraws)
    {
        if (!f4a_detail::isDrawSupportedInBoundedF4aProfile(draw))
        {
            return NativeF4aProfileCheck::HybridFallbackUnsupportedPassOrMaterial;
        }
    }

    for (const auto& sReq : shadowRequests)
    {
        if ((sReq.profileKind != NativeCameraProfileKind::ShadowCascade &&
             sReq.profileKind != NativeCameraProfileKind::ProjectorShadow) ||
            sReq.publishedAssetId == 0 ||
            !sReq.shadowExtent.valid())
        {
            return NativeF4aProfileCheck::RejectedMissingShadowCasterOrScene;
        }
    }

    if (!basePkt.sceneDraws.empty())
    {
        const auto adm = evaluateSceneProfileAdmission(mainScenePass);
        if (!adm.admitted())
            return NativeF4aProfileCheck::RejectedMissingShadowCasterOrScene;
        if (outActiveFeatureMask)
            *outActiveFeatureMask = adm.census.observedFeatureMask;
    }

    return NativeF4aProfileCheck::AdmittedNativeF4a;
}
#endif // defined(_WIN32)
} // namespace firedodo_native
