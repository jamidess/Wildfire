// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 M5 — Motion, Temporal History & Full Native DLSS/TAA Path.
// Defines the canonical temporal contract across scene rasterization, velocity
// generation, SSR previous-frame reflection reprojection, temporal auto-exposure
// & glow persistence, native temporal/spatial upscalers, and public NGX DLSS.
#pragma once

#include "firedodo_native_session.h"
#include "firedodo_native_scene_profiles.h"
#include "firedodo_native_scene_resolve.h"
#if (defined(FIREDODO_HAS_NVIDIA_NGX_SDK) && FIREDODO_HAS_NVIDIA_NGX_SDK) || (!defined(FIREDODO_HAS_NVIDIA_NGX_SDK) && defined(__has_include) && __has_include(<nvsdk_ngx.h>))
#define FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS 1
#include "firedodo_native_dlss.h"
#include "firedodo_native_dlss_scene_resolve.h"
#include "firedodo_ngx_dynamic_dispatch.h"
#else
#define FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS 0
#endif
#include "firedodo_native_ssr.h"
#include "firedodo_native_ssr_resources.h"
#include "firedodo_native_exposure.h"
#include "firedodo_native_exposure_scene.h"
#include "firedodo_native_frame.h"
#include "firedodo_native_targets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace firedodo_native
{

#if !FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
enum class DlssQuality
{
    Performance,
    Balanced,
    Quality,
    UltraPerformance,
    DLAA
};
#endif

inline constexpr std::array<float, 16> makeIdentityMatrix4() noexcept
{
    return {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f};
}

enum class NativeCameraSourceProfile : std::uint8_t
{
    MainCamera = 0,
    ReflectionWaterClip = 1,
    ShadowDirectionalAndProjector = 2,
    ReflectionProbeCapture = 3,
    ImpostorCapture = 4,
    MirrorPlanarAux = 5,
    DepthOfFieldAux = 6
};

inline constexpr const char* nativeCameraSourceProfileName(
    NativeCameraSourceProfile profile) noexcept
{
    switch (profile)
    {
    case NativeCameraSourceProfile::MainCamera: return "MainCamera";
    case NativeCameraSourceProfile::ReflectionWaterClip: return "ReflectionWaterClip";
    case NativeCameraSourceProfile::ShadowDirectionalAndProjector: return "ShadowDirectionalAndProjector";
    case NativeCameraSourceProfile::ReflectionProbeCapture: return "ReflectionProbeCapture";
    case NativeCameraSourceProfile::ImpostorCapture: return "ImpostorCapture";
    case NativeCameraSourceProfile::MirrorPlanarAux: return "MirrorPlanarAux";
    case NativeCameraSourceProfile::DepthOfFieldAux: return "DepthOfFieldAux";
    }
    return "UnknownCameraSourceProfile";
}

inline constexpr NativeCameraSourceProfile classifyCameraSourceProfile(
    NativeCameraProfileKind kind) noexcept
{
    switch (kind)
    {
    case NativeCameraProfileKind::MainScene:
        return NativeCameraSourceProfile::MainCamera;
    case NativeCameraProfileKind::ShadowCascade:
    case NativeCameraProfileKind::ProjectorShadow:
        return NativeCameraSourceProfile::ShadowDirectionalAndProjector;
    case NativeCameraProfileKind::ReflectionProbeDefaultFace:
    case NativeCameraProfileKind::ReflectionProbeLocalFace:
        return NativeCameraSourceProfile::ReflectionProbeCapture;
    case NativeCameraProfileKind::ImpostorAtlas:
        return NativeCameraSourceProfile::ImpostorCapture;
    case NativeCameraProfileKind::PlanarHeroMirror:
        return NativeCameraSourceProfile::MirrorPlanarAux;
    default:
        return NativeCameraSourceProfile::ReflectionWaterClip;
    }
}

inline constexpr bool doesCameraProfileOwnTemporalHistory(
    NativeCameraSourceProfile profile) noexcept
{
    return profile == NativeCameraSourceProfile::MainCamera;
}

enum class NativeUpscaleMode : std::uint8_t
{
    DlssSuperResolution = 0,
    NativeTemporalUpscale = 1,
    NativeSpatialUpscale = 2
};

inline constexpr const char* nativeUpscaleModeName(NativeUpscaleMode mode) noexcept
{
    switch (mode)
    {
    case NativeUpscaleMode::DlssSuperResolution: return "DlssSuperResolution";
    case NativeUpscaleMode::NativeTemporalUpscale: return "NativeTemporalUpscale";
    case NativeUpscaleMode::NativeSpatialUpscale: return "NativeSpatialUpscale";
    }
    return "UnknownUpscaleMode";
}

inline constexpr bool doesUpscaleModeUseTemporalHistory(NativeUpscaleMode mode) noexcept
{
    return mode == NativeUpscaleMode::DlssSuperResolution ||
           mode == NativeUpscaleMode::NativeTemporalUpscale;
}

inline constexpr bool doesCameraProfileApplyTemporalJitter(
    NativeCameraSourceProfile profile,
    NativeUpscaleMode mode) noexcept
{
    return doesCameraProfileOwnTemporalHistory(profile) &&
           doesUpscaleModeUseTemporalHistory(mode);
}

enum class NativeVelocityWritePolicy : std::uint8_t
{
    OpaqueOrAlphaMaskDeforming = 0,
    SkyDomeFarPlane = 1,
    WaterSurfaceVelocity = 2,
    TransparentHoldoutNoOverwrite = 3
};

inline constexpr const char* nativeVelocityWritePolicyName(
    NativeVelocityWritePolicy policy) noexcept
{
    switch (policy)
    {
    case NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming:
        return "OpaqueOrAlphaMaskDeforming";
    case NativeVelocityWritePolicy::SkyDomeFarPlane:
        return "SkyDomeFarPlane";
    case NativeVelocityWritePolicy::WaterSurfaceVelocity:
        return "WaterSurfaceVelocity";
    case NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite:
        return "TransparentHoldoutNoOverwrite";
    }
    return "UnknownVelocityWritePolicy";
}

inline constexpr bool doesVelocityPolicyWriteMotionTarget(
    NativeVelocityWritePolicy policy) noexcept
{
    return policy != NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite;
}

inline constexpr bool doesVelocityPolicyWriteDepth(
    NativeVelocityWritePolicy policy) noexcept
{
    return policy != NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite;
}

inline constexpr NativeVelocityWritePolicy selectVelocityWritePolicy(
    const NativeSceneDrawCommand& draw) noexcept
{
    if (draw.passStage == NativeScenePassStage::DefaultProbeAtmosphere)
    {
        return NativeVelocityWritePolicy::SkyDomeFarPlane;
    }
    if (draw.passStage == NativeScenePassStage::WaterSurfaceAndOptics ||
        draw.material.family == NativeMaterialFamily::WaterSurface)
    {
        return NativeVelocityWritePolicy::WaterSurfaceVelocity;
    }
    if (draw.passStage == NativeScenePassStage::WorldAlphaBeforeWater ||
        draw.passStage == NativeScenePassStage::WorldAlphaAfterWater ||
        draw.material.family == NativeMaterialFamily::ParticleAlpha ||
        draw.material.family == NativeMaterialFamily::ParticleAdditive ||
        draw.material.family == NativeMaterialFamily::PbrAlphaBlend ||
        draw.material.family == NativeMaterialFamily::SimpleAlphaBlend ||
        draw.material.family == NativeMaterialFamily::LegacyAlphaBlend ||
        (!draw.renderState.depthWrite &&
         draw.renderState.blendMode != NativeBlendMode::Opaque))
    {
        return NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite;
    }
    return NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming;
}


inline float haltonRadicalInverse(std::uint32_t index1Based, std::uint32_t base) noexcept
{
    if (base < 2u) return 0.0f;
    float result = 0.0f;
    float f = 1.0f / static_cast<float>(base);
    std::uint32_t i = index1Based;
    while (i > 0u)
    {
        result += f * static_cast<float>(i % base);
        i /= base;
        f /= static_cast<float>(base);
    }
    return result;
}

inline std::uint32_t recommendedHaltonPhaseCount(Extent renderExtent, Extent outputExtent) noexcept
{
    if (!renderExtent.valid() || !outputExtent.valid()) return 16u;
    const double scaleX = static_cast<double>(outputExtent.width) /
                          static_cast<double>(renderExtent.width);
    const double scaleY = static_cast<double>(outputExtent.height) /
                          static_cast<double>(renderExtent.height);
    const double scaleSq = std::max(1.0, scaleX * scaleY);
    const std::uint32_t phases = static_cast<std::uint32_t>(std::lround(8.0 * scaleSq));
    return std::clamp(phases, 8u, 64u);
}

inline void computeHaltonJitterRenderPixels(
    Id frameNumber,
    std::uint32_t phaseCount,
    float& outJitterX,
    float& outJitterY) noexcept
{
    const std::uint32_t safePhases = std::max<std::uint32_t>(1u, phaseCount);
    const std::uint32_t phaseIndex1Based =
        static_cast<std::uint32_t>((frameNumber == 0 ? 0u : (frameNumber - 1u)) % safePhases) + 1u;
    outJitterX = haltonRadicalInverse(phaseIndex1Based, 2u) - 0.5f;
    outJitterY = haltonRadicalInverse(phaseIndex1Based, 3u) - 0.5f;
}

// Applies subpixel camera jitter (in render pixels, [-0.5, +0.5]) to a row-major
// projection matrix (clip = posView * proj). Preserves exact unjittered matrix
// separately so motion vectors remain strictly unjittered.
inline void applySubpixelJitterToProjection(
    const std::array<float, 16>& unjitteredProj,
    float jitterRenderPixelsX,
    float jitterRenderPixelsY,
    Extent renderExtent,
    std::array<float, 16>& outJitteredProj) noexcept
{
    outJitteredProj = unjitteredProj;
    if (!renderExtent.valid()) return;
    const float ndcOffsetX = (2.0f * jitterRenderPixelsX) /
                             static_cast<float>(renderExtent.width);
    const float ndcOffsetY = (-2.0f * jitterRenderPixelsY) /
                             static_cast<float>(renderExtent.height);
    for (int row = 0; row < 4; ++row)
    {
        const float wCoeff = unjitteredProj[row * 4 + 3];
        outJitteredProj[row * 4 + 0] += ndcOffsetX * wCoeff;
        outJitteredProj[row * 4 + 1] += ndcOffsetY * wCoeff;
    }
}

// Analytical unjittered motion vector in render pixels: previousRenderPixel - currentRenderPixel.
inline void computeAnalyticalRenderPixelMotionVector(
    const std::array<float, 3>& prevWorldPos,
    const std::array<float, 16>& prevUnjitteredViewProj,
    const std::array<float, 3>& currWorldPos,
    const std::array<float, 16>& currUnjitteredViewProj,
    Extent renderExtent,
    Reset resetReason,
    float& outMotionX,
    float& outMotionY) noexcept
{
    if (resetReason != Reset::None || !renderExtent.valid())
    {
        outMotionX = 0.0f;
        outMotionY = 0.0f;
        return;
    }

    auto transformClip = [](const std::array<float, 3>& p, const std::array<float, 16>& m)
    {
        std::array<float, 4> c{};
        for (int j = 0; j < 4; ++j)
        {
            c[j] = p[0] * m[0 * 4 + j] +
                   p[1] * m[1 * 4 + j] +
                   p[2] * m[2 * 4 + j] +
                   1.0f * m[3 * 4 + j];
        }
        return c;
    };

    const auto prevClip = transformClip(prevWorldPos, prevUnjitteredViewProj);
    const auto currClip = transformClip(currWorldPos, currUnjitteredViewProj);
    const float prevW = std::fabs(prevClip[3]) > 1e-6f ? prevClip[3] : 1.0f;
    const float currW = std::fabs(currClip[3]) > 1e-6f ? currClip[3] : 1.0f;

    const float prevNdcX = prevClip[0] / prevW;
    const float prevNdcY = prevClip[1] / prevW;
    const float currNdcX = currClip[0] / currW;
    const float currNdcY = currClip[1] / currW;

    outMotionX = (prevNdcX - currNdcX) * 0.5f * static_cast<float>(renderExtent.width);
    outMotionY = (currNdcY - prevNdcY) * 0.5f * static_cast<float>(renderExtent.height);
}

struct NativeTemporalCanonicalContract
{
    Config config{};
    Frame frame{};
    NativeCameraSourceProfile cameraProfile = NativeCameraSourceProfile::MainCamera;
    NativeUpscaleMode upscaleMode = NativeUpscaleMode::DlssSuperResolution;
    DlssQuality dlssQuality = DlssQuality::Quality;
    DXGI_FORMAT hdrColorFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    DXGI_FORMAT depthResourceFormat = DXGI_FORMAT_R32_TYPELESS;
    DXGI_FORMAT depthDsvFormat = DXGI_FORMAT_D32_FLOAT;
    DXGI_FORMAT depthSrvFormat = DXGI_FORMAT_R32_FLOAT;
    DXGI_FORMAT motionVectorFormat = DXGI_FORMAT_R32G32_FLOAT;
    DXGI_FORMAT resolvedHdrFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    float mvScaleX = 1.0f;
    float mvScaleY = 1.0f;
    bool motionIsUnjitteredPrevMinusCurrRenderPixels = true;
    bool depthIsForwardZeroToOne = true;
    float frameDeltaMilliseconds = 16.6667f;

    bool valid() const noexcept
    {
        if (!config.valid()) return false;
        if (upscaleMode == NativeUpscaleMode::DlssSuperResolution &&
            dlssQuality == DlssQuality::DLAA &&
            (config.render.width != config.output.width ||
             config.render.height != config.output.height))
        {
            return false;
        }
        if (hdrColorFormat != DXGI_FORMAT_R16G16B16A16_FLOAT ||
            depthResourceFormat != DXGI_FORMAT_R32_TYPELESS ||
            depthDsvFormat != DXGI_FORMAT_D32_FLOAT ||
            depthSrvFormat != DXGI_FORMAT_R32_FLOAT ||
            motionVectorFormat != DXGI_FORMAT_R32G32_FLOAT ||
            resolvedHdrFormat != DXGI_FORMAT_R16G16B16A16_FLOAT)
        {
            return false;
        }
        if (std::fabs(mvScaleX - 1.0f) > 1e-6f ||
            std::fabs(mvScaleY - 1.0f) > 1e-6f ||
            !motionIsUnjitteredPrevMinusCurrRenderPixels ||
            !depthIsForwardZeroToOne)
        {
            return false;
        }
        if (!std::isfinite(frameDeltaMilliseconds) || frameDeltaMilliseconds <= 0.0f)
            return false;
        if (doesCameraProfileOwnTemporalHistory(cameraProfile))
            return frame.valid();
        return true;
    }
};

struct NativeVertexDeformationParams
{
    float amplitude = 0.0f;
    float frequency = 1.0f;
    float phaseTime = 0.0f;
    std::array<float, 2> windDirection{1.0f, 0.0f};
};

struct NativeImpostorMotionTransform
{
    bool active = false;
    std::array<float, 3> anchorPosition{0.0f, 0.0f, 0.0f};
    std::array<float, 3> rightAxis{1.0f, 0.0f, 0.0f};
    std::array<float, 3> upAxis{0.0f, 1.0f, 0.0f};
    std::array<float, 2> halfExtents{1.0f, 1.0f};
};

inline std::array<float, 3> evaluateDeformedSkinnedVertexPosition(
    const std::array<float, 3>& baseLocalPos,
    const std::array<float, 4>& blendWeightsAndPackedJoint,
    bool isSkinnedRigged,
    const std::array<float, 330>& skinPaletteRows,
    bool hasVertexDeformation,
    const NativeVertexDeformationParams& deform,
    const NativeImpostorMotionTransform& impostor,
    const std::array<float, 2>& uv = {0.5f, 0.5f}) noexcept
{
    std::array<float, 3> pos = baseLocalPos;
    if (impostor.active)
    {
        const float sx = (uv[0] * 2.0f - 1.0f) * impostor.halfExtents[0];
        const float sy = (uv[1] * 2.0f - 1.0f) * impostor.halfExtents[1];
        pos[0] = impostor.anchorPosition[0] + impostor.rightAxis[0] * sx + impostor.upAxis[0] * sy;
        pos[1] = impostor.anchorPosition[1] + impostor.rightAxis[1] * sx + impostor.upAxis[1] * sy;
        pos[2] = impostor.anchorPosition[2] + impostor.rightAxis[2] * sx + impostor.upAxis[2] * sy;
    }
    if (isSkinnedRigged)
    {
        const float w0 = std::max(0.0f, blendWeightsAndPackedJoint[0]);
        const float w1 = std::max(0.0f, blendWeightsAndPackedJoint[1]);
        const float w2 = std::max(0.0f, blendWeightsAndPackedJoint[2]);
        const float w3 = std::max(0.0f, 1.0f - (w0 + w1 + w2));
        const float wSum = w0 + w1 + w2 + w3;
        const float invSum = wSum > 1e-5f ? (1.0f / wSum) : 1.0f;
        const float nw[4] = {w0 * invSum, w1 * invSum, w2 * invSum, w3 * invSum};

        const int baseJoint = std::clamp(
            static_cast<int>(std::floor(blendWeightsAndPackedJoint[3] * 255.0f + 0.5f)),
            0, 109);
        const int joints[4] = {
            baseJoint,
            std::min(baseJoint + 1, 109),
            std::min(baseJoint + 2, 109),
            std::min(baseJoint + 3, 109)};

        std::array<float, 3> skinned{0.0f, 0.0f, 0.0f};
        for (int k = 0; k < 4; ++k)
        {
            const std::size_t rowBase = static_cast<std::size_t>(joints[k]) * 12u;
            const float rx = pos[0] * skinPaletteRows[rowBase + 0] +
                             pos[1] * skinPaletteRows[rowBase + 1] +
                             pos[2] * skinPaletteRows[rowBase + 2] +
                             skinPaletteRows[rowBase + 3];
            const float ry = pos[0] * skinPaletteRows[rowBase + 4] +
                             pos[1] * skinPaletteRows[rowBase + 5] +
                             pos[2] * skinPaletteRows[rowBase + 6] +
                             skinPaletteRows[rowBase + 7];
            const float rz = pos[0] * skinPaletteRows[rowBase + 8] +
                             pos[1] * skinPaletteRows[rowBase + 9] +
                             pos[2] * skinPaletteRows[rowBase + 10] +
                             skinPaletteRows[rowBase + 11];
            skinned[0] += nw[k] * rx;
            skinned[1] += nw[k] * ry;
            skinned[2] += nw[k] * rz;
        }
        pos = skinned;
    }
    if (hasVertexDeformation && std::fabs(deform.amplitude) > 1e-7f)
    {
        const float flexWeight = std::clamp(blendWeightsAndPackedJoint[0], 0.0f, 1.0f);
        const float wave = std::sin(
            deform.phaseTime * deform.frequency +
            baseLocalPos[0] * 1.5f +
            baseLocalPos[1] * 2.0f);
        pos[0] += deform.windDirection[0] * deform.amplitude * flexWeight * wave;
        pos[1] += deform.windDirection[1] * deform.amplitude * flexWeight * wave;
    }
    return pos;
}

inline std::array<float, 3> transformLocalToWorldPoint(
    const std::array<float, 3>& localPos,
    const std::array<float, 16>& worldMatrix) noexcept
{
    return {
        localPos[0] * worldMatrix[0] + localPos[1] * worldMatrix[4] + localPos[2] * worldMatrix[8] + worldMatrix[12],
        localPos[0] * worldMatrix[1] + localPos[1] * worldMatrix[5] + localPos[2] * worldMatrix[9] + worldMatrix[13],
        localPos[0] * worldMatrix[2] + localPos[1] * worldMatrix[6] + localPos[2] * worldMatrix[10] + worldMatrix[14]};
}

struct NativeEntityMotionState
{
    Id entityId = 0;
    Id lastUpdatedFrame = 0;
    bool hasHistory = false;
    bool isSkinnedRigged = false;
    bool hasVertexDeformation = false;
    NativeVelocityWritePolicy velocityPolicy = NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming;

    std::array<float, 16> prevWorldMatrix = makeIdentityMatrix4();
    std::array<float, 16> currWorldMatrix = makeIdentityMatrix4();

    // 110 joints * 3 affine rows (float4) = 330 float4s = 1320 floats.
    // Stored as 110 * 12 floats (3 rows of 4 floats per joint, up to joint index 109).
    std::array<float, 1320> prevSkinPaletteFloats{};
    std::array<float, 1320> currSkinPaletteFloats{};

    NativeVertexDeformationParams prevDeformParams{};
    NativeVertexDeformationParams currDeformParams{};

    NativeImpostorMotionTransform prevImpostorTransform{};
    NativeImpostorMotionTransform currImpostorTransform{};

    void initializeIdentitySkinPalettes() noexcept
    {
        for (std::size_t j = 0; j < 110u; ++j)
        {
            const std::size_t base = j * 12u;
            currSkinPaletteFloats[base + 0] = 1.0f;
            currSkinPaletteFloats[base + 5] = 1.0f;
            currSkinPaletteFloats[base + 10] = 1.0f;
            prevSkinPaletteFloats[base + 0] = 1.0f;
            prevSkinPaletteFloats[base + 5] = 1.0f;
            prevSkinPaletteFloats[base + 10] = 1.0f;
        }
    }
};

struct NativeTemporalExposureAndGlowState
{
    float targetLogLuminance = 0.0f;
    float adaptedExposure = 1.0f;
    float previousExposure = 1.0f;
    float preExposure = 1.0f;
    float adaptationSpeed = 4.5f;

    float targetGlowEnergy = 0.0f;
    float adaptedGlowEnergy = 0.0f;
    float previousGlowEnergy = 0.0f;
    float glowPersistenceCarryover = 0.0f;
    float glowPersistenceSpeed = 6.0f;
    bool glowHistoryClearedOnLastStep = false;
    bool hasHistory = false;

    void stepMainCamera(
        float newTargetExposure,
        float newTargetGlowEnergy,
        float dtSeconds,
        Reset resetReason) noexcept
    {
        const float safeTargetExp = (std::isfinite(newTargetExposure) && newTargetExposure > 0.01f)
            ? std::clamp(newTargetExposure, 0.05f, 16.0f)
            : 1.0f;
        const float safeTargetGlow = (std::isfinite(newTargetGlowEnergy) && newTargetGlowEnergy >= 0.0f)
            ? std::clamp(newTargetGlowEnergy, 0.0f, 32.0f)
            : 0.0f;
        const float safeDt = (std::isfinite(dtSeconds) && dtSeconds > 0.0f)
            ? std::clamp(dtSeconds, 0.0005f, 0.25f)
            : (1.0f / 60.0f);

        if (!hasHistory || resetReason != Reset::None)
        {
            previousExposure = safeTargetExp;
            adaptedExposure = safeTargetExp;
            preExposure = safeTargetExp;
            previousGlowEnergy = safeTargetGlow;
            adaptedGlowEnergy = safeTargetGlow;
            targetGlowEnergy = safeTargetGlow;
            glowPersistenceCarryover = 0.0f;
            glowHistoryClearedOnLastStep = true;
            targetLogLuminance = std::log2(std::max(safeTargetExp, 1e-4f));
            hasHistory = true;
            return;
        }

        previousExposure = adaptedExposure;
        previousGlowEnergy = adaptedGlowEnergy;
        targetGlowEnergy = safeTargetGlow;
        targetLogLuminance = std::log2(std::max(safeTargetExp, 1e-4f));

        const float alphaExp = 1.0f - std::exp(-safeDt * adaptationSpeed);
        const float alphaGlow = 1.0f - std::exp(-safeDt * glowPersistenceSpeed);
        glowPersistenceCarryover = previousGlowEnergy * (1.0f - alphaGlow);
        glowHistoryClearedOnLastStep = false;
        adaptedExposure = previousExposure + (safeTargetExp - previousExposure) * alphaExp;
        adaptedGlowEnergy = glowPersistenceCarryover + safeTargetGlow * alphaGlow;
        preExposure = std::clamp(adaptedExposure, 0.05f, 16.0f);
    }
};

struct NativeSsrTemporalContract
{
    bool hasHistory = false;
    Id sourceFrame = 0;
    Id currentFrame = 0;
    std::array<float, 16> inverseModelViewDelta = makeIdentityMatrix4();
    SsrParameters ssrParameters{};
};

inline std::array<float, 16> stripViewTranslation(const std::array<float, 16>& view) noexcept
{
    std::array<float, 16> rot = view;
    rot[3]  = 0.0f;
    rot[7]  = 0.0f;
    rot[11] = 0.0f;
    rot[12] = 0.0f;
    rot[13] = 0.0f;
    rot[14] = 0.0f;
    rot[15] = 1.0f;
    return rot;
}

inline void computeSkyDomeFarPlaneMotionRenderPixels(
    const std::array<float, 3>& skyDirectionVector,
    const std::array<float, 16>& prevRotationOnlyUnjitteredViewProj,
    const std::array<float, 16>& currRotationOnlyUnjitteredViewProj,
    Extent renderExtent,
    Reset resetReason,
    float& outMotionX,
    float& outMotionY) noexcept
{
    computeAnalyticalRenderPixelMotionVector(
        skyDirectionVector,
        prevRotationOnlyUnjitteredViewProj,
        skyDirectionVector,
        currRotationOnlyUnjitteredViewProj,
        renderExtent,
        resetReason,
        outMotionX,
        outMotionY);
}

// Retained main-camera temporal history. Strictly rejects mutation from any
// non-MainCamera pass (shadow cascades, water clip reflection, reflection probes,
// impostor captures, planar mirrors, DOF aux).
class NativeMainCameraTemporalHistory
{
    Id mEpochId = 1;
    Id mCurrentFrameNumber = 0;
    Id mPreviousFrameNumber = 0;
    Config mConfig{};
    NativeUpscaleMode mUpscaleMode = NativeUpscaleMode::DlssSuperResolution;
    DlssQuality mDlssQuality = DlssQuality::Quality;
    Reset mCurrentReset = Reset::FirstFrame;
    float mCurrentJitterX = 0.0f;
    float mCurrentJitterY = 0.0f;
    bool mHasMainCameraHistory = false;

    std::array<float, 16> mPrevUnjitteredView = makeIdentityMatrix4();
    std::array<float, 16> mPrevUnjitteredProj = makeIdentityMatrix4();
    std::array<float, 16> mPrevUnjitteredViewProj = makeIdentityMatrix4();
    std::array<float, 16> mPrevRotationOnlyUnjitteredViewProj = makeIdentityMatrix4();

    std::array<float, 16> mCurrUnjitteredView = makeIdentityMatrix4();
    std::array<float, 16> mCurrUnjitteredProj = makeIdentityMatrix4();
    std::array<float, 16> mCurrUnjitteredViewProj = makeIdentityMatrix4();
    std::array<float, 16> mCurrJitteredProj = makeIdentityMatrix4();
    std::array<float, 16> mCurrJitteredViewProj = makeIdentityMatrix4();
    std::array<float, 16> mCurrRotationOnlyUnjitteredViewProj = makeIdentityMatrix4();
    std::array<float, 16> mCurrRotationOnlyJitteredViewProj = makeIdentityMatrix4();

    std::array<float, 3> mPrevCameraOrigin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> mCurrCameraOrigin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> mPrevCameraForward{0.0f, 0.0f, -1.0f};
    std::array<float, 3> mCurrCameraForward{0.0f, 0.0f, -1.0f};

    std::unordered_map<Id, NativeEntityMotionState> mEntities;
    NativeSsrTemporalContract mCurrentSsrContract{};
    NativeTemporalExposureAndGlowState mExposureAndGlow{};

    std::uint64_t mMainCameraFramesRecorded = 0;
    std::uint64_t mAuxCameraPassesIsolated = 0;
    std::uint64_t mResetCount = 0;

    static void multiplyRowMajor4x4(
        const std::array<float, 16>& a,
        const std::array<float, 16>& b,
        std::array<float, 16>& out) noexcept
    {
        for (int r = 0; r < 4; ++r)
        {
            for (int c = 0; c < 4; ++c)
            {
                out[r * 4 + c] =
                    a[r * 4 + 0] * b[0 * 4 + c] +
                    a[r * 4 + 1] * b[1 * 4 + c] +
                    a[r * 4 + 2] * b[2 * 4 + c] +
                    a[r * 4 + 3] * b[3 * 4 + c];
            }
        }
    }

    static bool invertRowMajor4x4(
        const std::array<float, 16>& m,
        std::array<float, 16>& outInv) noexcept
    {
        std::array<float, 16> inv{};
        inv[0] = m[5]  * m[10] * m[15] -
                 m[5]  * m[11] * m[14] -
                 m[9]  * m[6]  * m[15] +
                 m[9]  * m[7]  * m[14] +
                 m[13] * m[6]  * m[11] -
                 m[13] * m[7]  * m[10];

        inv[4] = -m[4]  * m[10] * m[15] +
                  m[4]  * m[11] * m[14] +
                  m[8]  * m[6]  * m[15] -
                  m[8]  * m[7]  * m[14] -
                  m[12] * m[6]  * m[11] +
                  m[12] * m[7]  * m[10];

        inv[8] = m[4]  * m[9] * m[15] -
                 m[4]  * m[11] * m[13] -
                 m[8]  * m[5] * m[15] +
                 m[8]  * m[7] * m[13] +
                 m[12] * m[5] * m[11] -
                 m[12] * m[7] * m[9];

        inv[12] = -m[4]  * m[9] * m[14] +
                   m[4]  * m[10] * m[13] +
                   m[8]  * m[5] * m[14] -
                   m[8]  * m[6] * m[13] -
                   m[12] * m[5] * m[10] +
                   m[12] * m[6] * m[9];

        inv[1] = -m[1]  * m[10] * m[15] +
                  m[1]  * m[11] * m[14] +
                  m[9]  * m[2] * m[15] -
                  m[9]  * m[3] * m[14] -
                  m[13] * m[2] * m[11] +
                  m[13] * m[3] * m[10];

        inv[5] = m[0]  * m[10] * m[15] -
                 m[0]  * m[11] * m[14] -
                 m[8]  * m[2] * m[15] +
                 m[8]  * m[3] * m[14] +
                 m[12] * m[2] * m[11] -
                 m[12] * m[3] * m[10];

        inv[9] = -m[0]  * m[9] * m[15] +
                  m[0]  * m[11] * m[13] +
                  m[8]  * m[1] * m[15] -
                  m[8]  * m[3] * m[13] -
                  m[12] * m[1] * m[11] +
                  m[12] * m[3] * m[9];

        inv[13] = m[0]  * m[9] * m[14] -
                  m[0]  * m[10] * m[13] -
                  m[8]  * m[1] * m[14] +
                  m[8]  * m[2] * m[13] +
                  m[12] * m[1] * m[10] -
                  m[12] * m[2] * m[9];

        inv[2] = m[1]  * m[6] * m[15] -
                 m[1]  * m[7] * m[14] -
                 m[5]  * m[2] * m[15] +
                 m[5]  * m[3] * m[14] +
                 m[13] * m[2] * m[7] -
                 m[13] * m[3] * m[6];

        inv[6] = -m[0]  * m[6] * m[15] +
                  m[0]  * m[7] * m[14] +
                  m[4]  * m[2] * m[15] -
                  m[4]  * m[3] * m[14] -
                  m[12] * m[2] * m[7] +
                  m[12] * m[3] * m[6];

        inv[10] = m[0]  * m[5] * m[15] -
                  m[0]  * m[7] * m[13] -
                  m[4]  * m[1] * m[15] +
                  m[4]  * m[3] * m[13] +
                  m[12] * m[1] * m[7] -
                  m[12] * m[3] * m[5];

        inv[14] = -m[0]  * m[5] * m[14] +
                   m[0]  * m[6] * m[13] +
                   m[4]  * m[1] * m[14] -
                   m[4]  * m[2] * m[13] -
                   m[12] * m[1] * m[6] +
                   m[12] * m[2] * m[5];

        inv[3] = -m[1] * m[6] * m[11] +
                  m[1] * m[7] * m[10] +
                  m[5] * m[2] * m[11] -
                  m[5] * m[3] * m[10] -
                  m[9] * m[2] * m[7] +
                  m[9] * m[3] * m[6];

        inv[7] = m[0] * m[6] * m[11] -
                 m[0] * m[7] * m[10] -
                 m[4] * m[2] * m[11] +
                 m[4] * m[3] * m[10] +
                 m[8] * m[2] * m[7] -
                 m[8] * m[3] * m[6];

        inv[11] = -m[0] * m[5] * m[11] +
                   m[0] * m[7] * m[9] +
                   m[4] * m[1] * m[11] -
                   m[4] * m[3] * m[9] -
                   m[8] * m[1] * m[7] +
                   m[8] * m[3] * m[5];

        inv[15] = m[0] * m[5] * m[10] -
                  m[0] * m[6] * m[9] -
                  m[4] * m[1] * m[10] +
                  m[4] * m[2] * m[9] +
                  m[8] * m[1] * m[6] -
                  m[8] * m[2] * m[5];

        const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
        if (!std::isfinite(det) || std::fabs(det) < 1e-12f)
        {
            outInv = makeIdentityMatrix4();
            return false;
        }

        const float invDet = 1.0f / det;
        for (int i = 0; i < 16; ++i)
            outInv[i] = inv[i] * invDet;
        return true;
    }

public:
    float cameraCutTranslationThreshold = 6.0f;
    float cameraCutCosineThreshold = 0.65f;

    Reset detectResetReason(
        Config newConfig,
        NativeUpscaleMode newMode,
        DlssQuality newQuality,
        const std::array<float, 3>& cameraOrigin,
        const std::array<float, 3>& cameraForward,
        Reset explicitReset) const noexcept
    {
        if (!mHasMainCameraHistory) return Reset::FirstFrame;
        if (explicitReset != Reset::None) return explicitReset;
        if (newConfig.render.width != mConfig.render.width ||
            newConfig.render.height != mConfig.render.height ||
            newConfig.output.width != mConfig.output.width ||
            newConfig.output.height != mConfig.output.height)
        {
            return Reset::Resize;
        }
        if (newMode != mUpscaleMode ||
            (newMode == NativeUpscaleMode::DlssSuperResolution && newQuality != mDlssQuality))
        {
            return Reset::ModeChange;
        }

        const float dx = cameraOrigin[0] - mCurrCameraOrigin[0];
        const float dy = cameraOrigin[1] - mCurrCameraOrigin[1];
        const float dz = cameraOrigin[2] - mCurrCameraOrigin[2];
        const float distSq = dx * dx + dy * dy + dz * dz;
        if (distSq > cameraCutTranslationThreshold * cameraCutTranslationThreshold)
            return Reset::CameraCut;

        const float dotFwd =
            cameraForward[0] * mCurrCameraForward[0] +
            cameraForward[1] * mCurrCameraForward[1] +
            cameraForward[2] * mCurrCameraForward[2];
        if (dotFwd < cameraCutCosineThreshold)
            return Reset::CameraCut;

        return Reset::None;
    }

    // Steps temporal state ONLY if cameraProfile == MainCamera.
    // Returns false (no-op on history) if cameraProfile is an auxiliary pass.
    bool beginCameraPass(
        NativeCameraSourceProfile cameraProfile,
        Id frameNumber,
        Config config,
        NativeUpscaleMode upscaleMode,
        DlssQuality dlssQuality,
        const std::array<float, 16>& unjitteredView,
        const std::array<float, 16>& unjitteredProj,
        const std::array<float, 3>& cameraOrigin,
        const std::array<float, 3>& cameraForward,
        float targetExposure,
        float targetGlowEnergy,
        float dtSeconds,
        Reset explicitReset,
        NativeTemporalCanonicalContract& outContract) noexcept
    {
        if (!doesCameraProfileOwnTemporalHistory(cameraProfile))
        {
            ++mAuxCameraPassesIsolated;
            outContract = {};
            outContract.config = config;
            outContract.cameraProfile = cameraProfile;
            outContract.upscaleMode = NativeUpscaleMode::NativeSpatialUpscale;
            outContract.dlssQuality = dlssQuality;
            outContract.frame = {frameNumber, 0, Reset::FirstFrame, 0.0f, 0.0f, 1.0f};
            outContract.frameDeltaMilliseconds = std::max(1.0f, dtSeconds * 1000.0f);
            return false;
        }

        const Reset resetReason = detectResetReason(
            config, upscaleMode, dlssQuality, cameraOrigin, cameraForward, explicitReset);

        if (resetReason != Reset::None)
        {
            ++mResetCount;
            if (resetReason == Reset::Resize || resetReason == Reset::ModeChange)
                ++mEpochId;
        }

        mPreviousFrameNumber = (resetReason == Reset::None) ? mCurrentFrameNumber : 0u;
        mCurrentFrameNumber = frameNumber;
        mConfig = config;
        mUpscaleMode = upscaleMode;
        mDlssQuality = dlssQuality;
        mCurrentReset = resetReason;

        std::array<float, 16> currUnjitteredVP{};
        multiplyRowMajor4x4(unjitteredView, unjitteredProj, currUnjitteredVP);

        const std::array<float, 16> currRotView = stripViewTranslation(unjitteredView);
        std::array<float, 16> currRotUnjitteredVP{};
        multiplyRowMajor4x4(currRotView, unjitteredProj, currRotUnjitteredVP);

        if (!mHasMainCameraHistory || resetReason != Reset::None)
        {
            mPrevUnjitteredView = unjitteredView;
            mPrevUnjitteredProj = unjitteredProj;
            mPrevUnjitteredViewProj = currUnjitteredVP;
            mPrevRotationOnlyUnjitteredViewProj = currRotUnjitteredVP;
            mPrevCameraOrigin = cameraOrigin;
            mPrevCameraForward = cameraForward;
        }
        else
        {
            mPrevUnjitteredView = mCurrUnjitteredView;
            mPrevUnjitteredProj = mCurrUnjitteredProj;
            mPrevUnjitteredViewProj = mCurrUnjitteredViewProj;
            mPrevRotationOnlyUnjitteredViewProj = mCurrRotationOnlyUnjitteredViewProj;
            mPrevCameraOrigin = mCurrCameraOrigin;
            mPrevCameraForward = mCurrCameraForward;
        }

        mCurrUnjitteredView = unjitteredView;
        mCurrUnjitteredProj = unjitteredProj;
        mCurrUnjitteredViewProj = currUnjitteredVP;
        mCurrRotationOnlyUnjitteredViewProj = currRotUnjitteredVP;
        mCurrCameraOrigin = cameraOrigin;
        mCurrCameraForward = cameraForward;

        if (doesCameraProfileApplyTemporalJitter(cameraProfile, upscaleMode))
        {
            const std::uint32_t phases = recommendedHaltonPhaseCount(config.render, config.output);
            computeHaltonJitterRenderPixels(frameNumber, phases, mCurrentJitterX, mCurrentJitterY);
            applySubpixelJitterToProjection(
                mCurrUnjitteredProj,
                mCurrentJitterX,
                mCurrentJitterY,
                config.render,
                mCurrJitteredProj);
            multiplyRowMajor4x4(mCurrUnjitteredView, mCurrJitteredProj, mCurrJitteredViewProj);
            multiplyRowMajor4x4(currRotView, mCurrJitteredProj, mCurrRotationOnlyJitteredViewProj);
        }
        else
        {
            mCurrentJitterX = 0.0f;
            mCurrentJitterY = 0.0f;
            mCurrJitteredProj = mCurrUnjitteredProj;
            mCurrJitteredViewProj = mCurrUnjitteredViewProj;
            mCurrRotationOnlyJitteredViewProj = mCurrRotationOnlyUnjitteredViewProj;
        }

        mExposureAndGlow.stepMainCamera(targetExposure, targetGlowEnergy, dtSeconds, resetReason);

        Frame frame{};
        frame.number = frameNumber;
        frame.previous = mPreviousFrameNumber;
        frame.reset = resetReason;
        frame.jitterX = mCurrentJitterX;
        frame.jitterY = mCurrentJitterY;
        frame.preExposure = mExposureAndGlow.preExposure;

        mCurrentSsrContract = {};
        mCurrentSsrContract.currentFrame = frameNumber;
        mCurrentSsrContract.sourceFrame = mPreviousFrameNumber;
        mCurrentSsrContract.hasHistory = (mHasMainCameraHistory && resetReason == Reset::None);

        std::array<float, 16> invCurrView = makeIdentityMatrix4();
        if (invertRowMajor4x4(mCurrUnjitteredView, invCurrView))
        {
            multiplyRowMajor4x4(invCurrView, mPrevUnjitteredView, mCurrentSsrContract.inverseModelViewDelta);
        }
        else
        {
            mCurrentSsrContract.inverseModelViewDelta = makeIdentityMatrix4();
            mCurrentSsrContract.inverseModelViewDelta[12] = mPrevUnjitteredView[12] - mCurrUnjitteredView[12];
            mCurrentSsrContract.inverseModelViewDelta[13] = mPrevUnjitteredView[13] - mCurrUnjitteredView[13];
            mCurrentSsrContract.inverseModelViewDelta[14] = mPrevUnjitteredView[14] - mCurrUnjitteredView[14];
        }

        mCurrentSsrContract.ssrParameters.frame = frameNumber;
        mCurrentSsrContract.ssrParameters.extent = config.render;
        mCurrentSsrContract.ssrParameters.projection = mCurrUnjitteredProj;
        (void)invertRowMajor4x4(mCurrUnjitteredProj, mCurrentSsrContract.ssrParameters.inverseProjection);
        mCurrentSsrContract.ssrParameters.inverseModelViewDelta = mCurrentSsrContract.inverseModelViewDelta;

        mHasMainCameraHistory = true;
        ++mMainCameraFramesRecorded;

        outContract = {};
        outContract.config = config;
        outContract.frame = frame;
        outContract.cameraProfile = cameraProfile;
        outContract.upscaleMode = upscaleMode;
        outContract.dlssQuality = dlssQuality;
        outContract.frameDeltaMilliseconds = std::max(1.0f, dtSeconds * 1000.0f);
        return true;
    }

    // Updates per-entity motion state ONLY when cameraProfile == MainCamera.
    // On Reset != None or first observation of entityId, snaps prev = curr so motion = 0.
    const NativeEntityMotionState* updateEntityMotion(
        NativeCameraSourceProfile cameraProfile,
        Id entityId,
        const std::array<float, 16>& worldMatrix,
        bool isSkinnedRigged = false,
        const float* skinPaletteFloats1320 = nullptr,
        bool hasVertexDeformation = false,
        const NativeVertexDeformationParams& deformParams = {},
        const NativeImpostorMotionTransform& impostorTransform = {},
        NativeVelocityWritePolicy velocityPolicy = NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming)
    {
        if (!doesCameraProfileOwnTemporalHistory(cameraProfile) || entityId == 0)
            return nullptr;

        auto& state = mEntities[entityId];
        const bool snapToCurrent =
            (!state.hasHistory) ||
            (mCurrentReset != Reset::None) ||
            (state.lastUpdatedFrame + 1u < mCurrentFrameNumber);

        state.entityId = entityId;
        state.isSkinnedRigged = isSkinnedRigged;
        state.hasVertexDeformation = hasVertexDeformation;
        state.velocityPolicy = velocityPolicy;

        if (!state.hasHistory)
            state.initializeIdentitySkinPalettes();

        if (snapToCurrent)
        {
            state.prevWorldMatrix = worldMatrix;
            state.currWorldMatrix = worldMatrix;
            if (isSkinnedRigged && skinPaletteFloats1320)
            {
                std::memcpy(state.currSkinPaletteFloats.data(), skinPaletteFloats1320, sizeof(float) * 1320u);
                state.prevSkinPaletteFloats = state.currSkinPaletteFloats;
            }
            state.prevDeformParams = deformParams;
            state.currDeformParams = deformParams;
            state.prevImpostorTransform = impostorTransform;
            state.currImpostorTransform = impostorTransform;
        }
        else
        {
            state.prevWorldMatrix = state.currWorldMatrix;
            state.currWorldMatrix = worldMatrix;
            if (isSkinnedRigged && skinPaletteFloats1320)
            {
                state.prevSkinPaletteFloats = state.currSkinPaletteFloats;
                std::memcpy(state.currSkinPaletteFloats.data(), skinPaletteFloats1320, sizeof(float) * 1320u);
            }
            state.prevDeformParams = state.currDeformParams;
            state.currDeformParams = deformParams;
            state.prevImpostorTransform = state.currImpostorTransform;
            state.currImpostorTransform = impostorTransform;
        }

        state.hasHistory = true;
        state.lastUpdatedFrame = mCurrentFrameNumber;
        return &state;
    }

    const NativeEntityMotionState* findEntity(Id entityId) const noexcept
    {
        auto it = mEntities.find(entityId);
        return it != mEntities.end() ? &it->second : nullptr;
    }

    Id epochId() const noexcept { return mEpochId; }
    Id currentFrameNumber() const noexcept { return mCurrentFrameNumber; }
    Id previousFrameNumber() const noexcept { return mPreviousFrameNumber; }
    Reset currentReset() const noexcept { return mCurrentReset; }
    float currentJitterX() const noexcept { return mCurrentJitterX; }
    float currentJitterY() const noexcept { return mCurrentJitterY; }
    bool hasMainCameraHistory() const noexcept { return mHasMainCameraHistory; }
    std::uint64_t mainCameraFramesRecorded() const noexcept { return mMainCameraFramesRecorded; }
    std::uint64_t auxCameraPassesIsolated() const noexcept { return mAuxCameraPassesIsolated; }
    std::uint64_t resetCount() const noexcept { return mResetCount; }

    const std::array<float, 16>& prevUnjitteredView() const noexcept { return mPrevUnjitteredView; }
    const std::array<float, 16>& prevUnjitteredProj() const noexcept { return mPrevUnjitteredProj; }
    const std::array<float, 16>& prevUnjitteredViewProj() const noexcept { return mPrevUnjitteredViewProj; }
    const std::array<float, 16>& prevRotationOnlyUnjitteredViewProj() const noexcept { return mPrevRotationOnlyUnjitteredViewProj; }
    const std::array<float, 16>& currUnjitteredView() const noexcept { return mCurrUnjitteredView; }
    const std::array<float, 16>& currUnjitteredProj() const noexcept { return mCurrUnjitteredProj; }
    const std::array<float, 16>& currUnjitteredViewProj() const noexcept { return mCurrUnjitteredViewProj; }
    const std::array<float, 16>& currJitteredProj() const noexcept { return mCurrJitteredProj; }
    const std::array<float, 16>& currJitteredViewProj() const noexcept { return mCurrJitteredViewProj; }
    const std::array<float, 16>& currRotationOnlyUnjitteredViewProj() const noexcept { return mCurrRotationOnlyUnjitteredViewProj; }
    const std::array<float, 16>& currRotationOnlyJitteredViewProj() const noexcept { return mCurrRotationOnlyJitteredViewProj; }

    const NativeSsrTemporalContract& currentSsrContract() const noexcept { return mCurrentSsrContract; }
    const NativeTemporalExposureAndGlowState& exposureAndGlow() const noexcept { return mExposureAndGlow; }
};

// ============================================================================
// Native D3D12 Temporal Upscaler (NativeTemporalSceneResolver)
// Jittered temporal accumulation, 3x3 closest-depth velocity dilation,
// motion-vector reprojection, depth/disocclusion rejection, and 3x3 variance
// neighborhood clamping.
// ============================================================================
class NativeTemporalSceneResolver final : public SceneResolver
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;

    Com<ID3D12Device> mDevice;
    NativePipelineCache* mPsoCache = nullptr;
    Config mConfig{};
    Com<ID3D12RootSignature> mRootSig;
    Com<ID3D12PipelineState> mResolvePso;
    Com<ID3D12DescriptorHeap> mDescriptorHeap;
    UINT mDescriptorStride = 0;

    Com<ID3D12Resource> mHistoryColor;
    Com<ID3D12Resource> mPrevDepth;
    bool mHistoryInitialized = false;

    static constexpr const char kTemporalResolveHlsl[] = R"(
cbuffer TemporalParams : register(b0)
{
    uint2 renderSize;
    uint2 outputSize;
    float2 jitterRenderPixels;
    float resetFlag;
    float preExposure;
    float blendAlpha;
    float disocclusionDepthThreshold;
    float clampGamma;
    float pad0;
};

Texture2D<float4> tCurrColor : register(t0);
Texture2D<float>  tCurrDepth : register(t1);
Texture2D<float2> tCurrMotion : register(t2);
Texture2D<float4> tHistoryColor : register(t3);
Texture2D<float>  tPrevDepth : register(t4);

RWTexture2D<float4> uResolvedColor : register(u0);

SamplerState sLinearClamp : register(s0);

float3 rgbToYCoCg(float3 rgb)
{
    float Y  =  0.25 * rgb.r + 0.5 * rgb.g + 0.25 * rgb.b;
    float Co =  0.50 * rgb.r               - 0.50 * rgb.b;
    float Cg = -0.25 * rgb.r + 0.5 * rgb.g - 0.25 * rgb.b;
    return float3(Y, Co, Cg);
}

float3 yCoCgToRgb(float3 ycocg)
{
    float Y  = ycocg.x;
    float Co = ycocg.y;
    float Cg = ycocg.z;
    float r = Y + Co - Cg;
    float g = Y + Cg;
    float b = Y - Co - Cg;
    return max(float3(r, g, b), float3(0.0, 0.0, 0.0));
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= outputSize.x || dtid.y >= outputSize.y)
        return;

    float2 outUv = (float2(dtid.xy) + 0.5) / float2(outputSize);
    float2 renderSizeF = float2(renderSize);

    // Subpixel unjittered coordinate in render space:
    // Because rasterization shifted vertices by (+jitterX, +jitterY) render pixels,
    // the sample corresponding to unjittered output UV lies at outUv * renderSize + jitter.
    float2 unjitteredRenderUv = (outUv * renderSizeF + jitterRenderPixels) / renderSizeF;
    unjitteredRenderUv = clamp(unjitteredRenderUv, 0.5 / renderSizeF, (renderSizeF - 0.5) / renderSizeF);

    float4 currSample = tCurrColor.SampleLevel(sLinearClamp, unjitteredRenderUv, 0);
    float3 currYCoCg = rgbToYCoCg(currSample.rgb);

    int2 centerRenderPx = clamp(int2(outUv * renderSizeF), int2(0, 0), int2(renderSize) - int2(1, 1));

    // 3x3 Closest-depth velocity dilation + 3x3 YCoCg neighborhood moments
    float closestDepth = 1.0;
    int2 closestDepthPx = centerRenderPx;
    float3 m1 = float3(0.0, 0.0, 0.0);
    float3 m2 = float3(0.0, 0.0, 0.0);
    float3 nMin = currYCoCg;
    float3 nMax = currYCoCg;

    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            int2 p = clamp(centerRenderPx + int2(dx, dy), int2(0, 0), int2(renderSize) - int2(1, 1));
            float d = tCurrDepth.Load(int3(p, 0));
            if (d < closestDepth)
            {
                closestDepth = d;
                closestDepthPx = p;
            }
            float3 c = rgbToYCoCg(tCurrColor.Load(int3(p, 0)).rgb);
            m1 += c;
            m2 += c * c;
            nMin = min(nMin, c);
            nMax = max(nMax, c);
        }
    }

    float3 mean = m1 / 9.0;
    float3 stddev = sqrt(max(m2 / 9.0 - mean * mean, float3(0.0, 0.0, 0.0)));

    // Dilated motion vector (previousRenderPixel - currentRenderPixel)
    float2 mvRenderPixels = tCurrMotion.Load(int3(closestDepthPx, 0));
    float2 historyUv = outUv + (mvRenderPixels / renderSizeF);

    bool validHistory = (resetFlag < 0.5) &&
                        all(historyUv >= float2(0.0, 0.0)) &&
                        all(historyUv <= float2(1.0, 1.0));

    if (!validHistory)
    {
        uResolvedColor[dtid.xy] = currSample;
        return;
    }

    float prevDepthSample = tPrevDepth.SampleLevel(sLinearClamp, historyUv, 0);
    float depthDelta = abs(prevDepthSample - closestDepth);
    float mvLenPixels = length(mvRenderPixels);

    // Disocclusion detection: if depth jumped significantly (e.g., foreground object moved
    // off background), tighten neighborhood box and reduce history weight to prevent ghost trails.
    float disocclusionFactor = saturate(depthDelta / max(disocclusionDepthThreshold, 1e-4));
    float effectiveGamma = lerp(clampGamma, 0.55, disocclusionFactor);

    float3 boxMin = max(nMin, mean - effectiveGamma * stddev);
    float3 boxMax = min(nMax, mean + effectiveGamma * stddev);

    float4 rawHistory = tHistoryColor.SampleLevel(sLinearClamp, historyUv, 0);
    float3 histYCoCg = rgbToYCoCg(rawHistory.rgb);
    float3 clampedHistYCoCg = clamp(histYCoCg, boxMin, boxMax);
    float3 clampedHistRgb = yCoCgToRgb(clampedHistYCoCg);

    float historyWeight = blendAlpha * (1.0 - 0.85 * disocclusionFactor);
    if (mvLenPixels > 0.05 && disocclusionFactor > 0.5)
        historyWeight *= 0.25;

    float3 resolvedRgb = lerp(currSample.rgb, clampedHistRgb, saturate(historyWeight));
    uResolvedColor[dtid.xy] = float4(resolvedRgb, currSample.a);
}
)";

    static void transitionResource(
        ID3D12GraphicsCommandList* list,
        ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,
        D3D12_RESOURCE_STATES after) noexcept
    {
        if (before == after) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = resource;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = before;
        b.Transition.StateAfter = after;
        list->ResourceBarrier(1, &b);
    }

