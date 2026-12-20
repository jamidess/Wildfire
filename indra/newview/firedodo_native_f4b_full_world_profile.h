// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 Phase F4b — Full Native World and DLSS Input Path Contract.
//
// Connects the complete main-scene world (sky/HDRI, water above and underwater, caustics,
// default and local reflection probes, ordered alpha pre/post water, particles, rigged/system/
// custom glTF/control avatars, impostor atlas, planar hero mirror, directional/projector shadows,
// and lighting/post effects including DoF/SSGI/SSS/Volumetrics/CloudShadows) plus a native
// upload/resource path for in-world media surfaces into NativeContinuousWorldBridgeCoordinator.
//
// Core F4b invariants:
//   1. Self-Contained Full Native World Before DLSS:
//      Every world source and auxiliary pass (Sky/HDRI, Water, Default/Local Reflection Probes,
//      Impostor Atlas, Shadows, Planar Mirror, Ordered Alpha, Particles, Avatars, and In-World Media)
//      must be Absent or NativeSelfContained. Any ImportedFromOpenGL world dependency or any request
//      for a GL world producer / GL->D3D12 InputCopy before DLSS is rejected before GPU submission.
//   2. Native In-World Media Upload Path:
//      Media surfaces displayed on objects in the 3D world affect DLSS inputs and are uploaded
//      natively via NativeF4bInWorldMediaFrame (pitch-aligned BGRA8/RGBA8 + optional vertical flip
//      converted deterministically to SkyTextureSnapshot) without any OpenGL texture import.
//   3. Named F4b GL Tool Exceptions (Retired in F4c):
//      Separate GL tool/offscreen passes that remain until F4c must be explicitly named in
//      NativeF4bGlToolExceptionContract with retiredInF4c == true, feedsWorldDlssInput == false,
//      and modifiesWorldBeforeDlss == false.
//   4. Deterministic Full-World Stage & Depth Sorting + Auxiliary Pass Reuse:
//      Sorts draws across all pass stages (OpaqueWorld -> Fullbright/PostBump ->
//      WorldAlphaBeforeWater [back-to-front] -> WaterSurfaceAndOptics ->
//      WorldAlphaAfterWater [back-to-front]), reuses unchanged auxiliary source passes across
//      ShadowCascade, ProjectorShadow, ReflectionProbeDefaultFace, ReflectionProbeLocalFace,
//      ImpostorAtlas, and PlanarHeroMirror, and tracks input vs. output handoffs separately.
#pragma once