public:
    void setPipelineCache(NativePipelineCache* psoCache) noexcept { mPsoCache = psoCache; }

    HRESULT create(ID3D12Device* device, Config config)
    {
        if (!device || !config.valid()) return E_INVALIDARG;
        mDevice = device;
        mConfig = config;
        mHistoryInitialized = false;

        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 5;
        srvRange.BaseShaderRegister = 0;

        D3D12_DESCRIPTOR_RANGE uavRange{};
        uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
        uavRange.NumDescriptors = 1;
        uavRange.BaseShaderRegister = 0;

        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.ShaderRegister = 0;
        params[0].Constants.Num32BitValues = 12;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable = {1, &srvRange};
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable = {1, &uavRange};

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.NumParameters = 3;
        rsDesc.pParameters = params;
        rsDesc.NumStaticSamplers = 1;
        rsDesc.pStaticSamplers = &sampler;

        Com<ID3DBlob> sigBlob, errBlob, csBlob;
        HRESULT hr = ::D3D12SerializeRootSignature(
            &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) return hr;
        if (mPsoCache)
        {
            hr = mPsoCache->getOrCreateRootSignature(
                device, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mRootSig);
        }
        else
        {
            hr = device->CreateRootSignature(
                0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&mRootSig));
        }
        if (FAILED(hr)) return hr;

        hr = compileCachedD3DShader(
            kTemporalResolveHlsl, sizeof(kTemporalResolveHlsl) - 1,
            "M5TemporalResolveCS", nullptr, nullptr, "CSMain", "cs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &csBlob, &errBlob);
        if (FAILED(hr)) return hr;

        D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = mRootSig.Get();
        psoDesc.CS = {csBlob->GetBufferPointer(), csBlob->GetBufferSize()};
        if (mPsoCache)
            hr = mPsoCache->getOrCreateComputePso(device, psoDesc, &mResolvePso);
        else
            hr = device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&mResolvePso));
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.NumDescriptors = 18; // 3 slots * 6 descriptors
        heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&mDescriptorHeap));
        if (FAILED(hr)) return hr;
        mDescriptorStride = device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC histDesc{};
        histDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        histDesc.Width = config.output.width;
        histDesc.Height = config.output.height;
        histDesc.DepthOrArraySize = 1;
        histDesc.MipLevels = 1;
        histDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        histDesc.SampleDesc.Count = 1;
        hr = device->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &histDesc,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr,
            IID_PPV_ARGS(&mHistoryColor));
        if (FAILED(hr)) return hr;

        D3D12_RESOURCE_DESC prevDepthDesc = histDesc;
        prevDepthDesc.Width = config.render.width;
        prevDepthDesc.Height = config.render.height;
        prevDepthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
        hr = device->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &prevDepthDesc,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr,
            IID_PPV_ARGS(&mPrevDepth));
        return hr;
    }

    HRESULT record(
        ID3D12GraphicsCommandList* list,
        Targets& targets,
        Config config,
        Frame frame,
        Id reservation) override
    {
        if (!mDevice || !list || !frame.valid() || !reservation ||
            reservation == invalidCompletion ||
            config.render.width != mConfig.render.width ||
            config.render.height != mConfig.render.height ||
            config.output.width != mConfig.output.width ||
            config.output.height != mConfig.output.height ||
            !targets.color || !targets.depth || !targets.motion || !targets.resolved)
        {
            return E_INVALIDARG;
        }

        const UINT slotOffset = static_cast<UINT>((reservation % 3u) * 6u);
        D3D12_CPU_DESCRIPTOR_HANDLE cpuBase = mDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
        cpuBase.ptr += static_cast<SIZE_T>(slotOffset) * mDescriptorStride;

        auto makeSrv2D = [&](ID3D12Resource* res, DXGI_FORMAT fmt, UINT index)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = fmt;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            D3D12_CPU_DESCRIPTOR_HANDLE h = cpuBase;
            h.ptr += static_cast<SIZE_T>(index) * mDescriptorStride;
            mDevice->CreateShaderResourceView(res, &srv, h);
        };

        makeSrv2D(targets.color.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, 0);
        makeSrv2D(targets.depth.Get(), DXGI_FORMAT_R32_FLOAT, 1);
        makeSrv2D(targets.motion.Get(), DXGI_FORMAT_R32G32_FLOAT, 2);
        makeSrv2D(mHistoryColor.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, 3);
        makeSrv2D(mPrevDepth.Get(), DXGI_FORMAT_R32_FLOAT, 4);

        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        D3D12_CPU_DESCRIPTOR_HANDLE uavCpu = cpuBase;
        uavCpu.ptr += static_cast<SIZE_T>(5u) * mDescriptorStride;
        mDevice->CreateUnorderedAccessView(targets.resolved.Get(), nullptr, &uav, uavCpu);

        const bool resetNow = (!mHistoryInitialized) || (frame.reset != Reset::None);
        struct Constants
        {
            std::uint32_t renderW;
            std::uint32_t renderH;
            std::uint32_t outputW;
            std::uint32_t outputH;
            float jitterX;
            float jitterY;
            float resetFlag;
            float preExposure;
            float blendAlpha;
            float disocclusionDepthThreshold;
            float clampGamma;
            float pad0;
        } cb{
            config.render.width,
            config.render.height,
            config.output.width,
            config.output.height,
            frame.jitterX,
            frame.jitterY,
            resetNow ? 1.0f : 0.0f,
            frame.preExposure,
            0.88f,
            0.035f,
            1.15f,
            0.0f};

        ID3D12DescriptorHeap* heaps[] = {mDescriptorHeap.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetComputeRootSignature(mRootSig.Get());
        list->SetPipelineState(mResolvePso.Get());
        list->SetComputeRoot32BitConstants(0, 12, &cb, 0);

        D3D12_GPU_DESCRIPTOR_HANDLE gpuBase = mDescriptorHeap->GetGPUDescriptorHandleForHeapStart();
        gpuBase.ptr += static_cast<UINT64>(slotOffset) * mDescriptorStride;
        D3D12_GPU_DESCRIPTOR_HANDLE gpuUav = gpuBase;
        gpuUav.ptr += static_cast<UINT64>(5u) * mDescriptorStride;

        list->SetComputeRootDescriptorTable(1, gpuBase);
        list->SetComputeRootDescriptorTable(2, gpuUav);
        list->Dispatch(
            (config.output.width + 7u) / 8u,
            (config.output.height + 7u) / 8u,
            1u);

        // Update GPU history textures (resolved -> mHistoryColor, depth -> mPrevDepth)
        transitionResource(
            list, targets.resolved.Get(),
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        transitionResource(
            list, mHistoryColor.Get(),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(mHistoryColor.Get(), targets.resolved.Get());
        transitionResource(
            list, mHistoryColor.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transitionResource(
            list, targets.resolved.Get(),
            D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

        transitionResource(
            list, targets.depth.Get(),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        transitionResource(
            list, mPrevDepth.Get(),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(mPrevDepth.Get(), targets.depth.Get());
        transitionResource(
            list, mPrevDepth.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transitionResource(
            list, targets.depth.Get(),
            D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

        mHistoryInitialized = true;
        return S_OK;
    }
};

// ============================================================================
// Native D3D12 Spatial Upscaler (NativeSpatialSceneResolver)
// Jitter-free 4x4 Catmull-Rom bicubic spatial upscale fallback.
// ============================================================================
class NativeSpatialSceneResolver final : public SceneResolver
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;

    Com<ID3D12Device> mDevice;
    NativePipelineCache* mPsoCache = nullptr;
    Config mConfig{};
    Com<ID3D12RootSignature> mRootSig;
    Com<ID3D12PipelineState> mPso;
    Com<ID3D12DescriptorHeap> mDescriptorHeap;
    UINT mDescriptorStride = 0;

    static constexpr const char kSpatialResolveHlsl[] = R"(
cbuffer SpatialParams : register(b0)
{
    uint2 renderSize;
    uint2 outputSize;
};

Texture2D<float4> tCurrColor : register(t0);
RWTexture2D<float4> uResolvedColor : register(u0);
SamplerState sLinearClamp : register(s0);

float4 catmullRomWeights(float f)
{
    float f2 = f * f;
    float f3 = f2 * f;
    float w0 = -0.5 * f3 + 1.0 * f2 - 0.5 * f;
    float w1 =  1.5 * f3 - 2.5 * f2 + 1.0;
    float w2 = -1.5 * f3 + 2.0 * f2 + 0.5 * f;
    float w3 =  0.5 * f3 - 0.5 * f2;
    return float4(w0, w1, w2, w3);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= outputSize.x || dtid.y >= outputSize.y)
        return;

    float2 uv = (float2(dtid.xy) + 0.5) / float2(outputSize);
    float2 texPos = uv * float2(renderSize) - 0.5;
    float2 basePos = floor(texPos);
    float2 fracPos = texPos - basePos;

    float4 wx = catmullRomWeights(fracPos.x);
    float4 wy = catmullRomWeights(fracPos.y);
    float wxs[4] = { wx.x, wx.y, wx.z, wx.w };
    float wys[4] = { wy.x, wy.y, wy.z, wy.w };

    int2 maxCoord = int2((int)renderSize.x - 1, (int)renderSize.y - 1);
    float4 accum = float4(0.0, 0.0, 0.0, 0.0);
    [unroll]
    for (int j = 0; j < 4; ++j)
    {
        int sy = clamp((int)basePos.y + j - 1, 0, maxCoord.y);
        [unroll]
        for (int i = 0; i < 4; ++i)
        {
            int sx = clamp((int)basePos.x + i - 1, 0, maxCoord.x);
            float4 s = tCurrColor.Load(int3(sx, sy, 0));
            accum += s * (wxs[i] * wys[j]);
        }
    }
    uResolvedColor[dtid.xy] = float4(max(accum.rgb, float3(0.0, 0.0, 0.0)), clamp(accum.a, 0.0, 1.0));
}
)";

public:
    void setPipelineCache(NativePipelineCache* psoCache) noexcept { mPsoCache = psoCache; }

    HRESULT create(ID3D12Device* device, Config config)
    {
        if (!device || !config.valid()) return E_INVALIDARG;
        mDevice = device;
        mConfig = config;

        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 1;
        D3D12_DESCRIPTOR_RANGE uavRange{};
        uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
        uavRange.NumDescriptors = 1;

        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.Num32BitValues = 4;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable = {1, &srvRange};
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable = {1, &uavRange};

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;

        D3D12_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.NumParameters = 3;
        rsDesc.pParameters = params;
        rsDesc.NumStaticSamplers = 1;
        rsDesc.pStaticSamplers = &sampler;

        Com<ID3DBlob> sigBlob, errBlob, csBlob;
        HRESULT hr = ::D3D12SerializeRootSignature(
            &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) return hr;
        if (mPsoCache)
        {
            hr = mPsoCache->getOrCreateRootSignature(
                device, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mRootSig);
        }
        else
        {
            hr = device->CreateRootSignature(
                0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&mRootSig));
        }
        if (FAILED(hr)) return hr;

        hr = compileCachedD3DShader(
            kSpatialResolveHlsl, sizeof(kSpatialResolveHlsl) - 1,
            "M5SpatialResolveCS", nullptr, nullptr, "CSMain", "cs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &csBlob, &errBlob);
        if (FAILED(hr)) return hr;

        D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = mRootSig.Get();
        psoDesc.CS = {csBlob->GetBufferPointer(), csBlob->GetBufferSize()};
        if (mPsoCache)
            hr = mPsoCache->getOrCreateComputePso(device, psoDesc, &mPso);
        else
            hr = device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&mPso));
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.NumDescriptors = 6;
        heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&mDescriptorHeap));
        if (FAILED(hr)) return hr;
        mDescriptorStride = device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return S_OK;
    }

    HRESULT record(
        ID3D12GraphicsCommandList* list,
        Targets& targets,
        Config config,
        Frame frame,
        Id reservation) override
    {
        if (!mDevice || !list || !frame.valid() || !reservation ||
            reservation == invalidCompletion ||
            config.render.width != mConfig.render.width ||
            config.render.height != mConfig.render.height ||
            config.output.width != mConfig.output.width ||
            config.output.height != mConfig.output.height ||
            !targets.color || !targets.resolved)
        {
            return E_INVALIDARG;
        }

        const UINT slotOffset = static_cast<UINT>((reservation % 3u) * 2u);
        D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv = mDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
        cpuSrv.ptr += static_cast<SIZE_T>(slotOffset) * mDescriptorStride;
        D3D12_CPU_DESCRIPTOR_HANDLE cpuUav = cpuSrv;
        cpuUav.ptr += mDescriptorStride;

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        mDevice->CreateShaderResourceView(targets.color.Get(), &srv, cpuSrv);

        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        mDevice->CreateUnorderedAccessView(targets.resolved.Get(), nullptr, &uav, cpuUav);

        const std::uint32_t cb[4] = {
            config.render.width,
            config.render.height,
            config.output.width,
            config.output.height};

        ID3D12DescriptorHeap* heaps[] = {mDescriptorHeap.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetComputeRootSignature(mRootSig.Get());
        list->SetPipelineState(mPso.Get());
        list->SetComputeRoot32BitConstants(0, 4, cb, 0);

        D3D12_GPU_DESCRIPTOR_HANDLE gpuSrv = mDescriptorHeap->GetGPUDescriptorHandleForHeapStart();
        gpuSrv.ptr += static_cast<UINT64>(slotOffset) * mDescriptorStride;
        D3D12_GPU_DESCRIPTOR_HANDLE gpuUav = gpuSrv;
        gpuUav.ptr += mDescriptorStride;

        list->SetComputeRootDescriptorTable(1, gpuSrv);
        list->SetComputeRootDescriptorTable(2, gpuUav);
        list->Dispatch(
            (config.output.width + 7u) / 8u,
            (config.output.height + 7u) / 8u,
            1u);
        return S_OK;
    }
};

// ============================================================================
// Dynamic NGX Shim Loader Helper (loads firedodo_ngx_d3d12_shim.dll at runtime
// so both /MD and /MT translation units can drive public NGX D3D12 DLSS).
// ============================================================================
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
class NativeDynamicNgxDlssRuntime
{
    HMODULE mShimModule = nullptr;
    DlssDispatch mDispatch{};
    NgxOwnership mOwnership;
    NgxLease mLease{};
    std::unique_ptr<Session> mSession;
    bool mOpened = false;

public:
    ~NativeDynamicNgxDlssRuntime()
    {
        (void)shutdown();
    }

    HRESULT initialize(
        ID3D12Device* device,
        ID3D12CommandQueue* queue,
        const wchar_t* preferredShimPath = L"build-vc170-64\\newview\\Release\\firedodo_ngx_d3d12_shim.dll",
        const wchar_t* fallbackShimPath = L"build-vc170-64\\firedodo_ngx_d3d12_shim.dll",
        const wchar_t* ngxDataRelativeDir = L"build-vc170-64",
        const wchar_t* ngxRuntimeRelativeDir = L"third_party\\NVIDIA-DLSS\\v310.9.1")
    {
        if (mOpened) return E_UNEXPECTED;
        if (!device || !queue) return E_INVALIDARG;

        mShimModule = ::LoadLibraryW(preferredShimPath);
        if (!mShimModule && fallbackShimPath)
            mShimModule = ::LoadLibraryW(fallbackShimPath);
        if (!mShimModule)
            return HRESULT_FROM_WIN32(::GetLastError());

        mDispatch = resolveDlssShimDispatch([&](const char* symbol) -> void*
        {
            return reinterpret_cast<void*>(::GetProcAddress(mShimModule, symbol));
        });
        if (!mDispatch.valid())
        {
            ::FreeLibrary(mShimModule);
            mShimModule = nullptr;
            return E_FAIL;
        }

        wchar_t dataAbs[4096]{};
        wchar_t runtimeAbs[4096]{};
        if (::GetFullPathNameW(ngxDataRelativeDir, 4096, dataAbs, nullptr) == 0 ||
            ::GetFullPathNameW(ngxRuntimeRelativeDir, 4096, runtimeAbs, nullptr) == 0)
        {
            ::FreeLibrary(mShimModule);
            mShimModule = nullptr;
            return E_INVALIDARG;
        }

        if (mOwnership.acquire(NgxOwner::NativeD3D12, mLease) != NgxOwnershipResult::Granted)
        {
            ::FreeLibrary(mShimModule);
            mShimModule = nullptr;
            return E_ACCESSDENIED;
        }

        mSession = std::make_unique<Session>(mDispatch);
        HRESULT hr = mSession->open(
            device, queue, mOwnership, mLease,
            "24480451-f00d-421a-ab97-8e6f1f42d2a0",
            "7.2.5",
            dataAbs,
            runtimeAbs);
        if (FAILED(hr))
        {
            mSession.reset();
            (void)mOwnership.release(mLease, true, true);
            mLease = {};
            ::FreeLibrary(mShimModule);
            mShimModule = nullptr;
            return hr;
        }

        mOpened = true;
        return S_OK;
    }

    Session* session() noexcept { return mSession.get(); }
    const Session* session() const noexcept { return mSession.get(); }
    Dlss* dlss() noexcept { return mSession ? &mSession->dlss() : nullptr; }
    const Dlss* dlss() const noexcept { return mSession ? &mSession->dlss() : nullptr; }
    bool isOpened() const noexcept { return mOpened; }

    HRESULT shutdown() noexcept
    {
        if (!mOpened) return S_OK;
        HRESULT hr = S_OK;
        if (mSession)
        {
            hr = mSession->close();
            if (FAILED(hr)) return hr;
            mSession.reset();
        }
        (void)mOwnership.release(mLease, true, true);
        mLease = {};
        if (mShimModule)
        {
            ::FreeLibrary(mShimModule);
            mShimModule = nullptr;
        }
        mOpened = false;
        return S_OK;
    }
};
#endif

struct NativeTemporalMotionVertex
{
    float position[3];
    float normal[3];
    float uv[2];
    float color[4];
    float weights[4]; // .xyz = blend weights / wind flex weight, .w = packed base joint index / 255.0
};

struct NativeTemporalMotionDrawCommand
{
    Id entityId = 1;
    NativeVelocityWritePolicy velocityPolicy = NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming;
    bool isSkinnedRigged = false;
    bool hasVertexDeformation = false;
    bool enableSsrReflection = false;
    bool checkerboardPattern = false;
    float checkerScale = 16.0f;
    std::array<float, 4> baseHdrColor{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 4> secondaryHdrColor{0.2f, 0.2f, 0.2f, 1.0f};

    std::array<float, 16> worldMatrix = makeIdentityMatrix4();
    std::array<float, 1320> skinPaletteFloats{}; // 110 joints * 12 floats (3 float4 rows per joint)
    NativeVertexDeformationParams deformParams{};
    NativeImpostorMotionTransform impostorTransform{};

    // Optional resident NativeAssetCache vertex/index buffer binding
    Id vertexBufferId = 0;
    std::uint64_t vertexBufferRevision = 0;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t instanceCount = 1;

    std::vector<NativeTemporalMotionVertex> vertices;
    std::vector<std::uint16_t> indices;

    NativeTemporalMotionDrawCommand() noexcept
    {
        for (std::size_t j = 0; j < 110u; ++j)
        {
            const std::size_t base = j * 12u;
            skinPaletteFloats[base + 0] = 1.0f;
            skinPaletteFloats[base + 5] = 1.0f;
            skinPaletteFloats[base + 10] = 1.0f;
        }
    }
};

struct NativeGpuExposureGlowReadback
{
    float meanLuminance = 0.0f;
    float logAverageLuminance = 0.0f;
    float targetExposure = 1.0f;
    float adaptedExposure = 1.0f;
    float previousExposure = 1.0f;
    float preExposure = 1.0f;
    float targetGlowEnergy = 0.0f;
    float adaptedGlowEnergy = 0.0f;
    float previousGlowEnergy = 0.0f;
    float glowPersistenceCarryover = 0.0f;
    std::uint32_t frameNumber = 0;
    std::uint32_t resetClearedHistory = 0;
};

struct NativeTemporalMotionFrameReceipt
{
    Id frameNumber = 0;
    Id previousFrameNumber = 0;
    Id reservationId = 0;
    NativeCameraSourceProfile cameraProfile = NativeCameraSourceProfile::MainCamera;
    NativeUpscaleMode upscaleMode = NativeUpscaleMode::DlssSuperResolution;
    DlssQuality dlssQuality = DlssQuality::Quality;
    Reset resetReason = Reset::None;
    float jitterX = 0.0f;
    float jitterY = 0.0f;
    float preExposure = 1.0f;
    float adaptedExposure = 1.0f;
    float adaptedGlowEnergy = 0.0f;
    bool ssrHistoryActive = false;
    bool mainCameraHistoryUpdated = false;
    bool ngxDlssActive = false;
    bool fallbackTemporalActive = false;
    std::uint32_t drawsRecorded = 0;
    std::uint32_t assetCacheBufferDraws = 0;
};

// Full GPU M5 Executor:
// - MRT Scene Pass: SV_Target0 = R16G16B16A16_FLOAT HDR color, SV_Target1 = R32G32_FLOAT motion vectors,
//   DSV = D32_FLOAT over R32_TYPELESS depth.
// - IndependentBlendEnable PSOs for OpaqueOrAlphaMaskDeforming, SkyDomeFarPlane, WaterSurfaceVelocity,
//   and TransparentHoldoutNoOverwrite (RenderTarget[1].RenderTargetWriteMask = 0, DepthWriteMask = ZERO),
//   supporting both NativeTemporalMotionVertex and resident NativeAssetCache GrassVertex buffers.
// - GPU 110-joint skinning palette buffers (prev + curr, up to joint index 109), vertex deformation,
//   and impostor motion in VS.
// - GPU SSR previous-frame (N-1) HDR color + depth reprojection into frame N reflective/water draws.
// - GPU scene luminance & temporal auto-exposure / glow persistence compute pass.
// - Continuous public NGX DLSS (DlssSceneResolver), NativeTemporalSceneResolver (TAA), and
//   NativeSpatialSceneResolver (4x4 Catmull-Rom bicubic).
class NativeTemporalMotionGpuExecutor
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;

    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
    NativeDynamicNgxDlssRuntime mNgxRuntime;
    std::unique_ptr<DlssSceneResolver> mDlssResolver;
#endif
    Submission* mTimeline = nullptr;
    Submission mFallbackTimeline;

    Config mConfig{};
    NativeUpscaleMode mUpscaleMode = NativeUpscaleMode::DlssSuperResolution;
    DlssQuality mDlssQuality = DlssQuality::Quality;
    Id mNextReservation = 1;
    Id mNextFrameNumber = 1;
    bool mInitialized = false;
    bool mForceResetNextMainFrame = true;
    bool mNgxFallbackTriggered = false;
    bool mSimulatedNgxFaultNextFrame = false;
    NativePipelineCache* mPsoCache = nullptr;

    NativeMainCameraTemporalHistory mHistory;
    NativeTemporalSceneResolver mTemporalResolver;
    NativeSpatialSceneResolver mSpatialResolver;

    Com<ID3D12RootSignature> mMrtRootSig;
    Com<ID3D12PipelineState> mPsoOpaqueVelocity;
    Com<ID3D12PipelineState> mPsoSkyVelocity;
    Com<ID3D12PipelineState> mPsoWaterSsrVelocity;
    Com<ID3D12PipelineState> mPsoTransparentHoldout;

    Com<ID3D12PipelineState> mPsoAssetCacheOpaqueVelocity;
    Com<ID3D12PipelineState> mPsoAssetCacheSkyVelocity;
    Com<ID3D12PipelineState> mPsoAssetCacheWaterSsrVelocity;
    Com<ID3D12PipelineState> mPsoAssetCacheTransparentHoldout;

    Com<ID3D12RootSignature> mExposureComputeRootSig;
    Com<ID3D12PipelineState> mExposureComputePso;
    Com<ID3D12DescriptorHeap> mExposureComputeHeap;
    UINT mExposureDescriptorStride = 0;
    Com<ID3D12Resource> mGpuExposureGlowStateBuffer;
    bool mGpuExposureHistoryInitialized = false;

    struct SlotResources
    {
        FrameCommands frameCmds;
        Com<ID3D12DescriptorHeap> rtvHeap;
        Com<ID3D12DescriptorHeap> dsvHeap;
        Com<ID3D12DescriptorHeap> srvHeap;
        Com<ID3D12Resource> uploadBuffer;
        std::vector<Com<ID3D12Resource>> retiredUploadBuffers;
        std::uint8_t* mappedUpload = nullptr;
        std::size_t uploadCapacity = 0;
        Id lastReservation = 0;
    };
    std::array<std::unique_ptr<SlotResources>, 3> mSlots{};

    // Persistent GPU SSR N-1 history textures (MainCamera only)
    Com<ID3D12Resource> mSsrPrevHdrColor;
    Com<ID3D12Resource> mSsrPrevDepth;
    std::shared_ptr<SsrSceneHistory> mLatestSsrSceneHistory;
    std::vector<std::shared_ptr<SsrSceneHistory>> mInFlightSsrHistories;
    bool mHasGpuSsrHistory = false;

    // Staging readback buffer for verification queries
    Com<ID3D12Resource> mReadbackBuffer;
    UINT64 mReadbackCapacity = 0;

    static constexpr const char kM5ExposureGlowComputeHlsl[] = R"(
cbuffer ExposureComputeParams : register(b0)
{
    uint2 renderSize;
    float dtSeconds;
    float adaptationSpeed;
    float glowPersistenceSpeed;
    float resetFlag;
    float cpuTargetExposureOverride;
    float cpuTargetGlowOverride;
    uint  frameNumber;
    uint3 pad0;
};

struct GpuExposureGlowState
{
    float meanLuminance;
    float logAverageLuminance;
    float targetExposure;
    float adaptedExposure;
    float previousExposure;
    float preExposure;
    float targetGlowEnergy;
    float adaptedGlowEnergy;
    float previousGlowEnergy;
    float glowPersistenceCarryover;
    uint  frameNumber;
    uint  resetClearedHistory;
};

Texture2D<float4> tSceneHdrColor : register(t0);
RWStructuredBuffer<GpuExposureGlowState> uState : register(u0);

groupshared float sSumLum[64];
groupshared float sSumLogLum[64];
groupshared float sSumGlow[64];

[numthreads(64, 1, 1)]
void CSMain(uint gtid : SV_GroupIndex)
{
    uint totalPixels = max(renderSize.x * renderSize.y, 1u);
    uint stepSize = max(totalPixels / 1024u, 1u);
    float accumLum = 0.0;
    float accumLogLum = 0.0;
    float accumGlow = 0.0;
    uint count = 0u;

    for (uint idx = gtid * stepSize; idx < totalPixels; idx += 64u * stepSize)
    {
        uint py = min(idx / max(renderSize.x, 1u), renderSize.y - 1u);
        uint px = min(idx % max(renderSize.x, 1u), renderSize.x - 1u);
        float3 hdr = max(tSceneHdrColor.Load(int3((int)px, (int)py, 0)).rgb, float3(0.0, 0.0, 0.0));
        float lum = dot(hdr, float3(0.2126, 0.7152, 0.0722));
        accumLum += lum;
        accumLogLum += log2(max(lum, 1e-4));
        accumGlow += max(lum - 1.0, 0.0);
        count += 1u;
    }

    float invCount = (count > 0u) ? (1.0 / (float)count) : 0.0;
    sSumLum[gtid]    = accumLum * invCount;
    sSumLogLum[gtid] = accumLogLum * invCount;
    sSumGlow[gtid]   = accumGlow * invCount;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint s = 32u; s > 0u; s >>= 1u)
    {
        if (gtid < s)
        {
            sSumLum[gtid]    += sSumLum[gtid + s];
            sSumLogLum[gtid] += sSumLogLum[gtid + s];
            sSumGlow[gtid]   += sSumGlow[gtid + s];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (gtid == 0u)
    {
        float meanLum = sSumLum[0] / 64.0;
        float logAvgLum = exp2(sSumLogLum[0] / 64.0);
        float measuredGlow = sSumGlow[0] / 64.0;
        float measuredTargetExp = clamp(0.18 / max(logAvgLum, 1e-3), 0.05, 16.0);

        float targetExp = (cpuTargetExposureOverride > 0.01)
            ? clamp(cpuTargetExposureOverride, 0.05, 16.0)
            : measuredTargetExp;
        float targetGlow = (cpuTargetGlowOverride >= 0.0)
            ? clamp(cpuTargetGlowOverride, 0.0, 32.0)
            : clamp(measuredGlow, 0.0, 32.0);

        GpuExposureGlowState prev = uState[0];
        GpuExposureGlowState next;
        next.meanLuminance = meanLum;
        next.logAverageLuminance = logAvgLum;
        next.targetExposure = targetExp;
        next.targetGlowEnergy = targetGlow;
        next.frameNumber = frameNumber;

        if (resetFlag > 0.5 || prev.frameNumber == 0u)
        {
            next.previousExposure = targetExp;
            next.adaptedExposure = targetExp;
            next.preExposure = targetExp;
            next.previousGlowEnergy = targetGlow;
            next.adaptedGlowEnergy = targetGlow;
            next.glowPersistenceCarryover = 0.0;
            next.resetClearedHistory = 1u;
        }
        else
        {
            float safeDt = clamp(dtSeconds, 0.0005, 0.25);
            float alphaExp = 1.0 - exp(-safeDt * max(adaptationSpeed, 0.1));
            float alphaGlow = 1.0 - exp(-safeDt * max(glowPersistenceSpeed, 0.1));
            next.previousExposure = prev.adaptedExposure;
            next.previousGlowEnergy = prev.adaptedGlowEnergy;
            next.glowPersistenceCarryover = prev.adaptedGlowEnergy * (1.0 - alphaGlow);
            next.adaptedExposure = prev.adaptedExposure + (targetExp - prev.adaptedExposure) * alphaExp;
            next.adaptedGlowEnergy = next.glowPersistenceCarryover + targetGlow * alphaGlow;
            next.preExposure = clamp(next.adaptedExposure, 0.05, 16.0);
            next.resetClearedHistory = 0u;
        }
        uState[0] = next;
    }
}
)";

    static constexpr const char kM5MrtSceneHlsl[] = R"(
cbuffer DrawConstants : register(b0)
{
    row_major float4x4 currJitteredViewProj;
    row_major float4x4 currUnjitteredViewProj;
    row_major float4x4 prevUnjitteredViewProj;
    row_major float4x4 currWorldMatrix;
    row_major float4x4 prevWorldMatrix;
    row_major float4x4 ssrInverseModelViewDelta;

    float4 baseHdrColor;
    float4 secondaryHdrColor;

    // .x = renderWidth, .y = renderHeight, .z = resetFlag, .w = velocityPolicy (0=Opaque,1=Sky,2=Water,3=Trans)
    float4 renderAndPolicy;

    // .x = isSkinnedRigged, .y = hasVertexDeformation, .z = impostorActive, .w = enableSsr
    float4 featureFlags;

    // .x = currAmp, .y = currFreq, .z = currPhase, .w = prevPhase
    float4 deformParamsA;
    // .xy = currWindDir, .zw = prevWindDir
    float4 deformParamsB;
    // .x = prevAmp, .y = prevFreq, .z = checkerPattern, .w = checkerScale
    float4 deformParamsC;

    float4 currImpostorAnchorAndHalfX;
    float4 currImpostorRightAndHalfY;
    float4 currImpostorUp;
    float4 prevImpostorAnchorAndHalfX;
    float4 prevImpostorRightAndHalfY;
    float4 prevImpostorUp;
};

StructuredBuffer<float4> tPrevSkinPalette : register(t0);
StructuredBuffer<float4> tCurrSkinPalette : register(t1);
Texture2D<float4> tSsrPrevHdrColor : register(t2);
Texture2D<float>  tSsrPrevDepth    : register(t3);

SamplerState sLinearClamp : register(s0);

struct VSIn
{
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float2 uv      : TEXCOORD0;
    float4 color   : COLOR0;
    float4 weights : BLENDWEIGHT0;
};

struct VSInAssetCache
{
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
    float4 color  : COLOR0;
};

struct PSIn
{
    float4 pos                : SV_Position;
    float4 currUnjitteredClip : TEXCOORD0;
    float4 prevUnjitteredClip : TEXCOORD1;
    float2 uv                 : TEXCOORD2;
    float4 color              : COLOR0;
    float3 worldPos           : TEXCOORD3;
};

float3 evaluateLocalPosition(
    float3 basePos,
    float2 uv,
    float4 weights,
    bool useCurr)
{
    float3 p = basePos;
    if (featureFlags.z > 0.5)
    {
        float4 anchor = useCurr ? currImpostorAnchorAndHalfX : prevImpostorAnchorAndHalfX;
        float4 rightA = useCurr ? currImpostorRightAndHalfY  : prevImpostorRightAndHalfY;
        float3 upA    = useCurr ? currImpostorUp.xyz         : prevImpostorUp.xyz;
        float sx = (uv.x * 2.0 - 1.0) * anchor.w;
        float sy = (uv.y * 2.0 - 1.0) * rightA.w;
        p = anchor.xyz + rightA.xyz * sx + upA * sy;
    }

    if (featureFlags.x > 0.5)
    {
        float w0 = max(0.0, weights.x);
        float w1 = max(0.0, weights.y);
        float w2 = max(0.0, weights.z);
        float w3 = max(0.0, 1.0 - (w0 + w1 + w2));
        float wSum = w0 + w1 + w2 + w3;
        float invSum = (wSum > 1e-5) ? (1.0 / wSum) : 1.0;
        float nw[4] = { w0 * invSum, w1 * invSum, w2 * invSum, w3 * invSum };

        int baseJoint = clamp((int)floor(weights.w * 255.0 + 0.5), 0, 109);
        int joints[4] = {
            baseJoint,
            min(baseJoint + 1, 109),
            min(baseJoint + 2, 109),
            min(baseJoint + 3, 109)
        };

        float3 skinned = float3(0.0, 0.0, 0.0);
        [unroll]
        for (int k = 0; k < 4; ++k)
        {
            uint rowBase = (uint)joints[k] * 3u;
            float4 r0 = useCurr ? tCurrSkinPalette[rowBase + 0u] : tPrevSkinPalette[rowBase + 0u];
            float4 r1 = useCurr ? tCurrSkinPalette[rowBase + 1u] : tPrevSkinPalette[rowBase + 1u];
            float4 r2 = useCurr ? tCurrSkinPalette[rowBase + 2u] : tPrevSkinPalette[rowBase + 2u];
            float3 jp = float3(
                dot(p, r0.xyz) + r0.w,
                dot(p, r1.xyz) + r1.w,
                dot(p, r2.xyz) + r2.w);
            skinned += nw[k] * jp;
        }
        p = skinned;
    }

    if (featureFlags.y > 0.5)
    {
        float amp   = useCurr ? deformParamsA.x : deformParamsC.x;
        float freq  = useCurr ? deformParamsA.y : deformParamsC.y;
        float phase = useCurr ? deformParamsA.z : deformParamsA.w;
        float2 wind = useCurr ? deformParamsB.xy : deformParamsB.zw;
        float flexW = saturate(weights.x);
        float wave  = sin(phase * freq + basePos.x * 1.5 + basePos.y * 2.0);
        p.xy += wind * (amp * flexW * wave);
    }

    return p;
}

PSIn VSMain(VSIn input)
{
    PSIn o;
    float3 currLocal = evaluateLocalPosition(input.pos, input.uv, input.weights, true);
    float3 prevLocal = evaluateLocalPosition(input.pos, input.uv, input.weights, false);

    float4 currWorld = mul(float4(currLocal, 1.0), currWorldMatrix);
    float4 prevWorld = mul(float4(prevLocal, 1.0), prevWorldMatrix);

    o.pos = mul(currWorld, currJitteredViewProj);
    if (abs(renderAndPolicy.w - 1.0) < 0.25)
    {
        // SkyDomeFarPlane: clamp z to far plane while keeping w
        o.pos.z = o.pos.w * 0.99999;
    }

    o.currUnjitteredClip = mul(currWorld, currUnjitteredViewProj);
    o.prevUnjitteredClip = mul(prevWorld, prevUnjitteredViewProj);
    o.uv = input.uv;
    o.color = input.color;
    o.worldPos = currWorld.xyz;
    return o;
}

PSIn VSMainAssetCache(VSInAssetCache input)
{
    VSIn fullIn;
    fullIn.pos = input.pos;
    fullIn.normal = input.normal;
    fullIn.uv = input.uv;
    fullIn.color = float4(input.color.rgb, 1.0);
    fullIn.weights = float4(saturate(input.color.a), 0.0, 0.0, 0.0);
    return VSMain(fullIn);
}

struct PSOut
{
    float4 hdrColor : SV_Target0;
    float2 motion   : SV_Target1;
};

PSOut PSMain(PSIn input)
{
    PSOut o;
    float4 surfColor = baseHdrColor * input.color;
    if (deformParamsC.z > 0.5)
    {
        float scale = max(deformParamsC.w, 1.0);
        int cx = (int)floor(input.uv.x * scale);
        int cy = (int)floor(input.uv.y * scale);
        bool alt = (((cx + cy) & 1) != 0);
        surfColor = alt ? secondaryHdrColor : baseHdrColor;
    }

    float currW = max(abs(input.currUnjitteredClip.w), 1e-6);
    float prevW = max(abs(input.prevUnjitteredClip.w), 1e-6);
    float2 currNdc = input.currUnjitteredClip.xy / currW;
    float2 prevNdc = input.prevUnjitteredClip.xy / prevW;

    // SSR reflection from N-1 HDR color & depth on water/glossy surfaces
    if (featureFlags.w > 0.5 && renderAndPolicy.z < 0.5)
    {
        float2 screenUv = float2(currNdc.x * 0.5 + 0.5, -currNdc.y * 0.5 + 0.5);
        // Mirror vertical UV across water plane and apply camera translation + rotation delta
        float2 transOffset = float2(ssrInverseModelViewDelta[3][0], ssrInverseModelViewDelta[3][1]) * 0.05;
        float2 rotOffset   = float2(ssrInverseModelViewDelta[0][2], ssrInverseModelViewDelta[2][1]) * 0.25;
        float2 reflectUv = clamp(float2(screenUv.x, 1.0 - screenUv.y) + transOffset + rotOffset, float2(0.02, 0.02), float2(0.98, 0.98));
        float prevDepth = tSsrPrevDepth.SampleLevel(sLinearClamp, reflectUv, 0);
        if (prevDepth < 0.999)
        {
            float4 ssrSample = tSsrPrevHdrColor.SampleLevel(sLinearClamp, reflectUv, 0);
            surfColor.rgb = lerp(surfColor.rgb, ssrSample.rgb, 0.65);
        }
    }

    o.hdrColor = surfColor;

    if (renderAndPolicy.z > 0.5)
    {
        o.motion = float2(0.0, 0.0);
    }
    else
    {
        o.motion = float2(
            (prevNdc.x - currNdc.x) * 0.5 * renderAndPolicy.x,
            (currNdc.y - prevNdc.y) * 0.5 * renderAndPolicy.y);
    }
    return o;
}
)";

    struct GpuDrawConstants
    {
        float currJitteredViewProj[16];
        float currUnjitteredViewProj[16];
        float prevUnjitteredViewProj[16];
        float currWorldMatrix[16];
        float prevWorldMatrix[16];
        float ssrInverseModelViewDelta[16];
        float baseHdrColor[4];
        float secondaryHdrColor[4];
        float renderAndPolicy[4];
        float featureFlags[4];
        float deformParamsA[4];
        float deformParamsB[4];
        float deformParamsC[4];
        float currImpostorAnchorAndHalfX[4];
        float currImpostorRightAndHalfY[4];
        float currImpostorUp[4];
        float prevImpostorAnchorAndHalfX[4];
        float prevImpostorRightAndHalfY[4];
        float prevImpostorUp[4];
    };

    static void transitionResource(
        ID3D12GraphicsCommandList* list,
        ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,
        D3D12_RESOURCE_STATES after) noexcept
    {
        if (before == after) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = resource;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = before;
        b.Transition.StateAfter = after;
        list->ResourceBarrier(1, &b);
    }

    HRESULT createPipelines()
    {
        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 2; // t2 = ssrPrevHdrColor, t3 = ssrPrevDepth
        srvRange.BaseShaderRegister = 2;

        D3D12_ROOT_PARAMETER params[4]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[1].Descriptor.ShaderRegister = 0; // t0 = prevSkinPalette
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[2].Descriptor.ShaderRegister = 1; // t1 = currSkinPalette
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[3].DescriptorTable = {1, &srvRange};
        params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.NumParameters = 4;
        rsDesc.pParameters = params;
        rsDesc.NumStaticSamplers = 1;
        rsDesc.pStaticSamplers = &sampler;
        rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

        Com<ID3DBlob> sigBlob, errBlob, vsBlob, vsAssetCacheBlob, psBlob;
        HRESULT hr = ::D3D12SerializeRootSignature(
            &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) return hr;
        if (mPsoCache)
        {
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice.Get(), 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mMrtRootSig);
        }
        else
        {
            hr = mDevice->CreateRootSignature(
                0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&mMrtRootSig));
        }
        if (FAILED(hr)) return hr;

        hr = compileCachedD3DShader(
            kM5MrtSceneHlsl, sizeof(kM5MrtSceneHlsl) - 1,
            "M5MrtSceneVS", nullptr, nullptr, "VSMain", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vsBlob, &errBlob);
        if (FAILED(hr)) return hr;

        hr = compileCachedD3DShader(
            kM5MrtSceneHlsl, sizeof(kM5MrtSceneHlsl) - 1,
            "M5MrtSceneAssetCacheVS", nullptr, nullptr, "VSMainAssetCache", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vsAssetCacheBlob, &errBlob);
        if (FAILED(hr)) return hr;

        hr = compileCachedD3DShader(
            kM5MrtSceneHlsl, sizeof(kM5MrtSceneHlsl) - 1,
            "M5MrtScenePS", nullptr, nullptr, "PSMain", "ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &psBlob, &errBlob);
        if (FAILED(hr)) return hr;

        static const D3D12_INPUT_ELEMENT_DESC kInputLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };

        static const D3D12_INPUT_ELEMENT_DESC kAssetCacheInputLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC basePso{};
        basePso.pRootSignature = mMrtRootSig.Get();
        basePso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
        basePso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
        basePso.InputLayout = {kInputLayout, static_cast<UINT>(std::size(kInputLayout))};
        basePso.SampleMask = UINT_MAX;
        basePso.SampleDesc.Count = 1;
        basePso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        basePso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        basePso.RasterizerState.DepthClipEnable = TRUE;
        basePso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        basePso.NumRenderTargets = 2;
        basePso.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        basePso.RTVFormats[1] = DXGI_FORMAT_R32G32_FLOAT;
        basePso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        basePso.BlendState.IndependentBlendEnable = TRUE;
        basePso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        basePso.BlendState.RenderTarget[1].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        basePso.DepthStencilState.DepthEnable = TRUE;
        basePso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        basePso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

        auto createGraphicsPso = [&](const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc, Com<ID3D12PipelineState>& out) -> HRESULT
        {
            if (mPsoCache)
                return mPsoCache->getOrCreateGraphicsPso(mDevice.Get(), desc, &out);
            return mDevice->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&out));
        };

        hr = createGraphicsPso(basePso, mPsoOpaqueVelocity);
        if (FAILED(hr)) return hr;

        hr = createGraphicsPso(basePso, mPsoWaterSsrVelocity);
        if (FAILED(hr)) return hr;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC skyPso = basePso;
        skyPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        skyPso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        hr = createGraphicsPso(skyPso, mPsoSkyVelocity);
        if (FAILED(hr)) return hr;

        // TransparentHoldoutNoOverwrite:
        // Blends HDR color into SV_Target0, masks out SV_Target1 (RenderTargetWriteMask = 0),
        // and disables depth writes (DepthWriteMask = ZERO) while depth testing against opaque scene.
        D3D12_GRAPHICS_PIPELINE_STATE_DESC transPso = basePso;
        transPso.BlendState.IndependentBlendEnable = TRUE;
        transPso.BlendState.RenderTarget[0].BlendEnable = TRUE;
        transPso.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
        transPso.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        transPso.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
        transPso.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
        transPso.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        transPso.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
        transPso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        transPso.BlendState.RenderTarget[1].BlendEnable = FALSE;
        transPso.BlendState.RenderTarget[1].RenderTargetWriteMask = 0; // Velocity holdout!
        transPso.DepthStencilState.DepthEnable = TRUE;
        transPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO; // Depth holdout!
        transPso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        hr = createGraphicsPso(transPso, mPsoTransparentHoldout);
        if (FAILED(hr)) return hr;

        // AssetCache GrassVertex (48-byte stride) PSOs
        D3D12_GRAPHICS_PIPELINE_STATE_DESC acBasePso = basePso;
        acBasePso.VS = {vsAssetCacheBlob->GetBufferPointer(), vsAssetCacheBlob->GetBufferSize()};
        acBasePso.InputLayout = {kAssetCacheInputLayout, static_cast<UINT>(std::size(kAssetCacheInputLayout))};
        hr = createGraphicsPso(acBasePso, mPsoAssetCacheOpaqueVelocity);
        if (FAILED(hr)) return hr;
        hr = createGraphicsPso(acBasePso, mPsoAssetCacheWaterSsrVelocity);
        if (FAILED(hr)) return hr;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC acSkyPso = skyPso;
        acSkyPso.VS = {vsAssetCacheBlob->GetBufferPointer(), vsAssetCacheBlob->GetBufferSize()};
        acSkyPso.InputLayout = {kAssetCacheInputLayout, static_cast<UINT>(std::size(kAssetCacheInputLayout))};
        hr = createGraphicsPso(acSkyPso, mPsoAssetCacheSkyVelocity);
        if (FAILED(hr)) return hr;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC acTransPso = transPso;
        acTransPso.VS = {vsAssetCacheBlob->GetBufferPointer(), vsAssetCacheBlob->GetBufferSize()};
        acTransPso.InputLayout = {kAssetCacheInputLayout, static_cast<UINT>(std::size(kAssetCacheInputLayout))};
        hr = createGraphicsPso(acTransPso, mPsoAssetCacheTransparentHoldout);
        if (FAILED(hr)) return hr;

        // GPU Luminance & Temporal Auto-Exposure / Glow Persistence Compute Pipeline
        D3D12_DESCRIPTOR_RANGE expSrvRange{};
        expSrvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        expSrvRange.NumDescriptors = 1;
        expSrvRange.BaseShaderRegister = 0;

        D3D12_ROOT_PARAMETER expParams[3]{};
        expParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        expParams[0].Constants.ShaderRegister = 0;
        expParams[0].Constants.Num32BitValues = 12;
        expParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        expParams[1].DescriptorTable = {1, &expSrvRange};
        expParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        expParams[2].Descriptor.ShaderRegister = 0;

        D3D12_ROOT_SIGNATURE_DESC expRsDesc{};
        expRsDesc.NumParameters = 3;
        expRsDesc.pParameters = expParams;

        Com<ID3DBlob> expSigBlob, expCsBlob;
        hr = ::D3D12SerializeRootSignature(
            &expRsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &expSigBlob, &errBlob);
        if (FAILED(hr)) return hr;
        if (mPsoCache)
        {
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice.Get(), 0, expSigBlob->GetBufferPointer(), expSigBlob->GetBufferSize(), &mExposureComputeRootSig);
        }
        else
        {
            hr = mDevice->CreateRootSignature(
                0, expSigBlob->GetBufferPointer(), expSigBlob->GetBufferSize(),
                IID_PPV_ARGS(&mExposureComputeRootSig));
        }
        if (FAILED(hr)) return hr;

        hr = compileCachedD3DShader(
            kM5ExposureGlowComputeHlsl, sizeof(kM5ExposureGlowComputeHlsl) - 1,
            "M5ExposureGlowComputeCS", nullptr, nullptr, "CSMain", "cs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &expCsBlob, &errBlob);
        if (FAILED(hr)) return hr;

        D3D12_COMPUTE_PIPELINE_STATE_DESC expPsoDesc{};
        expPsoDesc.pRootSignature = mExposureComputeRootSig.Get();
        expPsoDesc.CS = {expCsBlob->GetBufferPointer(), expCsBlob->GetBufferSize()};
        if (mPsoCache)
        {
            hr = mPsoCache->getOrCreateComputePso(mDevice.Get(), expPsoDesc, &mExposureComputePso);
        }
        else
        {
            hr = mDevice->CreateComputePipelineState(&expPsoDesc, IID_PPV_ARGS(&mExposureComputePso));
        }
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_HEAP_DESC expHeapDesc{};
        expHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        expHeapDesc.NumDescriptors = 3;
        expHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = mDevice->CreateDescriptorHeap(&expHeapDesc, IID_PPV_ARGS(&mExposureComputeHeap));
        if (FAILED(hr)) return hr;
        mExposureDescriptorStride = mDevice->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC stateBufDesc{};
        stateBufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        stateBufDesc.Width = 256u;
        stateBufDesc.Height = 1;
        stateBufDesc.DepthOrArraySize = 1;
        stateBufDesc.MipLevels = 1;
        stateBufDesc.SampleDesc.Count = 1;
        stateBufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        stateBufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        return mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &stateBufDesc,
            D3D12_RESOURCE_STATE_COMMON, nullptr,
            IID_PPV_ARGS(&mGpuExposureGlowStateBuffer));
    }

    HRESULT ensureSlotUploadCapacity(
        SlotResources& slot,
        std::size_t requiredBytes,
        std::size_t bytesToPreserve)
    {
        if (requiredBytes <= slot.uploadCapacity) return S_OK;
        std::size_t newCap = std::max<std::size_t>(slot.uploadCapacity * 2u, 2u * 1024u * 1024u);
        while (newCap < requiredBytes)
            newCap *= 2u;

        D3D12_HEAP_PROPERTIES uploadHeap{};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bufDesc{};
        bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufDesc.Width = newCap;
        bufDesc.Height = 1;
        bufDesc.DepthOrArraySize = 1;
        bufDesc.MipLevels = 1;
        bufDesc.SampleDesc.Count = 1;
        bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        Com<ID3D12Resource> newBuf;
        HRESULT hr = mDevice->CreateCommittedResource(
            &uploadHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&newBuf));
        if (FAILED(hr)) return hr;

        std::uint8_t* newMapped = nullptr;
        D3D12_RANGE readRange{0, 0};
        hr = newBuf->Map(0, &readRange, reinterpret_cast<void**>(&newMapped));
        if (FAILED(hr)) return hr;

        if (slot.mappedUpload && bytesToPreserve > 0)
            std::memcpy(newMapped, slot.mappedUpload, bytesToPreserve);

        if (slot.uploadBuffer)
        {
            if (slot.mappedUpload)
                slot.uploadBuffer->Unmap(0, nullptr);
            slot.retiredUploadBuffers.push_back(std::move(slot.uploadBuffer));
        }

        slot.uploadBuffer = std::move(newBuf);
        slot.mappedUpload = newMapped;
        slot.uploadCapacity = newCap;
        return S_OK;
    }

    HRESULT allocateConfigResources(Config config)
    {
        for (std::size_t i = 0; i < mSlots.size(); ++i)
        {
            if (mSlots[i] && mSlots[i]->mappedUpload && mSlots[i]->uploadBuffer)
            {
                mSlots[i]->uploadBuffer->Unmap(0, nullptr);
                mSlots[i]->mappedUpload = nullptr;
            }
            mSlots[i] = std::make_unique<SlotResources>();
            auto& s = *mSlots[i];

            HRESULT hr = s.frameCmds.create(mDevice.Get(), config, mPsoOpaqueVelocity.Get(), true);
            if (FAILED(hr)) return hr;
            // Close initial open list so first slot acquisition can cleanly Reset it
            hr = s.frameCmds.list->Close();
            if (FAILED(hr)) return hr;

            D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
            rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvDesc.NumDescriptors = 2;
            hr = mDevice->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&s.rtvHeap));
            if (FAILED(hr)) return hr;

            D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
            dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvDesc.NumDescriptors = 1;
            hr = mDevice->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&s.dsvHeap));
            if (FAILED(hr)) return hr;

            D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
            srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            srvDesc.NumDescriptors = 4;
            srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr = mDevice->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&s.srvHeap));
            if (FAILED(hr)) return hr;

            s.uploadCapacity = 2u * 1024u * 1024u; // Initial 2 MB per slot, grows dynamically
            D3D12_HEAP_PROPERTIES uploadHeap{};
            uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC bufDesc{};
            bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bufDesc.Width = s.uploadCapacity;
            bufDesc.Height = 1;
            bufDesc.DepthOrArraySize = 1;
            bufDesc.MipLevels = 1;
            bufDesc.SampleDesc.Count = 1;
            bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr = mDevice->CreateCommittedResource(
                &uploadHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&s.uploadBuffer));
            if (FAILED(hr)) return hr;

            D3D12_RANGE readRange{0, 0};
            hr = s.uploadBuffer->Map(0, &readRange, reinterpret_cast<void**>(&s.mappedUpload));
            if (FAILED(hr)) return hr;
        }

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC ssrColorDesc{};
        ssrColorDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        ssrColorDesc.Width = config.render.width;
        ssrColorDesc.Height = config.render.height;
        ssrColorDesc.DepthOrArraySize = 1;
        ssrColorDesc.MipLevels = 1;
        ssrColorDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        ssrColorDesc.SampleDesc.Count = 1;
        HRESULT hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &ssrColorDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            nullptr, IID_PPV_ARGS(&mSsrPrevHdrColor));
        if (FAILED(hr)) return hr;

        D3D12_RESOURCE_DESC ssrDepthDesc = ssrColorDesc;
        ssrDepthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
        hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &ssrDepthDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            nullptr, IID_PPV_ARGS(&mSsrPrevDepth));
        if (FAILED(hr)) return hr;
        mHasGpuSsrHistory = false;
        mLatestSsrSceneHistory = {};

        hr = mTemporalResolver.create(mDevice.Get(), config);
        if (FAILED(hr)) return hr;
        hr = mSpatialResolver.create(mDevice.Get(), config);
        if (FAILED(hr)) return hr;

        return recreateDlssResolverIfNeeded(config, mUpscaleMode, mDlssQuality);
    }

    HRESULT recreateDlssResolverIfNeeded(
        Config config,
        NativeUpscaleMode mode,
        DlssQuality quality)
    {
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
        if (mDlssResolver && mNgxRuntime.dlss() && mNgxRuntime.dlss()->ownsHistory())
        {
            Id lastUse = mNgxRuntime.dlss()->lastReservation();
            if (lastUse > 0 && mTimeline)
            {
                HRESULT hr = mTimeline->waitRetired(lastUse, 10000);
                if (FAILED(hr)) return hr;
            }
            HRESULT hr = mNgxRuntime.dlss()->releaseRetired();
            if (FAILED(hr)) return hr;
        }
        mDlssResolver.reset();

        if (mode == NativeUpscaleMode::DlssSuperResolution && mNgxRuntime.dlss())
        {
            mDlssResolver = std::make_unique<DlssSceneResolver>();
            HRESULT hr = mDlssResolver->create(
                *mNgxRuntime.dlss(), *mTimeline, config, 16.6667f, quality, false, true);
            if (FAILED(hr)) return hr;
        }
#else
        (void)config;
        (void)mode;
        (void)quality;
#endif
        return S_OK;
    }

public:
    ~NativeTemporalMotionGpuExecutor()
    {
        (void)shutdown();
    }

    bool ngxDlssAvailable() const noexcept
    {
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
        return mNgxRuntime.isOpened();
#else
        return false;
#endif
    }

    bool ngxFallbackTriggered() const noexcept { return mNgxFallbackTriggered; }
    std::shared_ptr<const SsrSceneHistory> latestSsrSceneHistory() const noexcept { return mLatestSsrSceneHistory; }

    void setPipelineCache(NativePipelineCache* psoCache) noexcept
    {
        mPsoCache = psoCache;
        mTemporalResolver.setPipelineCache(psoCache);
        mSpatialResolver.setPipelineCache(psoCache);
    }

    void simulateNgxFaultNextFrame(bool fault) noexcept
    {
        mSimulatedNgxFaultNextFrame = fault;
    }

    bool hasActiveNgxFeatureHandle() const noexcept
    {
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
        const bool dlssOwns = mNgxRuntime.dlss() &&
            (mNgxRuntime.dlss()->hasFeature() || mNgxRuntime.dlss()->ownsHistory());
        return (mDlssResolver != nullptr) || dlssOwns;
#else
        return false;
#endif
    }

    HRESULT initialize(
        ID3D12Device* device,
        ID3D12CommandQueue* queue,
        Config initialConfig,
        NativeUpscaleMode initialMode = NativeUpscaleMode::DlssSuperResolution,
        DlssQuality initialQuality = DlssQuality::Quality,
        bool allowNgxDlss = true)
    {
        if (mInitialized) return E_UNEXPECTED;
        if (!device || !queue || !initialConfig.valid()) return E_INVALIDARG;

        mDevice = device;
        mQueue = queue;
        mConfig = initialConfig;
        mUpscaleMode = initialMode;
        mDlssQuality = initialQuality;
        mNgxFallbackTriggered = false;
        mGpuExposureHistoryInitialized = false;

        bool ngxOpened = false;
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
        if (allowNgxDlss)
        {
            HRESULT ngxHr = mNgxRuntime.initialize(device, queue);
            if (SUCCEEDED(ngxHr) && mNgxRuntime.session())
            {
                ngxHr = mNgxRuntime.session()->beginEpoch(mTimeline);
                if (SUCCEEDED(ngxHr) && mTimeline)
                    ngxOpened = true;
            }
        }
#else
        (void)allowNgxDlss;
#endif
        if (!ngxOpened)
        {
            HRESULT hr = mFallbackTimeline.create(device, queue);
            if (FAILED(hr)) return hr;
            mTimeline = &mFallbackTimeline;
            if (mUpscaleMode == NativeUpscaleMode::DlssSuperResolution)
            {
                mUpscaleMode = NativeUpscaleMode::NativeTemporalUpscale;
                mNgxFallbackTriggered = true;
            }
        }

        HRESULT hr = createPipelines();
        if (FAILED(hr)) return hr;

        hr = allocateConfigResources(initialConfig);
        if (FAILED(hr)) return hr;

        mInitialized = true;
        mForceResetNextMainFrame = true;
        return S_OK;
    }

    HRESULT reconfigureModeOrSize(
        Config newConfig,
        NativeUpscaleMode newMode,
        DlssQuality newQuality = DlssQuality::Quality)
    {
        if (!mInitialized || !newConfig.valid()) return E_INVALIDARG;
        if (newMode == NativeUpscaleMode::DlssSuperResolution &&
            newQuality == DlssQuality::DLAA &&
            (newConfig.render.width != newConfig.output.width ||
             newConfig.render.height != newConfig.output.height))
        {
            return E_INVALIDARG;
        }

        // Wait for all in-flight slots to retire before reconfiguring resources/DLSS feature
        if (mNextReservation > 1 && mTimeline)
        {
            HRESULT hr = mTimeline->waitRetired(mNextReservation - 1, 10000);
            if (FAILED(hr)) return hr;
        }

        const bool sizeChanged =
            (newConfig.render.width != mConfig.render.width) ||
            (newConfig.render.height != mConfig.render.height) ||
            (newConfig.output.width != mConfig.output.width) ||
            (newConfig.output.height != mConfig.output.height);

        NativeUpscaleMode effectiveMode = newMode;
        if (effectiveMode == NativeUpscaleMode::DlssSuperResolution && !ngxDlssAvailable())
        {
            effectiveMode = NativeUpscaleMode::NativeTemporalUpscale;
            mNgxFallbackTriggered = true;
        }

        mConfig = newConfig;
        mUpscaleMode = effectiveMode;
        mDlssQuality = newQuality;
        mForceResetNextMainFrame = true;

        if (sizeChanged)
            return allocateConfigResources(newConfig);

        return recreateDlssResolverIfNeeded(newConfig, effectiveMode, newQuality);
    }

    HRESULT executeCameraFrame(
        NativeCameraSourceProfile cameraProfile,
        const std::array<float, 16>& unjitteredView,
        const std::array<float, 16>& unjitteredProj,
        const std::array<float, 3>& cameraOrigin,
        const std::array<float, 3>& cameraForward,
        const std::vector<NativeTemporalMotionDrawCommand>& draws,
        float targetExposure,
        float targetGlowEnergy,
        float dtSeconds,
        Reset explicitReset,
        NativeTemporalMotionFrameReceipt& outReceipt,
        NativeAssetCache* assetCache = nullptr)
    {
        if (!mInitialized || !mTimeline) return E_UNEXPECTED;

        const Id reservation = mNextReservation++;
        const std::size_t slotIdx = static_cast<std::size_t>((reservation - 1u) % 3u);
        auto& slot = *mSlots[slotIdx];

        if (slot.lastReservation > 0)
        {
            HRESULT hr = mTimeline->waitRetired(slot.lastReservation, 10000);
            if (FAILED(hr)) return hr;
            slot.retiredUploadBuffers.clear();
            hr = slot.frameCmds.recycle(mPsoOpaqueVelocity.Get());
            if (FAILED(hr)) return hr;
        }
        else
        {
            HRESULT hr = slot.frameCmds.allocator->Reset();
            if (FAILED(hr)) return hr;
            hr = slot.frameCmds.list->Reset(slot.frameCmds.allocator.Get(), mPsoOpaqueVelocity.Get());
            if (FAILED(hr)) return hr;
        }

        Reset requestedReset = explicitReset;
        if (doesCameraProfileOwnTemporalHistory(cameraProfile) && mForceResetNextMainFrame)
        {
            if (requestedReset == Reset::None)
                requestedReset = Reset::ModeChange;
            mForceResetNextMainFrame = false;
        }

        const Id frameNumber = doesCameraProfileOwnTemporalHistory(cameraProfile)
            ? mNextFrameNumber++
            : mHistory.currentFrameNumber();

        NativeTemporalCanonicalContract contract{};
        const bool updatedMainHistory = mHistory.beginCameraPass(
            cameraProfile,
            frameNumber,
            mConfig,
            mUpscaleMode,
            mDlssQuality,
            unjitteredView,
            unjitteredProj,
            cameraOrigin,
            cameraForward,
            targetExposure,
            targetGlowEnergy,
            dtSeconds,
            requestedReset,
            contract);

        auto* list = slot.frameCmds.list.Get();

        // Set up RTVs (SV_Target0 = HDR color, SV_Target1 = motion vectors) and DSV (D32_FLOAT)
        const UINT rtvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_CPU_DESCRIPTOR_HANDLE rtv0 = slot.rtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE rtv1 = rtv0;
        rtv1.ptr += rtvStride;
        mDevice->CreateRenderTargetView(slot.frameCmds.targets.color.Get(), nullptr, rtv0);
        mDevice->CreateRenderTargetView(slot.frameCmds.targets.motion.Get(), nullptr, rtv1);

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = slot.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        mDevice->CreateDepthStencilView(slot.frameCmds.targets.depth.Get(), &dsvDesc, dsv);

        // Bind SSR N-1 history SRVs (t2, t3) in slot.srvHeap
        const UINT srvStride = mDevice->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_CPU_DESCRIPTOR_HANDLE ssrCpu0 = slot.srvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE ssrCpu1 = ssrCpu0;
        ssrCpu1.ptr += srvStride;

        D3D12_SHADER_RESOURCE_VIEW_DESC ssrColorSrv{};
        ssrColorSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        ssrColorSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        ssrColorSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        ssrColorSrv.Texture2D.MipLevels = 1;
        mDevice->CreateShaderResourceView(mSsrPrevHdrColor.Get(), &ssrColorSrv, ssrCpu0);

        D3D12_SHADER_RESOURCE_VIEW_DESC ssrDepthSrv = ssrColorSrv;
        ssrDepthSrv.Format = DXGI_FORMAT_R32_FLOAT;
        mDevice->CreateShaderResourceView(mSsrPrevDepth.Get(), &ssrDepthSrv, ssrCpu1);

        D3D12_VIEWPORT vp{
            0.0f, 0.0f,
            static_cast<float>(mConfig.render.width),
            static_cast<float>(mConfig.render.height),
            0.0f, 1.0f};
        D3D12_RECT scissor{
            0, 0,
            static_cast<LONG>(mConfig.render.width),
            static_cast<LONG>(mConfig.render.height)};
        list->RSSetViewports(1, &vp);
        list->RSSetScissorRects(1, &scissor);
        list->OMSetRenderTargets(2, &rtv0, TRUE, &dsv);

        const float clearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        const float clearMotion[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        list->ClearRenderTargetView(rtv0, clearColor, 0, nullptr);
        list->ClearRenderTargetView(rtv1, clearMotion, 0, nullptr);
        list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        ID3D12DescriptorHeap* srvHeaps[] = {slot.srvHeap.Get()};
        list->SetDescriptorHeaps(1, srvHeaps);
        list->SetGraphicsRootSignature(mMrtRootSig.Get());
        list->SetGraphicsRootDescriptorTable(3, slot.srvHeap->GetGPUDescriptorHandleForHeapStart());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        std::size_t uploadCursor = 0;
        auto alignUp = [](std::size_t val, std::size_t alignment) noexcept
        {
            return (val + alignment - 1u) & ~(alignment - 1u);
        };

        std::uint32_t drawsRecorded = 0;
        std::uint32_t assetCacheBufferDraws = 0;
        NativeAssetCache* effectiveCache = assetCache ? assetCache : &processNativeAssetCache();

        for (const auto& draw : draws)
        {
            NativeCachedBufferLease cachedBufferLease{};
            bool usingAssetCacheBuffer = false;
            if (draw.vertexBufferId != 0 && effectiveCache &&
                effectiveCache->hasResidentVertexBuffer(draw.vertexBufferId, draw.vertexBufferRevision))
            {
                const std::uint64_t consumerFence =
                    std::max<std::uint64_t>(effectiveCache->completedFenceValue() + 1ull, reservation);
                if (SUCCEEDED(effectiveCache->acquireResidentVertexBuffer(
                        draw.vertexBufferId,
                        draw.vertexBufferRevision,
                        consumerFence,
                        cachedBufferLease)))
                {
                    usingAssetCacheBuffer = true;
                }
            }
            if (!usingAssetCacheBuffer && draw.vertices.empty())
                continue;

            const NativeEntityMotionState* entityState = mHistory.updateEntityMotion(
                cameraProfile,
                draw.entityId,
                draw.worldMatrix,
                draw.isSkinnedRigged,
                draw.skinPaletteFloats.data(),
                draw.hasVertexDeformation,
                draw.deformParams,
                draw.impostorTransform,
                draw.velocityPolicy);

            if (usingAssetCacheBuffer)
            {
                switch (draw.velocityPolicy)
                {
                case NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming:
                    list->SetPipelineState(mPsoAssetCacheOpaqueVelocity.Get());
                    break;
                case NativeVelocityWritePolicy::SkyDomeFarPlane:
                    list->SetPipelineState(mPsoAssetCacheSkyVelocity.Get());
                    break;
                case NativeVelocityWritePolicy::WaterSurfaceVelocity:
                    list->SetPipelineState(mPsoAssetCacheWaterSsrVelocity.Get());
                    break;
                case NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite:
                    list->SetPipelineState(mPsoAssetCacheTransparentHoldout.Get());
                    break;
                }
            }
            else
            {
                switch (draw.velocityPolicy)
                {
                case NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming:
                    list->SetPipelineState(mPsoOpaqueVelocity.Get());
                    break;
                case NativeVelocityWritePolicy::SkyDomeFarPlane:
                    list->SetPipelineState(mPsoSkyVelocity.Get());
                    break;
                case NativeVelocityWritePolicy::WaterSurfaceVelocity:
                    list->SetPipelineState(mPsoWaterSsrVelocity.Get());
                    break;
                case NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite:
                    list->SetPipelineState(mPsoTransparentHoldout.Get());
                    break;
                }
            }

            const std::size_t preservedBytes = uploadCursor;
            uploadCursor = alignUp(uploadCursor, 256u);
            const std::size_t cbOffset = uploadCursor;
            uploadCursor += alignUp(sizeof(GpuDrawConstants), 256u);

            const std::size_t prevSkinOffset = uploadCursor;
            uploadCursor += alignUp(sizeof(float) * 1320u, 256u);
            const std::size_t currSkinOffset = uploadCursor;
            uploadCursor += alignUp(sizeof(float) * 1320u, 256u);

            const std::size_t vbBytes = usingAssetCacheBuffer
                ? 0u
                : (draw.vertices.size() * sizeof(NativeTemporalMotionVertex));
            const std::size_t vbOffset = uploadCursor;
            uploadCursor += alignUp(vbBytes, 256u);

            const std::size_t ibBytes = usingAssetCacheBuffer
                ? 0u
                : (draw.indices.size() * sizeof(std::uint16_t));
            const std::size_t ibOffset = uploadCursor;
            uploadCursor += alignUp(ibBytes, 256u);

            if (uploadCursor > slot.uploadCapacity)
            {
                HRESULT growHr = ensureSlotUploadCapacity(slot, uploadCursor, preservedBytes);
                if (FAILED(growHr)) return growHr;
            }

            GpuDrawConstants cb{};
            if (doesCameraProfileOwnTemporalHistory(cameraProfile))
            {
                if (draw.velocityPolicy == NativeVelocityWritePolicy::SkyDomeFarPlane)
                {
                    std::memcpy(cb.currJitteredViewProj, mHistory.currRotationOnlyJitteredViewProj().data(), sizeof(float) * 16u);
                    std::memcpy(cb.currUnjitteredViewProj, mHistory.currRotationOnlyUnjitteredViewProj().data(), sizeof(float) * 16u);
                    std::memcpy(cb.prevUnjitteredViewProj, mHistory.prevRotationOnlyUnjitteredViewProj().data(), sizeof(float) * 16u);
                }
                else
                {
                    std::memcpy(cb.currJitteredViewProj, mHistory.currJitteredViewProj().data(), sizeof(float) * 16u);
                    std::memcpy(cb.currUnjitteredViewProj, mHistory.currUnjitteredViewProj().data(), sizeof(float) * 16u);
                    std::memcpy(cb.prevUnjitteredViewProj, mHistory.prevUnjitteredViewProj().data(), sizeof(float) * 16u);
                }
                std::memcpy(cb.ssrInverseModelViewDelta, mHistory.currentSsrContract().inverseModelViewDelta.data(), sizeof(float) * 16u);
            }
            else
            {
                const std::array<float, 16> viewForDraw =
                    (draw.velocityPolicy == NativeVelocityWritePolicy::SkyDomeFarPlane)
                        ? stripViewTranslation(unjitteredView)
                        : unjitteredView;
                std::array<float, 16> auxVP{};
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c)
                        auxVP[r * 4 + c] =
                            viewForDraw[r * 4 + 0] * unjitteredProj[0 * 4 + c] +
                            viewForDraw[r * 4 + 1] * unjitteredProj[1 * 4 + c] +
                            viewForDraw[r * 4 + 2] * unjitteredProj[2 * 4 + c] +
                            viewForDraw[r * 4 + 3] * unjitteredProj[3 * 4 + c];
                std::memcpy(cb.currJitteredViewProj, auxVP.data(), sizeof(float) * 16u);
                std::memcpy(cb.currUnjitteredViewProj, auxVP.data(), sizeof(float) * 16u);
                std::memcpy(cb.prevUnjitteredViewProj, auxVP.data(), sizeof(float) * 16u);
                auto idMat = makeIdentityMatrix4();
                std::memcpy(cb.ssrInverseModelViewDelta, idMat.data(), sizeof(float) * 16u);
            }

            if (entityState)
            {
                const std::array<float, 16> currW =
                    (draw.velocityPolicy == NativeVelocityWritePolicy::SkyDomeFarPlane)
                        ? stripViewTranslation(entityState->currWorldMatrix)
                        : entityState->currWorldMatrix;
                const std::array<float, 16> prevW =
                    (draw.velocityPolicy == NativeVelocityWritePolicy::SkyDomeFarPlane)
                        ? stripViewTranslation(entityState->prevWorldMatrix)
                        : entityState->prevWorldMatrix;
                std::memcpy(cb.currWorldMatrix, currW.data(), sizeof(float) * 16u);
                std::memcpy(cb.prevWorldMatrix, prevW.data(), sizeof(float) * 16u);
                std::memcpy(slot.mappedUpload + prevSkinOffset, entityState->prevSkinPaletteFloats.data(), sizeof(float) * 1320u);
                std::memcpy(slot.mappedUpload + currSkinOffset, entityState->currSkinPaletteFloats.data(), sizeof(float) * 1320u);

                cb.deformParamsA[0] = entityState->currDeformParams.amplitude;
                cb.deformParamsA[1] = entityState->currDeformParams.frequency;
                cb.deformParamsA[2] = entityState->currDeformParams.phaseTime;
                cb.deformParamsA[3] = entityState->prevDeformParams.phaseTime;
                cb.deformParamsB[0] = entityState->currDeformParams.windDirection[0];
                cb.deformParamsB[1] = entityState->currDeformParams.windDirection[1];
                cb.deformParamsB[2] = entityState->prevDeformParams.windDirection[0];
                cb.deformParamsB[3] = entityState->prevDeformParams.windDirection[1];
                cb.deformParamsC[0] = entityState->prevDeformParams.amplitude;
                cb.deformParamsC[1] = entityState->prevDeformParams.frequency;

                cb.currImpostorAnchorAndHalfX[0] = entityState->currImpostorTransform.anchorPosition[0];
                cb.currImpostorAnchorAndHalfX[1] = entityState->currImpostorTransform.anchorPosition[1];
                cb.currImpostorAnchorAndHalfX[2] = entityState->currImpostorTransform.anchorPosition[2];
                cb.currImpostorAnchorAndHalfX[3] = entityState->currImpostorTransform.halfExtents[0];
                cb.currImpostorRightAndHalfY[0] = entityState->currImpostorTransform.rightAxis[0];
                cb.currImpostorRightAndHalfY[1] = entityState->currImpostorTransform.rightAxis[1];
                cb.currImpostorRightAndHalfY[2] = entityState->currImpostorTransform.rightAxis[2];
                cb.currImpostorRightAndHalfY[3] = entityState->currImpostorTransform.halfExtents[1];
                cb.currImpostorUp[0] = entityState->currImpostorTransform.upAxis[0];
                cb.currImpostorUp[1] = entityState->currImpostorTransform.upAxis[1];
                cb.currImpostorUp[2] = entityState->currImpostorTransform.upAxis[2];

                cb.prevImpostorAnchorAndHalfX[0] = entityState->prevImpostorTransform.anchorPosition[0];
                cb.prevImpostorAnchorAndHalfX[1] = entityState->prevImpostorTransform.anchorPosition[1];
                cb.prevImpostorAnchorAndHalfX[2] = entityState->prevImpostorTransform.anchorPosition[2];
                cb.prevImpostorAnchorAndHalfX[3] = entityState->prevImpostorTransform.halfExtents[0];
                cb.prevImpostorRightAndHalfY[0] = entityState->prevImpostorTransform.rightAxis[0];
                cb.prevImpostorRightAndHalfY[1] = entityState->prevImpostorTransform.rightAxis[1];
                cb.prevImpostorRightAndHalfY[2] = entityState->prevImpostorTransform.rightAxis[2];
                cb.prevImpostorRightAndHalfY[3] = entityState->prevImpostorTransform.halfExtents[1];
                cb.prevImpostorUp[0] = entityState->prevImpostorTransform.upAxis[0];
                cb.prevImpostorUp[1] = entityState->prevImpostorTransform.upAxis[1];
                cb.prevImpostorUp[2] = entityState->prevImpostorTransform.upAxis[2];
            }
            else
            {
                const std::array<float, 16> w =
                    (draw.velocityPolicy == NativeVelocityWritePolicy::SkyDomeFarPlane)
                        ? stripViewTranslation(draw.worldMatrix)
                        : draw.worldMatrix;
                std::memcpy(cb.currWorldMatrix, w.data(), sizeof(float) * 16u);
                std::memcpy(cb.prevWorldMatrix, w.data(), sizeof(float) * 16u);
                std::memcpy(slot.mappedUpload + prevSkinOffset, draw.skinPaletteFloats.data(), sizeof(float) * 1320u);
                std::memcpy(slot.mappedUpload + currSkinOffset, draw.skinPaletteFloats.data(), sizeof(float) * 1320u);
            }

            const float expScale = doesCameraProfileOwnTemporalHistory(cameraProfile)
                ? mHistory.exposureAndGlow().adaptedExposure
                : 1.0f;
            for (int c = 0; c < 3; ++c)
            {
                cb.baseHdrColor[c] = draw.baseHdrColor[c] * expScale;
                cb.secondaryHdrColor[c] = draw.secondaryHdrColor[c] * expScale;
            }
            cb.baseHdrColor[3] = draw.baseHdrColor[3];
            cb.secondaryHdrColor[3] = draw.secondaryHdrColor[3];

            cb.renderAndPolicy[0] = static_cast<float>(mConfig.render.width);
            cb.renderAndPolicy[1] = static_cast<float>(mConfig.render.height);
            cb.renderAndPolicy[2] = (contract.frame.reset != Reset::None) ? 1.0f : 0.0f;
            cb.renderAndPolicy[3] = static_cast<float>(static_cast<std::uint8_t>(draw.velocityPolicy));

            const bool ssrActiveNow =
                draw.enableSsrReflection &&
                doesCameraProfileOwnTemporalHistory(cameraProfile) &&
                mHasGpuSsrHistory &&
                mHistory.currentSsrContract().hasHistory;

            cb.featureFlags[0] = draw.isSkinnedRigged ? 1.0f : 0.0f;
            cb.featureFlags[1] = draw.hasVertexDeformation ? 1.0f : 0.0f;
            cb.featureFlags[2] = draw.impostorTransform.active ? 1.0f : 0.0f;
            cb.featureFlags[3] = ssrActiveNow ? 1.0f : 0.0f;

            cb.deformParamsC[2] = draw.checkerboardPattern ? 1.0f : 0.0f;
            cb.deformParamsC[3] = draw.checkerScale;

            std::memcpy(slot.mappedUpload + cbOffset, &cb, sizeof(cb));
            if (!usingAssetCacheBuffer)
            {
                std::memcpy(slot.mappedUpload + vbOffset, draw.vertices.data(), vbBytes);
                if (!draw.indices.empty())
                    std::memcpy(slot.mappedUpload + ibOffset, draw.indices.data(), ibBytes);
            }

            const D3D12_GPU_VIRTUAL_ADDRESS gpuUploadBase = slot.uploadBuffer->GetGPUVirtualAddress();
            list->SetGraphicsRootConstantBufferView(0, gpuUploadBase + cbOffset);
            list->SetGraphicsRootShaderResourceView(1, gpuUploadBase + prevSkinOffset);
            list->SetGraphicsRootShaderResourceView(2, gpuUploadBase + currSkinOffset);

            if (usingAssetCacheBuffer)
            {
                list->IASetVertexBuffers(0, 1, &cachedBufferLease.vertexView);
                list->IASetIndexBuffer(&cachedBufferLease.indexView);
                const std::uint32_t maxIdx = cachedBufferLease.indexCount > draw.firstIndex
                    ? (cachedBufferLease.indexCount - draw.firstIndex)
                    : 0u;
                const std::uint32_t countToDraw = (draw.indexCount > 0 && draw.indexCount <= maxIdx)
                    ? draw.indexCount
                    : maxIdx;
                if (countToDraw > 0)
                {
                    list->DrawIndexedInstanced(
                        countToDraw,
                        std::max(1u, draw.instanceCount),
                        draw.firstIndex,
                        0,
                        0);
                    ++drawsRecorded;
                    ++assetCacheBufferDraws;
                }
            }
            else
            {
                D3D12_VERTEX_BUFFER_VIEW vbv{};
                vbv.BufferLocation = gpuUploadBase + vbOffset;
                vbv.SizeInBytes = static_cast<UINT>(vbBytes);
                vbv.StrideInBytes = sizeof(NativeTemporalMotionVertex);
                list->IASetVertexBuffers(0, 1, &vbv);

                if (!draw.indices.empty())
                {
                    D3D12_INDEX_BUFFER_VIEW ibv{};
                    ibv.BufferLocation = gpuUploadBase + ibOffset;
                    ibv.SizeInBytes = static_cast<UINT>(ibBytes);
                    ibv.Format = DXGI_FORMAT_R16_UINT;
                    list->IASetIndexBuffer(&ibv);
                    list->DrawIndexedInstanced(
                        static_cast<UINT>(draw.indices.size()),
                        std::max(1u, draw.instanceCount),
                        0, 0, 0);
                }
                else
                {
                    list->DrawInstanced(
                        static_cast<UINT>(draw.vertices.size()),
                        std::max(1u, draw.instanceCount),
                        0, 0);
                }
                ++drawsRecorded;
            }
        }

        // Transition scene targets from RTV/DSV to SRV for luminance/exposure, SSR history, and upscale resolve
        transitionResource(
            list, slot.frameCmds.targets.color.Get(),
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transitionResource(
            list, slot.frameCmds.targets.motion.Get(),
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transitionResource(
            list, slot.frameCmds.targets.depth.Get(),
            D3D12_RESOURCE_STATE_DEPTH_WRITE,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

        bool ngxEvaluatedThisFrame = false;
        bool fallbackTemporalEvaluatedThisFrame = false;

        // If MainCamera, run GPU scene luminance/exposure/glow compute pass, update GPU SSR N-1
        // history textures, and execute active upscaler
        if (doesCameraProfileOwnTemporalHistory(cameraProfile))
        {
            // 1. Dispatch GPU scene luminance & temporal auto-exposure / glow persistence compute pass
            if (mExposureComputePso && mExposureComputeHeap && mGpuExposureGlowStateBuffer)
            {
                const UINT expSlot = static_cast<UINT>(reservation % 3u);
                D3D12_CPU_DESCRIPTOR_HANDLE expCpu =
                    mExposureComputeHeap->GetCPUDescriptorHandleForHeapStart();
                expCpu.ptr += static_cast<SIZE_T>(expSlot) * mExposureDescriptorStride;

                D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrv{};
                hdrSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                hdrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                hdrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                hdrSrv.Texture2D.MipLevels = 1;
                mDevice->CreateShaderResourceView(slot.frameCmds.targets.color.Get(), &hdrSrv, expCpu);

                const bool resetExpGpu = (!mGpuExposureHistoryInitialized) || (contract.frame.reset != Reset::None);
                struct ExpConstants
                {
                    std::uint32_t renderW;
                    std::uint32_t renderH;
                    float dtSeconds;
                    float adaptationSpeed;
                    float glowPersistenceSpeed;
                    float resetFlag;
                    float cpuTargetExposureOverride;
                    float cpuTargetGlowOverride;
                    std::uint32_t frameNumber;
                    std::uint32_t pad0;
                    std::uint32_t pad1;
                    std::uint32_t pad2;
                } expCb{
                    mConfig.render.width,
                    mConfig.render.height,
                    dtSeconds,
                    mHistory.exposureAndGlow().adaptationSpeed,
                    mHistory.exposureAndGlow().glowPersistenceSpeed,
                    resetExpGpu ? 1.0f : 0.0f,
                    targetExposure,
                    targetGlowEnergy,
                    static_cast<std::uint32_t>(contract.frame.number),
                    0u, 0u, 0u};

                ID3D12DescriptorHeap* expHeaps[] = {mExposureComputeHeap.Get()};
                list->SetDescriptorHeaps(1, expHeaps);
                list->SetComputeRootSignature(mExposureComputeRootSig.Get());
                list->SetPipelineState(mExposureComputePso.Get());
                list->SetComputeRoot32BitConstants(0, 12, &expCb, 0);

                D3D12_GPU_DESCRIPTOR_HANDLE expGpu =
                    mExposureComputeHeap->GetGPUDescriptorHandleForHeapStart();
                expGpu.ptr += static_cast<UINT64>(expSlot) * mExposureDescriptorStride;
                list->SetComputeRootDescriptorTable(1, expGpu);
                list->SetComputeRootUnorderedAccessView(
                    2, mGpuExposureGlowStateBuffer->GetGPUVirtualAddress());
                list->Dispatch(1u, 1u, 1u);

                D3D12_RESOURCE_BARRIER uavBarrier{};
                uavBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uavBarrier.UAV.pResource = mGpuExposureGlowStateBuffer.Get();
                list->ResourceBarrier(1, &uavBarrier);
                mGpuExposureHistoryInitialized = true;
            }

            // 2. Copy current MainCamera HDR color and depth to persistent N-1 SSR history textures
            transitionResource(
                list, slot.frameCmds.targets.color.Get(),
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
            transitionResource(
                list, mSsrPrevHdrColor.Get(),
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(mSsrPrevHdrColor.Get(), slot.frameCmds.targets.color.Get());
            transitionResource(
                list, mSsrPrevHdrColor.Get(),
                D3D12_RESOURCE_STATE_COPY_DEST,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            transitionResource(
                list, slot.frameCmds.targets.color.Get(),
                D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

            transitionResource(
                list, slot.frameCmds.targets.depth.Get(),
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
            transitionResource(
                list, mSsrPrevDepth.Get(),
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(mSsrPrevDepth.Get(), slot.frameCmds.targets.depth.Get());
            transitionResource(
                list, mSsrPrevDepth.Get(),
                D3D12_RESOURCE_STATE_COPY_DEST,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            transitionResource(
                list, slot.frameCmds.targets.depth.Get(),
                D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

            mHasGpuSsrHistory = true;
            if (mInFlightSsrHistories.size() > 6u)
                mInFlightSsrHistories.erase(mInFlightSsrHistories.begin());
            auto ssrHist = std::make_shared<SsrSceneHistory>();
            if (SUCCEEDED(ssrHist->record(
                    mDevice.Get(),
                    list,
                    slot.frameCmds.targets.color.Get(),
                    slot.frameCmds.targets.depth.Get(),
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    contract.frame.number,
                    mConfig.render,
                    contract.frame.preExposure)))
            {
                mInFlightSsrHistories.push_back(ssrHist);
                mLatestSsrSceneHistory = std::move(ssrHist);
            }

            // 3. Execute active scene resolver
            HRESULT resolveHr = S_OK;
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
            if (mUpscaleMode == NativeUpscaleMode::DlssSuperResolution && mDlssResolver)
            {
                if (mSimulatedNgxFaultNextFrame)
                {
                    mSimulatedNgxFaultNextFrame = false;
                    resolveHr = E_FAIL;
                }
                else
                {
                    resolveHr = mDlssResolver->record(
                        list, slot.frameCmds.targets, mConfig, contract.frame, reservation);
                }

                if (SUCCEEDED(resolveHr))
                {
                    ngxEvaluatedThisFrame = true;
                }
                else
                {
                    if (mTimeline && mNgxRuntime.dlss())
                    {
                        const Id ngxWaitRes = std::min(
                            mNgxRuntime.dlss()->lastReservation(),
                            mTimeline->lastRetirementSignal());
                        if (ngxWaitRes > 0)
                            (void)mTimeline->waitRetired(ngxWaitRes, 10000);
                    }
                    if (mNgxRuntime.dlss() && mNgxRuntime.dlss()->ownsHistory())
                        (void)mNgxRuntime.dlss()->releaseRetired();
                    mDlssResolver.reset();
                    mNgxFallbackTriggered = true;
                    mUpscaleMode = NativeUpscaleMode::NativeTemporalUpscale;
                    resolveHr = mTemporalResolver.record(
                        list, slot.frameCmds.targets, mConfig, contract.frame, reservation);
                    fallbackTemporalEvaluatedThisFrame = SUCCEEDED(resolveHr);
                }
            }
            else
#endif
            if (mUpscaleMode == NativeUpscaleMode::NativeTemporalUpscale)
            {
                resolveHr = mTemporalResolver.record(
                    list, slot.frameCmds.targets, mConfig, contract.frame, reservation);
                fallbackTemporalEvaluatedThisFrame = SUCCEEDED(resolveHr);
            }
            else
            {
                resolveHr = mSpatialResolver.record(
                    list, slot.frameCmds.targets, mConfig, contract.frame, reservation);
            }
            if (FAILED(resolveHr)) return resolveHr;
        }
        else
        {
            HRESULT resolveHr = mSpatialResolver.record(
                list, slot.frameCmds.targets, mConfig, contract.frame, reservation);
            if (FAILED(resolveHr)) return resolveHr;
        }

        // Copy resolved output to finalColor and leave all 5 slot targets in COPY_SOURCE
        // as required by FrameCommands::recycle and readbackSlotTextureBytes.
        transitionResource(
            list, slot.frameCmds.targets.resolved.Get(),
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        transitionResource(
            list, slot.frameCmds.targets.finalColor.Get(),
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(
            slot.frameCmds.targets.finalColor.Get(),
            slot.frameCmds.targets.resolved.Get());
        transitionResource(
            list, slot.frameCmds.targets.finalColor.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_COPY_SOURCE);

        transitionResource(
            list, slot.frameCmds.targets.color.Get(),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        transitionResource(
            list, slot.frameCmds.targets.depth.Get(),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        transitionResource(
            list, slot.frameCmds.targets.motion.Get(),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);

        HRESULT hr = list->Close();
        if (FAILED(hr)) return hr;

        hr = slot.frameCmds.submit(*mTimeline, reservation);
        if (FAILED(hr)) return hr;
        hr = mTimeline->finishConsumers(reservation);
        if (FAILED(hr)) return hr;

#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
        if (!mDlssResolver && mNgxRuntime.dlss() && mNgxRuntime.dlss()->ownsHistory() && mTimeline)
        {
            const Id ngxWaitRes = std::min(
                mNgxRuntime.dlss()->lastReservation(),
                mTimeline->lastRetirementSignal());
            if (ngxWaitRes > 0)
                (void)mTimeline->waitRetired(ngxWaitRes, 10000);
            (void)mNgxRuntime.dlss()->releaseRetired();
        }
#endif

        slot.lastReservation = reservation;

        outReceipt = {};
        outReceipt.frameNumber = contract.frame.number;
        outReceipt.previousFrameNumber = contract.frame.previous;
        outReceipt.reservationId = reservation;
        outReceipt.cameraProfile = cameraProfile;
        outReceipt.upscaleMode = contract.upscaleMode;
        outReceipt.dlssQuality = contract.dlssQuality;
        outReceipt.resetReason = contract.frame.reset;
        outReceipt.jitterX = contract.frame.jitterX;
        outReceipt.jitterY = contract.frame.jitterY;
        outReceipt.preExposure = contract.frame.preExposure;
        outReceipt.adaptedExposure = mHistory.exposureAndGlow().adaptedExposure;
        outReceipt.adaptedGlowEnergy = mHistory.exposureAndGlow().adaptedGlowEnergy;
        outReceipt.ssrHistoryActive =
            doesCameraProfileOwnTemporalHistory(cameraProfile) &&
            mHistory.currentSsrContract().hasHistory;
        outReceipt.mainCameraHistoryUpdated = updatedMainHistory;
        outReceipt.ngxDlssActive = ngxEvaluatedThisFrame;
        outReceipt.fallbackTemporalActive = fallbackTemporalEvaluatedThisFrame;
        outReceipt.drawsRecorded = drawsRecorded;
        outReceipt.assetCacheBufferDraws = assetCacheBufferDraws;
        return S_OK;
    }

    // Synchronization + readback helper for GPU exposure/glow compute state
    HRESULT readbackGpuExposureAndGlowState(
        Id waitReservationId,
        NativeGpuExposureGlowReadback& outState)
    {
        outState = {};
        if (!mInitialized || !mTimeline || !mGpuExposureGlowStateBuffer) return E_UNEXPECTED;
        if (waitReservationId > 0)
        {
            HRESULT hr = mTimeline->waitRetired(waitReservationId, 10000);
            if (FAILED(hr)) return hr;
        }

        const UINT64 copyBytes = sizeof(NativeGpuExposureGlowReadback);
        if (!mReadbackBuffer || mReadbackCapacity < copyBytes)
        {
            mReadbackBuffer.Reset();
            D3D12_HEAP_PROPERTIES rbHeap{};
            rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC rbDesc{};
            rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            rbDesc.Width = 256u;
            rbDesc.Height = 1;
            rbDesc.DepthOrArraySize = 1;
            rbDesc.MipLevels = 1;
            rbDesc.SampleDesc.Count = 1;
            rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HRESULT hr = mDevice->CreateCommittedResource(
                &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mReadbackBuffer));
            if (FAILED(hr)) return hr;
            mReadbackCapacity = 256u;
        }

        Com<ID3D12CommandAllocator> alloc;
        Com<ID3D12GraphicsCommandList> cmd;
        HRESULT hr = mDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
        if (FAILED(hr)) return hr;
        hr = mDevice->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&cmd));
        if (FAILED(hr)) return hr;

        transitionResource(
            cmd.Get(),
            mGpuExposureGlowStateBuffer.Get(),
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        cmd->CopyBufferRegion(
            mReadbackBuffer.Get(), 0,
            mGpuExposureGlowStateBuffer.Get(), 0,
            copyBytes);
        transitionResource(
            cmd.Get(),
            mGpuExposureGlowStateBuffer.Get(),
            D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

        hr = cmd->Close();
        if (FAILED(hr)) return hr;

        const Id copyRes = mNextReservation++;
        hr = mTimeline->submit(cmd.Get(), copyRes);
        if (FAILED(hr)) return hr;
        hr = mTimeline->finishConsumers(copyRes);
        if (FAILED(hr)) return hr;
        hr = mTimeline->waitRetired(copyRes, 10000);
        if (FAILED(hr)) return hr;

        void* mapped = nullptr;
        D3D12_RANGE range{0, static_cast<SIZE_T>(copyBytes)};
        hr = mReadbackBuffer->Map(0, &range, &mapped);
        if (FAILED(hr)) return hr;
        std::memcpy(&outState, mapped, copyBytes);
        D3D12_RANGE written{0, 0};
        mReadbackBuffer->Unmap(0, &written);
        return S_OK;
    }

    // Synchronization + readback helper for GPU verification tests
    HRESULT readbackSlotTextureBytes(
        Id reservationId,
        int targetIndex, // 0 = color, 1 = depth, 2 = motion, 3 = finalColor
        std::vector< std::uint8_t >& outBytes,
        std::uint32_t& outWidth,
        std::uint32_t& outHeight,
        std::uint32_t& outRowPitch)
    {
        if (!mInitialized || !mTimeline || reservationId == 0) return E_INVALIDARG;
        HRESULT hr = mTimeline->waitRetired(reservationId, 10000);
        if (FAILED(hr)) return hr;

        const std::size_t slotIdx = static_cast<std::size_t>((reservationId - 1u) % 3u);
        auto& slot = *mSlots[slotIdx];
        ID3D12Resource* src = nullptr;
        switch (targetIndex)
        {
        case 0: src = slot.frameCmds.targets.color.Get(); break;
        case 1: src = slot.frameCmds.targets.depth.Get(); break;
        case 2: src = slot.frameCmds.targets.motion.Get(); break;
        case 3: src = slot.frameCmds.targets.finalColor.Get(); break;
        default: return E_INVALIDARG;
        }
        if (!src) return E_INVALIDARG;

        const auto desc = src->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
        UINT64 totalBytes = 0;
        mDevice->GetCopyableFootprints(&desc, 0, 1, 0, &fp, nullptr, nullptr, &totalBytes);

        if (!mReadbackBuffer || mReadbackCapacity < totalBytes)
        {
            mReadbackBuffer.Reset();
            D3D12_HEAP_PROPERTIES rbHeap{};
            rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC rbDesc{};
            rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            rbDesc.Width = totalBytes;
            rbDesc.Height = 1;
            rbDesc.DepthOrArraySize = 1;
            rbDesc.MipLevels = 1;
            rbDesc.SampleDesc.Count = 1;
            rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr = mDevice->CreateCommittedResource(
                &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mReadbackBuffer));
            if (FAILED(hr)) return hr;
            mReadbackCapacity = totalBytes;
        }

        Com<ID3D12CommandAllocator> alloc;
        Com<ID3D12GraphicsCommandList> cmd;
        hr = mDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
        if (FAILED(hr)) return hr;
        hr = mDevice->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&cmd));
        if (FAILED(hr)) return hr;

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = mReadbackBuffer.Get();
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dstLoc.PlacedFootprint = fp;

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = src;
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        srcLoc.SubresourceIndex = 0;

        cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
        hr = cmd->Close();
        if (FAILED(hr)) return hr;

        const Id copyRes = mNextReservation++;
        hr = mTimeline->submit(cmd.Get(), copyRes);
        if (FAILED(hr)) return hr;
        hr = mTimeline->finishConsumers(copyRes);
        if (FAILED(hr)) return hr;
        hr = mTimeline->waitRetired(copyRes, 10000);
        if (FAILED(hr)) return hr;

        void* mapped = nullptr;
        D3D12_RANGE range{0, static_cast<SIZE_T>(totalBytes)};
        hr = mReadbackBuffer->Map(0, &range, &mapped);
        if (FAILED(hr)) return hr;

        outWidth = fp.Footprint.Width;
        outHeight = fp.Footprint.Height;
        outRowPitch = fp.Footprint.RowPitch;
        outBytes.resize(static_cast<std::size_t>(totalBytes));
        std::memcpy(outBytes.data(), static_cast<const std::uint8_t*>(mapped) + fp.Offset, outBytes.size());

        D3D12_RANGE written{0, 0};
        mReadbackBuffer->Unmap(0, &written);
        return S_OK;
    }

    const NativeMainCameraTemporalHistory& history() const noexcept { return mHistory; }
    NativeMainCameraTemporalHistory& history() noexcept { return mHistory; }
    Config config() const noexcept { return mConfig; }
    NativeUpscaleMode upscaleMode() const noexcept { return mUpscaleMode; }
    DlssQuality dlssQuality() const noexcept { return mDlssQuality; }
    bool initialized() const noexcept { return mInitialized; }
    ID3D12Device* device() const noexcept { return mDevice.Get(); }
    ID3D12CommandQueue* queue() const noexcept { return mQueue.Get(); }
    Submission* timeline() const noexcept { return mTimeline; }
    Id allocateNextReservation() noexcept { return mNextReservation++; }
    Id lastAllocatedReservation() const noexcept { return mNextReservation > 1 ? (mNextReservation - 1) : 0; }

    Targets* slotTargets(Id reservationId) noexcept
    {
        if (!mInitialized || reservationId == 0) return nullptr;
        const std::size_t idx = static_cast<std::size_t>((reservationId - 1u) % 3u);
        return mSlots[idx] ? &mSlots[idx]->frameCmds.targets : nullptr;
    }

    const Targets* slotTargets(Id reservationId) const noexcept
    {
        if (!mInitialized || reservationId == 0) return nullptr;
        const std::size_t idx = static_cast<std::size_t>((reservationId - 1u) % 3u);
        return mSlots[idx] ? &mSlots[idx]->frameCmds.targets : nullptr;
    }

    void extendSlotReservation(Id baseReservationId, Id extendedReservationId) noexcept
    {
        if (!mInitialized || baseReservationId == 0 || extendedReservationId <= baseReservationId)
            return;
        const std::size_t idx = static_cast<std::size_t>((baseReservationId - 1u) % 3u);
        if (mSlots[idx] && mSlots[idx]->lastReservation < extendedReservationId)
        {
            mSlots[idx]->lastReservation = extendedReservationId;
        }
    }

    HRESULT shutdown() noexcept
    {
        if (!mInitialized) return S_OK;
        if (mTimeline && mNextReservation > 1)
            (void)mTimeline->waitRetired(mNextReservation - 1, 10000);
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
        if (mNgxRuntime.dlss() && mNgxRuntime.dlss()->ownsHistory())
            (void)mNgxRuntime.dlss()->releaseRetired();
        mDlssResolver.reset();
#endif
        if (mTimeline)
            (void)mTimeline->stopAndDrain();
        for (auto& s : mSlots)
        {
            if (s && s->mappedUpload && s->uploadBuffer)
            {
                s->uploadBuffer->Unmap(0, nullptr);
                s->mappedUpload = nullptr;
            }
            s.reset();
        }
        mLatestSsrSceneHistory.reset();
        mInFlightSsrHistories.clear();
        HRESULT hr = S_OK;
#if FIREDODO_NATIVE_HAS_NGX_DLSS_HEADERS
        hr = mNgxRuntime.shutdown();
#endif
        mInitialized = false;
        return hr;
    }
};

inline NativeCameraSourceProfile translateSceneProfilePacketToTemporalMotionDraws(
    const NativeSceneProfilePacket& packet,
    std::vector<NativeTemporalMotionDrawCommand>& outDraws,
    const std::vector<NativeVertexBufferContract>* optionalBuffers = nullptr)
{
    outDraws.clear();
    const NativeCameraSourceProfile camProfile =
        classifyCameraSourceProfile(packet.profileKind);

    for (const auto& srcDraw : packet.basePacket.sceneDraws)
    {
        NativeTemporalMotionDrawCommand cmd{};
        cmd.entityId = srcDraw.drawId != 0 ? srcDraw.drawId : 1u;
        cmd.velocityPolicy = selectVelocityWritePolicy(srcDraw);
        cmd.isSkinnedRigged = srcDraw.material.rigged || srcDraw.shader.skinned || !srcDraw.skinJoints.empty();
        cmd.hasVertexDeformation =
            (srcDraw.material.family == NativeMaterialFamily::GrassMask ||
             srcDraw.material.family == NativeMaterialFamily::TreeVegetation ||
             srcDraw.material.family == NativeMaterialFamily::WaterSurface);
        cmd.enableSsrReflection =
            (srcDraw.material.family == NativeMaterialFamily::WaterSurface ||
             srcDraw.passStage == NativeScenePassStage::WaterSurfaceAndOptics);
        cmd.worldMatrix = srcDraw.modelMatrix;
        cmd.baseHdrColor = srcDraw.material.baseColorFactor;
        cmd.vertexBufferId = srcDraw.vertexBufferId;
        cmd.vertexBufferRevision = srcDraw.vertexBufferRevision;
        cmd.firstIndex = srcDraw.firstIndex;
        cmd.indexCount = srcDraw.indexCount;
        cmd.instanceCount = 1u;

        if (cmd.isSkinnedRigged)
        {
            const std::size_t jointCount = std::min<std::size_t>(
                srcDraw.skinJoints.size(), 110u);
            for (std::size_t j = 0; j < jointCount; ++j)
            {
                std::memcpy(
                    &cmd.skinPaletteFloats[j * 12u],
                    srcDraw.skinJoints[j].data(),
                    sizeof(float) * 12u);
            }
        }

        if (optionalBuffers && srcDraw.vertexBufferId != 0)
        {
            for (const auto& buf : *optionalBuffers)
            {
                if (buf.bufferId == srcDraw.vertexBufferId &&
                    (srcDraw.vertexBufferRevision == 0 || buf.revision == srcDraw.vertexBufferRevision))
                {
                    cmd.vertices.reserve(buf.vertices.size());
                    for (const auto& gv : buf.vertices)
                    {
                        NativeTemporalMotionVertex v{};
                        v.position[0] = gv.position[0];
                        v.position[1] = gv.position[1];
                        v.position[2] = gv.position[2];
                        v.normal[0] = gv.normal[0];
                        v.normal[1] = gv.normal[1];
                        v.normal[2] = gv.normal[2];
                        v.uv[0] = gv.uv[0];
                        v.uv[1] = gv.uv[1];
                        v.color[0] = static_cast<float>(gv.color[0]) / 255.0f;
                        v.color[1] = static_cast<float>(gv.color[1]) / 255.0f;
                        v.color[2] = static_cast<float>(gv.color[2]) / 255.0f;
                        v.color[3] = static_cast<float>(gv.color[3]) / 255.0f;
                        v.weights[0] = gv.weights[0];
                        v.weights[1] = gv.weights[1];
                        v.weights[2] = gv.weights[2];
                        v.weights[3] = gv.weights[3];
                        cmd.vertices.push_back(v);
                    }
                    const std::size_t startIdx = std::min<std::size_t>(srcDraw.firstIndex, buf.indices.size());
                    const std::size_t maxCount = buf.indices.size() - startIdx;
                    const std::size_t count = srcDraw.indexCount > 0
                        ? std::min<std::size_t>(srcDraw.indexCount, maxCount)
                        : maxCount;
                    cmd.indices.reserve(count);
                    for (std::size_t k = 0; k < count; ++k)
                        cmd.indices.push_back(static_cast<std::uint16_t>(buf.indices[startIdx + k]));
                    break;
                }
            }
        }
        outDraws.push_back(std::move(cmd));
    }
    return camProfile;
}

inline HRESULT executeSceneProfilePacketOnTemporalExecutor(
    NativeTemporalMotionGpuExecutor& executor,
    const NativeSceneProfilePacket& packet,
    const std::array<float, 3>& cameraOrigin,
    const std::array<float, 3>& cameraForward,
    float targetExposure,
    float targetGlowEnergy,
    float dtSeconds,
    Reset explicitReset,
    NativeTemporalMotionFrameReceipt& outReceipt,
    NativeAssetCache* assetCache = nullptr,
    const std::vector<NativeVertexBufferContract>* optionalBuffers = nullptr)
{
    std::vector<NativeTemporalMotionDrawCommand> draws;
    const NativeCameraSourceProfile camProfile =
        translateSceneProfilePacketToTemporalMotionDraws(packet, draws, optionalBuffers);
    return executor.executeCameraFrame(
        camProfile,
        packet.basePacket.camera.view,
        packet.basePacket.camera.projection,
        cameraOrigin,
        cameraForward,
        draws,
        targetExposure,
        targetGlowEnergy,
        dtSeconds,
        explicitReset,
        outReceipt,
        assetCache);
}

} // namespace firedodo_native

#include "firedodo_native_ui_hud_tools.h"