#include "firedodo_native_f4a_world_profile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace firedodo_native
{

enum class NativeF4bProfileCheck : std::uint8_t
{
    AdmittedFullNativeWorld = 0,
    RejectedBridgeUnavailable,
    RejectedInvalidPacketOrEpoch,
    RejectedInvalidOutputOrDepthContract,
    RejectedImportedGlWorldDependency,
    RejectedGlWorldProducerOrInputCopy,
    RejectedUnregisteredOrInvalidInWorldMedia,
    RejectedInvalidGlToolException,
    RejectedAuxiliaryPassAdmission,
    RejectedMainSceneAdmission
};

inline const char* nativeF4bProfileCheckName(NativeF4bProfileCheck check) noexcept
{
    switch (check)
    {
    case NativeF4bProfileCheck::AdmittedFullNativeWorld:
        return "AdmittedFullNativeWorld";
    case NativeF4bProfileCheck::RejectedBridgeUnavailable:
        return "RejectedBridgeUnavailable";
    case NativeF4bProfileCheck::RejectedInvalidPacketOrEpoch:
        return "RejectedInvalidPacketOrEpoch";
    case NativeF4bProfileCheck::RejectedInvalidOutputOrDepthContract:
        return "RejectedInvalidOutputOrDepthContract";
    case NativeF4bProfileCheck::RejectedImportedGlWorldDependency:
        return "RejectedImportedGlWorldDependency";
    case NativeF4bProfileCheck::RejectedGlWorldProducerOrInputCopy:
        return "RejectedGlWorldProducerOrInputCopy";
    case NativeF4bProfileCheck::RejectedUnregisteredOrInvalidInWorldMedia:
        return "RejectedUnregisteredOrInvalidInWorldMedia";
    case NativeF4bProfileCheck::RejectedInvalidGlToolException:
        return "RejectedInvalidGlToolException";
    case NativeF4bProfileCheck::RejectedAuxiliaryPassAdmission:
        return "RejectedAuxiliaryPassAdmission";
    case NativeF4bProfileCheck::RejectedMainSceneAdmission:
        return "RejectedMainSceneAdmission";
    }
    return "InvalidNativeF4bProfileCheck";
}

enum class NativeF4bInWorldMediaFormat : std::uint8_t
{
    BGRA8_UNORM = 0,
    RGBA8_UNORM = 1
};

// Native upload packet for media surfaces (CEF/Web/video) displayed on 3D objects in the world.
struct NativeF4bInWorldMediaFrame
{
    Id mediaAssetId = 0;
    std::uint64_t contentRevision = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t sourceRowPitchBytes = 0;
    NativeF4bInWorldMediaFormat format = NativeF4bInWorldMediaFormat::BGRA8_UNORM;
    bool flipVertical = false;
    NativeF4aDependencySource sourceProvenance = NativeF4aDependencySource::NativeSelfContained;
    std::vector<std::uint8_t> pixelBytes;

    bool valid() const noexcept
    {
        if (!mediaAssetId || mediaAssetId == invalidCompletion ||
            !contentRevision || contentRevision == invalidCompletion ||
            !width || !height || width > 8192u || height > 8192u)
        {
            return false;
        }
        if (sourceProvenance != NativeF4aDependencySource::NativeSelfContained)
            return false;
        const std::uint32_t minPitch = width * 4u;
        if (sourceRowPitchBytes < minPitch)
            return false;
        const std::size_t requiredBytes =
            static_cast<std::size_t>(height - 1u) * sourceRowPitchBytes + minPitch;
        return pixelBytes.size() >= requiredBytes;
    }

    bool toSkyTextureSnapshot(SkyTextureSnapshot& outSnap) const
    {
        outSnap = {};
        if (!valid()) return false;

        SkyTextureMip mip0{};
        mip0.width = width;
        mip0.height = height;
        mip0.bytes.resize(static_cast<std::size_t>(width) * height * 4u);

        for (std::uint32_t dstY = 0; dstY < height; ++dstY)
        {
            const std::uint32_t srcY = flipVertical ? (height - 1u - dstY) : dstY;
            const std::uint8_t* srcRow =
                pixelBytes.data() + static_cast<std::size_t>(srcY) * sourceRowPitchBytes;
            std::uint8_t* dstRow =
                mip0.bytes.data() + static_cast<std::size_t>(dstY) * width * 4u;

            for (std::uint32_t x = 0; x < width; ++x)
            {
                const std::uint8_t c0 = srcRow[x * 4u + 0u];
                const std::uint8_t c1 = srcRow[x * 4u + 1u];
                const std::uint8_t c2 = srcRow[x * 4u + 2u];
                const std::uint8_t c3 = srcRow[x * 4u + 3u];
                if (format == NativeF4bInWorldMediaFormat::BGRA8_UNORM)
                {
                    dstRow[x * 4u + 0u] = c2; // R
                    dstRow[x * 4u + 1u] = c1; // G
                    dstRow[x * 4u + 2u] = c0; // B
                    dstRow[x * 4u + 3u] = c3; // A
                }
                else
                {
                    dstRow[x * 4u + 0u] = c0;
                    dstRow[x * 4u + 1u] = c1;
                    dstRow[x * 4u + 2u] = c2;
                    dstRow[x * 4u + 3u] = c3;
                }
            }
        }

        outSnap.resource = mediaAssetId;
        outSnap.revision = contentRevision;
        outSnap.role = SkyTextureRole::Environment;
        outSnap.format = SkyTextureFormat::LinearRGBA8;
        outSnap.u = SkyTextureWrap::Clamp;
        outSnap.v = SkyTextureWrap::Clamp;
        outSnap.filter = SkyTextureFilter::Linear;
        outSnap.lastMip = 0u;
        outSnap.mips = {std::move(mip0)};
        return true;
    }
};

// Explicitly inventoried GL offscreen/tool pass exception permitted in F4b and retired in F4c.
// Must never act as a hidden producer of world DLSS inputs.
struct NativeF4bGlToolExceptionContract
{
    Id exceptionId = 0;
    std::string exceptionName;
    bool retiredInF4c = true;
    bool feedsWorldDlssInput = false;
    bool modifiesWorldBeforeDlss = false;
    bool readsVerifiedNativeDepthOrIdContract = true;

    bool validForF4b() const noexcept
    {
        return exceptionId != 0 &&
               !exceptionName.empty() &&
               retiredInF4c &&
               !feedsWorldDlssInput &&
               !modifiesWorldBeforeDlss;
    }
};

// Provenance audit of all world sources feeding the main scene before DLSS in F4b.
struct NativeF4bWorldDependencies
{
    NativeF4aDependencySource skyAndAtmosphere = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource waterSurfaceAndOptics = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource reflectionProbes = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource impostorAtlas = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource directionalAndProjectorShadows = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource planarHeroMirror = NativeF4aDependencySource::Absent;
    NativeF4aDependencySource inWorldMediaSurfaces = NativeF4aDependencySource::Absent;
    NativeF4aDependencySource orderedAlphaAndParticles = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource avatarAndControlRigs = NativeF4aDependencySource::NativeSelfContained;
    NativeF4aDependencySource postAndLightingEffects = NativeF4aDependencySource::NativeSelfContained;

    bool glWorldProducerRequested = false;
    bool glToD3d12InputCopyRequested = false;

    std::vector<Id> activeInWorldMediaAssetIds;
    std::vector<NativeF4bGlToolExceptionContract> glToolExceptions;

    bool hasImportedGlWorldDependency() const noexcept
    {
        return skyAndAtmosphere == NativeF4aDependencySource::ImportedFromOpenGL ||
               waterSurfaceAndOptics == NativeF4aDependencySource::ImportedFromOpenGL ||
               reflectionProbes == NativeF4aDependencySource::ImportedFromOpenGL ||
               impostorAtlas == NativeF4aDependencySource::ImportedFromOpenGL ||
               directionalAndProjectorShadows == NativeF4aDependencySource::ImportedFromOpenGL ||
               planarHeroMirror == NativeF4aDependencySource::ImportedFromOpenGL ||
               inWorldMediaSurfaces == NativeF4aDependencySource::ImportedFromOpenGL ||
               orderedAlphaAndParticles == NativeF4aDependencySource::ImportedFromOpenGL ||
               avatarAndControlRigs == NativeF4aDependencySource::ImportedFromOpenGL ||
               postAndLightingEffects == NativeF4aDependencySource::ImportedFromOpenGL;
    }

    bool hasGlProducerOrInputCopyRequest() const noexcept
    {
        return glWorldProducerRequested || glToD3d12InputCopyRequested;
    }
};

// Auxiliary source camera pass request for F4b (Shadows, Default/Local Probes, Impostor Atlas, Planar Mirror).
struct NativeF4bAuxiliarySourceRequest
{
    NativeCameraProfileKind profileKind = NativeCameraProfileKind::ShadowCascade;
    std::uint32_t subPassIndex = 0;
    Id publishedAssetId = 0;
    std::uint64_t contentRevision = 1;
    NativeCameraStateContract camera{};
    std::uint32_t activeFeatureMask = 0;
    NativeDefaultProbeLightPassContract defaultProbeLights{};
    NativeWaterOpticsContract waterOptics{};
    NativeHdriEnvironmentContract hdriEnvironment{};
    NativePlanarMirrorContract planarMirror{};
    NativeContinuousUpdatePriority priority = NativeContinuousUpdatePriority::ShadowAndProjector;
    bool autoPopulateDrawsFromRegistry = true;
    bool mandatoryThisFrame = false;
    std::vector<NativeSceneDrawCommand> explicitDraws;
};

struct NativeF4bHandoffAndSourceTelemetry
{
    std::uint64_t admittedF4bTicks = 0;
    std::uint64_t rejectedF4bTicks = 0;
    std::uint64_t rejectedImportedGlWorldCount = 0;
    std::uint64_t rejectedGlProducerOrInputCopyCount = 0;
    std::uint64_t rejectedInvalidInWorldMediaCount = 0;
    std::uint64_t rejectedInvalidGlToolExceptionCount = 0;
    std::uint64_t rejectedSceneOrAuxAdmissionCount = 0;

    // Input handoff before DLSS on admitted F4b frames (strictly 0)
    std::uint64_t glToD3d12WorldInputCopiesOnAdmittedF4b = 0;
    std::uint64_t glPreDlssWorldSyncCountOnAdmittedF4b = 0;

    // Output handoff after DLSS to GL UI/presenter (remains until F4c, tracked separately)
    std::uint64_t d3d12ToGlOutputHandoffs = 0;
    std::uint64_t outputHandoffBytes = 0;

    // Inventoried F4b GL tool exceptions and native in-world media uploads
    std::uint64_t recordedGlToolExceptionsCount = 0;
    std::uint64_t inWorldMediaUploadsCount = 0;
    std::uint64_t inWorldMediaUploadBytes = 0;
    std::uint64_t rejectedInWorldMediaUploadsCount = 0;

    // Auxiliary producer pass execution & reuse telemetry
    std::uint64_t executedShadowAuxPasses = 0;
    std::uint64_t executedReflectionProbeAuxPasses = 0;
    std::uint64_t executedImpostorAuxPasses = 0;
    std::uint64_t executedPlanarMirrorAuxPasses = 0;
    std::uint64_t skippedUnchangedAuxPasses = 0;

    // Full-world feature coverage counters across admitted F4b frames
    std::uint64_t waterFramesAboveSurface = 0;
    std::uint64_t waterFramesUnderwater = 0;
    std::uint64_t orderedAlphaPreWaterDrawsTotal = 0;
    std::uint64_t orderedAlphaPostWaterDrawsTotal = 0;
    std::uint64_t particleDrawsTotal = 0;
    std::uint64_t customAndSystemAvatarDrawsTotal = 0;
};

struct NativeF4bExecutionRequest
{
    NativeSceneProfilePacket mainScenePacket{};
    std::vector<NativeF4bAuxiliarySourceRequest> auxiliarySourcePasses;
    NativeF4bWorldDependencies dependencies{};
    NativeF4aOutputContract outputContract{};
    NativeF4aToolDepthSurfaceContract toolDepthContract{};
    bool autoPopulateMainDrawsFromRegistry = false;
    bool sortDrawsDeterministically = true;
    bool reuseAuxSourcePassesWhenUnchanged = true;
    bool executeGpuTemporalResolve = false;
    bool recordOutputToGlHandoff = true;
};

struct NativeF4bTickReceipt
{
    NativeF4bProfileCheck profileCheck = NativeF4bProfileCheck::RejectedBridgeUnavailable;
    bool glWorldProducerUsed = false;
    bool coherentDlssInputs = false;
    bool auxPassesIsolatedFromTemporalHistory = true;
    std::uint64_t deviceEpoch = 0;
    std::uint64_t frameNumber = 0;
    Extent renderExtent{};
    Extent outputExtent{};
    NativeF4aOutputContract outputContract{};
    NativeF4aToolDepthSurfaceContract toolDepthContract{};
    NativeF4aCpuPreparationBreakdown cpuBreakdown{};
    NativeF4bHandoffAndSourceTelemetry handoffTelemetry{};
    NativeContinuousTickReceipt continuousTickReceipt{};
    NativeTemporalMotionFrameReceipt temporalResolveReceipt{};
};

// Computes projected view depth along camera.forward from camera.origin for back-to-front alpha sorting.
inline float computeF4bDrawProjectedCameraDepth(
    const NativeSceneDrawCommand& draw,
    const NativeCameraStateContract& camera) noexcept
{
    // Translation of row-major modelMatrix is in row 3: [12, 13, 14] (or column 3 [3, 7, 11]; sum both for generality)
    const float wx = draw.modelMatrix[12] + draw.modelMatrix[3];
    const float wy = draw.modelMatrix[13] + draw.modelMatrix[7];
    const float wz = draw.modelMatrix[14] + draw.modelMatrix[11];
    const float dx = wx - camera.origin[0];
    const float dy = wy - camera.origin[1];
    const float dz = wz - camera.origin[2];
    const float proj = dx * camera.forward[0] + dy * camera.forward[1] + dz * camera.forward[2];
    return std::isfinite(proj) ? proj : 0.0f;
}

// Deterministic stage- and depth-aware sorting for F4b full-world scenes:
//   - Strictly preserves stage order (ShadowCaster -> OpaqueWorld -> FullbrightAndShiny ->
//     PostBump -> DefaultProbeBaseSoften -> DefaultProbeAdditiveLocalLights ->
//     DefaultProbeAtmosphere -> WorldAlphaBeforeWater -> WaterSurfaceAndOptics ->
//     WorldAlphaAfterWater -> UiOverlay).
//   - Within transparent alpha/particle stages (WorldAlphaBeforeWater, WorldAlphaAfterWater),
//     sorts back-to-front (descending projected camera depth) with deterministic tie-breaking.
//   - Within opaque/mask stages, sorts by (material.family, shader.program, blendMode, bufferId, firstIndex, drawId).
inline void sortF4bFullWorldDrawsDeterministically(
    std::vector<NativeSceneDrawCommand>& ioDraws,
    const NativeCameraStateContract& camera)
{
    std::sort(
        ioDraws.begin(),
        ioDraws.end(),
        [&](const NativeSceneDrawCommand& a, const NativeSceneDrawCommand& b) noexcept
        {
            if (a.passStage != b.passStage)
                return static_cast<unsigned>(a.passStage) < static_cast<unsigned>(b.passStage);

            if (a.passStage == NativeScenePassStage::WorldAlphaBeforeWater ||
                a.passStage == NativeScenePassStage::WorldAlphaAfterWater)
            {
                const float depthA = computeF4bDrawProjectedCameraDepth(a, camera);
                const float depthB = computeF4bDrawProjectedCameraDepth(b, camera);
                if (std::fabs(depthA - depthB) > 1e-5f)
                    return depthA > depthB; // Back-to-front (farther first)
            }

            if (a.material.family != b.material.family)
                return static_cast<unsigned>(a.material.family) < static_cast<unsigned>(b.material.family);
            if (a.shader.program != b.shader.program)
                return static_cast<unsigned>(a.shader.program) < static_cast<unsigned>(b.shader.program);
            if (a.renderState.blendMode != b.renderState.blendMode)
                return static_cast<unsigned>(a.renderState.blendMode) < static_cast<unsigned>(b.renderState.blendMode);
            if (a.vertexBufferId != b.vertexBufferId)
                return a.vertexBufferId < b.vertexBufferId;
            if (a.firstIndex != b.firstIndex)
                return a.firstIndex < b.firstIndex;
            return a.drawId < b.drawId;
        });
}

inline std::uint64_t computeF4bAuxPassSignature(const NativeSceneProfilePacket& auxPacket) noexcept
{
    std::uint64_t h = 14695981039346656037ull;
    for (const auto& d : auxPacket.basePacket.sceneDraws)
    {
        f4a_detail::mixHash64(h, f4a_detail::hashShadowCasterDraw(d));
    }
    f4a_detail::mixHash64(
        h,
        f4a_detail::hashCameraState(auxPacket.basePacket.camera, auxPacket.basePacket.sceneTarget.extent));
    f4a_detail::mixHash64(h, static_cast<std::uint64_t>(auxPacket.profileKind));
    f4a_detail::mixHash64(h, static_cast<std::uint64_t>(auxPacket.subPassIndex + 1u));
    f4a_detail::mixHash64(h, static_cast<std::uint64_t>(auxPacket.activeFeatureMask));
    if (auxPacket.defaultProbeLights.enabled)
    {
        f4a_detail::mixHash64(
            h,
            static_cast<std::uint64_t>(auxPacket.defaultProbeLights.totalSubmittedLocalLightDraws));
    }
    if (auxPacket.waterOptics.enabled)
    {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &auxPacket.waterOptics.waterFogDensity, sizeof(bits));
        f4a_detail::mixHash64(h, static_cast<std::uint64_t>(bits));
    }
    return h == 0 ? 1ull : h;
}

inline NativeF4bProfileCheck evaluateNativeF4bProfileAdmission(
    const NativeSceneProfilePacket& mainPacket,
    const std::vector<NativeSceneProfilePacket>& auxPackets,
    const NativeF4bWorldDependencies& dependencies,
    const NativeF4aOutputContract& outputContract,
    const NativeF4aToolDepthSurfaceContract& toolDepthContract,
    const std::unordered_map<Id, std::uint64_t>& registeredInWorldMediaRevisions,
    std::uint64_t expectedDeviceEpoch) noexcept
{
    if (expectedDeviceEpoch == 0 ||
        mainPacket.profileKind != NativeCameraProfileKind::MainScene ||
        mainPacket.basePacket.epoch != expectedDeviceEpoch ||
        !mainPacket.basePacket.valid() ||
        mainPacket.basePacket.sceneDraws.empty())
    {
        return NativeF4bProfileCheck::RejectedInvalidPacketOrEpoch;
    }

    if (!outputContract.valid() ||
        outputContract.renderWidth != mainPacket.basePacket.sceneTarget.extent.width ||
        outputContract.renderHeight != mainPacket.basePacket.sceneTarget.extent.height ||
        outputContract.renderWidth != mainPacket.basePacket.camera.viewport.width ||
        outputContract.renderHeight != mainPacket.basePacket.camera.viewport.height)
    {
        return NativeF4bProfileCheck::RejectedInvalidOutputOrDepthContract;
    }

    if (!toolDepthContract.validForEpochAndExtent(
            expectedDeviceEpoch,
            mainPacket.basePacket.frame.number,
            outputContract.renderWidth,
            outputContract.renderHeight))
    {
        return NativeF4bProfileCheck::RejectedInvalidOutputOrDepthContract;
    }

    // 1. Reject any GL world producer or GL->D3D12 InputCopy before DLSS
    if (dependencies.hasGlProducerOrInputCopyRequest())
    {
        return NativeF4bProfileCheck::RejectedGlWorldProducerOrInputCopy;
    }

    // 2. Reject any ImportedFromOpenGL world dependency
    if (dependencies.hasImportedGlWorldDependency())
    {
        return NativeF4bProfileCheck::RejectedImportedGlWorldDependency;
    }

    // 3. Validate all declared F4b GL tool exceptions (must be named, retired in F4c, and never feed DLSS)
    for (const auto& ex : dependencies.glToolExceptions)
    {
        if (!ex.validForF4b())
        {
            return NativeF4bProfileCheck::RejectedInvalidGlToolException;
        }
    }

    // 4. Validate active in-world media surfaces against the native in-world media registry
    if (!dependencies.activeInWorldMediaAssetIds.empty())
    {
        if (dependencies.inWorldMediaSurfaces != NativeF4aDependencySource::NativeSelfContained)
        {
            return NativeF4bProfileCheck::RejectedUnregisteredOrInvalidInWorldMedia;
        }
        for (const Id mediaId : dependencies.activeInWorldMediaAssetIds)
        {
            if (mediaId == 0 || registeredInWorldMediaRevisions.find(mediaId) == registeredInWorldMediaRevisions.end())
            {
                return NativeF4bProfileCheck::RejectedUnregisteredOrInvalidInWorldMedia;
            }
        }
    }

    // 5. Validate all auxiliary source passes
    for (const auto& aux : auxPackets)
    {
        if (aux.profileKind == NativeCameraProfileKind::MainScene ||
            aux.basePacket.epoch != expectedDeviceEpoch ||
            !aux.basePacket.valid() ||
            aux.basePacket.sceneDraws.empty() ||
            doesCameraProfileOwnTemporalHistory(classifyCameraSourceProfile(aux.profileKind)))
        {
            return NativeF4bProfileCheck::RejectedAuxiliaryPassAdmission;
        }
        if (!evaluateSceneProfileAdmission(aux).admitted())
        {
            return NativeF4bProfileCheck::RejectedAuxiliaryPassAdmission;
        }
    }

    // 6. Validate MainScene admission across the full 26-feature M3 matrix
    if (!evaluateSceneProfileAdmission(mainPacket).admitted())
    {
        return NativeF4bProfileCheck::RejectedMainSceneAdmission;
    }

    return NativeF4bProfileCheck::AdmittedFullNativeWorld;
}

} // namespace firedodo_native
