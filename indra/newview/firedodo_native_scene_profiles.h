// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// M3 scene and source camera profile contracts, 26-feature profile matrix,
// physical draw/material/stage census, and strict zero-silent-fallback admission.
#pragma once

#include "firedodo_native_admission.h"
#include "firedodo_native_frontend_state.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace firedodo_native
{
enum class NativeCameraProfileKind : std::uint8_t
{
    MainScene = 0,
    ShadowCascade = 1,
    ProjectorShadow = 2,
    ReflectionProbeDefaultFace = 3,
    ReflectionProbeLocalFace = 4,
    ImpostorAtlas = 5,
    PlanarHeroMirror = 6,
    Count = 7
};

inline const char* nativeCameraProfileKindName(NativeCameraProfileKind kind) noexcept
{
    switch (kind)
    {
    case NativeCameraProfileKind::MainScene: return "MainScene";
    case NativeCameraProfileKind::ShadowCascade: return "ShadowCascade";
    case NativeCameraProfileKind::ProjectorShadow: return "ProjectorShadow";
    case NativeCameraProfileKind::ReflectionProbeDefaultFace: return "ReflectionProbeDefaultFace";
    case NativeCameraProfileKind::ReflectionProbeLocalFace: return "ReflectionProbeLocalFace";
    case NativeCameraProfileKind::ImpostorAtlas: return "ImpostorAtlas";
    case NativeCameraProfileKind::PlanarHeroMirror: return "PlanarHeroMirror";
    default: return "InvalidCameraProfileKind";
    }
}

enum class NativeM3Feature : std::uint8_t
{
    SimpleOpaqueAndMask = 0,
    GrassAndTreeVegetation = 1,
    TerrainLegacyAndPbr = 2,
    LegacyMaterialAndShiny = 3,
    BumpAndPostBump = 4,
    Fullbright = 5,
    PbrMultiSrvOpaqueAndMask = 6,
    PbrAlphaBlend = 7,
    RiggedAvatarSkinning = 8,
    ParticleSystemAndLights = 9,
    OrderedAlphaPreWater = 10,
    WaterAboveAndUnderwater = 11,
    OrderedAlphaPostWater = 12,
    ShadowCascadesAndProjectors = 13,
    ReflectionProbesNative = 14,
    ImpostorAtlasNative = 15,
    HdriEnvironmentSky = 16,
    HeroPlanarMirror = 17,
    DepthOfField = 18,
    ScreenSpaceGlobalIllumination = 19,
    SubsurfaceScattering = 20,
    VolumetricLighting = 21,
    CloudShadows = 22,
    WaterCaustics = 23,
    DeferredSpecularGlareAlpha = 24,
    CustomGltfAndControlAvatar = 25,
    Count = 26
};

constexpr std::uint32_t nativeM3FeatureBit(NativeM3Feature feature) noexcept
{
    return static_cast<unsigned>(feature) < static_cast<unsigned>(NativeM3Feature::Count)
        ? (1u << static_cast<unsigned>(feature))
        : 0u;
}

constexpr std::uint32_t kKnownNativeM3FeatureMask =
    (1u << static_cast<unsigned>(NativeM3Feature::Count)) - 1u;

enum class NativeProfileSupportPolicy : std::uint8_t
{
    SupportedInProfile = 0,
    RequiresExplicitContractInProfile = 1,
    IntentionallyExcludedByProfile = 2
};

struct NativeM3FeatureMatrixRow
{
    NativeM3Feature feature;
    const char* name;
    const char* viewerSourceAnchor;
    std::array<NativeProfileSupportPolicy, static_cast<std::size_t>(NativeCameraProfileKind::Count)> policyByProfile;
    bool requiresDedicatedContract;
    bool requiresPhysicalDrawsWhenActive;
};

inline const std::array<NativeM3FeatureMatrixRow, static_cast<std::size_t>(NativeM3Feature::Count)>&
m3FeatureProfileMatrix() noexcept
{
    using P = NativeProfileSupportPolicy;
    // Profile column order:
    // [0] MainScene
    // [1] ShadowCascade
    // [2] ProjectorShadow
    // [3] ReflectionProbeDefaultFace
    // [4] ReflectionProbeLocalFace
    // [5] ImpostorAtlas
    // [6] PlanarHeroMirror
    static constexpr std::array<NativeM3FeatureMatrixRow, static_cast<std::size_t>(NativeM3Feature::Count)> matrix{{
        {NativeM3Feature::SimpleOpaqueAndMask, "SimpleOpaqueAndMask",
         "indra/newview/lldrawpoolsimple.cpp, lldrawpoolalpha.cpp",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::GrassAndTreeVegetation, "GrassAndTreeVegetation",
         "indra/newview/llvograss.cpp, llvotree.cpp, firedodo_native_grass_renderer.h",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::TerrainLegacyAndPbr, "TerrainLegacyAndPbr",
         "indra/newview/lldrawpoolterrain.cpp, firedodo_native_terrain_renderer.h",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::LegacyMaterialAndShiny, "LegacyMaterialAndShiny",
         "indra/newview/lldrawpoolmaterials.cpp, firedodo_native_legacy_material_renderer.h, firedodo_native_fullbright_shiny_scene.h",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::BumpAndPostBump, "BumpAndPostBump",
         "indra/newview/lldrawpoolbump.cpp, firedodo_native_bump_renderer.h, firedodo_native_post_bump_scene.h",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::Fullbright, "Fullbright",
         "indra/newview/lldrawpoolsimple.cpp, firedodo_native_fullbright_scene.h",
         {P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::PbrMultiSrvOpaqueAndMask, "PbrMultiSrvOpaqueAndMask",
         "indra/newview/lldrawpoolgltfPBR.cpp, firedodo_native_pbr_mesh_renderer.h",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::PbrAlphaBlend, "PbrAlphaBlend",
         "indra/newview/lldrawpoolgltfPBR.cpp, firedodo_native_pbr_alpha_scene.h",
         {P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::RiggedAvatarSkinning, "RiggedAvatarSkinning",
         "indra/newview/llvoavatar.cpp, firedodo_native_avatar_renderer.h",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::ParticleSystemAndLights, "ParticleSystemAndLights",
         "indra/newview/llvopartgroup.cpp, pipeline.cpp, firedodo_native_probe_default_post.h",
         {P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile},
         false, false},
        {NativeM3Feature::OrderedAlphaPreWater, "OrderedAlphaPreWater",
         "indra/newview/lldrawpoolalpha.cpp, firedodo_native_ordered_alpha_scene.h",
         {P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::WaterAboveAndUnderwater, "WaterAboveAndUnderwater",
         "indra/newview/lldrawpoolwater.cpp, firedodo_native_water_renderer.h, firedodo_native_water_underwater.h",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::RequiresExplicitContractInProfile},
         true, true},
        {NativeM3Feature::OrderedAlphaPostWater, "OrderedAlphaPostWater",
         "indra/newview/lldrawpoolalpha.cpp, firedodo_native_ordered_alpha_scene.h",
         {P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::ShadowCascadesAndProjectors, "ShadowCascadesAndProjectors",
         "indra/newview/pipeline.cpp, firedodo_native_directional_shadow_scene.h, firedodo_native_projector_shadow_scene.h",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, false},
        {NativeM3Feature::ReflectionProbesNative, "ReflectionProbesNative",
         "indra/newview/llreflectionmapmanager.cpp, firedodo_native_reflection_probe_producer.h",
         {P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, false},
        {NativeM3Feature::ImpostorAtlasNative, "ImpostorAtlasNative",
         "indra/newview/llvoavatar.cpp, firedodo_native_impostor_cache.h",
         {P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, false},
        {NativeM3Feature::HdriEnvironmentSky, "HdriEnvironmentSky",
         "indra/newview/llvosky.cpp, llvowlsky.cpp, firedodo_native_probe_environment_sky.h",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::RequiresExplicitContractInProfile, P::RequiresExplicitContractInProfile, P::RequiresExplicitContractInProfile, P::RequiresExplicitContractInProfile},
         true, false},
        {NativeM3Feature::HeroPlanarMirror, "HeroPlanarMirror",
         "indra/newview/llreflectionmapmanager.cpp, pipeline.cpp",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::RequiresExplicitContractInProfile},
         true, false},
        {NativeM3Feature::DepthOfField, "DepthOfField",
         "indra/newview/pipeline.cpp, app_settings/shaders/class1/deferred/dofCombineF.glsl",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile},
         true, false},
        {NativeM3Feature::ScreenSpaceGlobalIllumination, "ScreenSpaceGlobalIllumination",
         "indra/newview/pipeline.cpp, app_settings/shaders/class1/deferred/ssgiF.glsl",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile},
         true, false},
        {NativeM3Feature::SubsurfaceScattering, "SubsurfaceScattering",
         "indra/newview/pipeline.cpp, app_settings/shaders/class1/deferred/softenLightF.glsl",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::RequiresExplicitContractInProfile, P::RequiresExplicitContractInProfile},
         true, false},
        {NativeM3Feature::VolumetricLighting, "VolumetricLighting",
         "indra/newview/pipeline.cpp, app_settings/shaders/class1/deferred/sunLightF.glsl",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile},
         true, false},
        {NativeM3Feature::CloudShadows, "CloudShadows",
         "indra/newview/pipeline.cpp, firedodo_native_cloud_scene.h",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::RequiresExplicitContractInProfile, P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::RequiresExplicitContractInProfile},
         true, false},
        {NativeM3Feature::WaterCaustics, "WaterCaustics",
         "indra/newview/lldrawpoolwater.cpp, firedodo_native_water_lighting.h",
         {P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::RequiresExplicitContractInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::RequiresExplicitContractInProfile},
         true, false},
        {NativeM3Feature::DeferredSpecularGlareAlpha, "DeferredSpecularGlareAlpha",
         "indra/newview/pipeline.cpp, firedodo_native_glow_scene.h",
         {P::SupportedInProfile, P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile,
          P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true},
        {NativeM3Feature::CustomGltfAndControlAvatar, "CustomGltfAndControlAvatar",
         "indra/newview/lldrawpoolgltfPBR.cpp, llvocontrolavatar.cpp",
         {P::SupportedInProfile, P::SupportedInProfile, P::SupportedInProfile,
          P::IntentionallyExcludedByProfile, P::IntentionallyExcludedByProfile, P::SupportedInProfile, P::SupportedInProfile},
         false, true}
    }};
    return matrix;
}

inline bool validateM3FeatureProfileMatrix() noexcept
{
    const auto& mat = m3FeatureProfileMatrix();
    if (mat.size() != static_cast<std::size_t>(NativeM3Feature::Count))
        return false;
    for (std::size_t i = 0; i < mat.size(); ++i)
    {
        const auto& row = mat[i];
        if (static_cast<std::size_t>(row.feature) != i ||
            !row.name || row.name[0] == '\0' ||
            !row.viewerSourceAnchor || row.viewerSourceAnchor[0] == '\0')
            return false;
        // Every inventoried M3 feature must be supported (or contract-admitted) in MainScene,
        // proving that source-profile exclusions in auxiliary cameras never hide missing MainScene support.
        const auto mainPolicy = row.policyByProfile[static_cast<std::size_t>(NativeCameraProfileKind::MainScene)];
        if (mainPolicy == NativeProfileSupportPolicy::IntentionallyExcludedByProfile)
            return false;
    }
    return true;
}

struct NativeLocalLightContract
{
    Id lightId = 0;
    bool isSpot = false;
    std::array<float, 3> positionView{0.f, 0.f, -1.f};
    std::array<float, 3> directionView{0.f, 0.f, -1.f};
    std::array<float, 3> colorLinear{1.f, 1.f, 1.f};
    float radius = 8.f;
    float falloff = 1.f;
    float spotCosInner = 0.92f;
    float spotCosOuter = 0.70f;
    float classicScale = 1.f;

    bool valid() const noexcept
    {
        if (!lightId || !std::isfinite(radius) || radius <= 0.f ||
            !std::isfinite(falloff) || falloff < 0.f ||
            !std::isfinite(classicScale) || classicScale <= 0.f)
            return false;
        for (float v : positionView) if (!std::isfinite(v)) return false;
        for (float v : directionView) if (!std::isfinite(v)) return false;
        for (float v : colorLinear) if (!std::isfinite(v) || v < 0.f) return false;
        if (isSpot)
        {
            if (!std::isfinite(spotCosInner) || !std::isfinite(spotCosOuter) ||
                spotCosOuter < -1.f || spotCosInner > 1.f || spotCosOuter > spotCosInner)
                return false;
        }
        return true;
    }
};

struct NativeDefaultProbeLightPassContract
{
    bool enabled = false;
    bool executedAfterBaseSoften = true;
    bool executedBeforeAtmosphereAndWater = true;
    float hdrClampMax = 10.0f;
    float classicAttenuationScale = 1.0f;
    std::uint32_t storageRoundingBits = 8; // 8 (UNORM8) or 16 (FLOAT16)
    std::vector<NativeLocalLightContract> pointLights;
    std::vector<NativeLocalLightContract> spotLights;
    std::uint32_t clippedLightProofCount = 0;
    std::uint32_t totalSubmittedLocalLightDraws = 0;

    bool valid() const noexcept
    {
        if (!enabled) return true;
        if (!executedAfterBaseSoften || !executedBeforeAtmosphereAndWater)
            return false;
        if (!std::isfinite(hdrClampMax) || hdrClampMax <= 0.f || hdrClampMax > 65504.f)
            return false;
        if (!std::isfinite(classicAttenuationScale) || classicAttenuationScale <= 0.f)
            return false;
        if (storageRoundingBits != 8u && storageRoundingBits != 16u)
            return false;
        if (pointLights.empty() && spotLights.empty() && clippedLightProofCount == 0)
            return false;
        if (totalSubmittedLocalLightDraws !=
            pointLights.size() + spotLights.size() + clippedLightProofCount)
            return false;
        for (const auto& l : pointLights)
            if (l.isSpot || !l.valid()) return false;
        for (const auto& l : spotLights)
            if (!l.isSpot || !l.valid()) return false;
        return true;
    }
};

struct NativeWaterOpticsContract
{
    bool enabled = false;
    bool underwaterCamera = false;
    std::array<float, 4> waterPlane{0.f, 1.f, 0.f, 0.f}; // normal.xyz, d
    std::array<float, 4> waterFogColor{0.04f, 0.22f, 0.34f, 1.0f};
    float waterFogDensity = 0.12f;
    float waterFogKs = 1.0f;
    float waveFoamIntensity = 0.25f;
    float fresnelScale = 0.65f;
    bool causticsEnabled = false;
    float causticsIntensity = 0.35f;

    bool valid(const std::array<float, 3>& cameraOrigin) const noexcept
    {
        if (!enabled) return !causticsEnabled;
        if (!std::isfinite(waterFogDensity) || waterFogDensity < 0.f ||
            !std::isfinite(waterFogKs) || waterFogKs < 0.f ||
            !std::isfinite(waveFoamIntensity) || waveFoamIntensity < 0.f ||
            !std::isfinite(fresnelScale) || fresnelScale < 0.f || fresnelScale > 1.f ||
            !std::isfinite(causticsIntensity) || causticsIntensity < 0.f)
            return false;
        if (causticsEnabled && causticsIntensity <= 0.f)
            return false;
        double nLenSq = 0.0;
        for (unsigned i = 0; i < 4; ++i)
        {
            if (!std::isfinite(waterPlane[i]) || !std::isfinite(waterFogColor[i]))
                return false;
            if (waterFogColor[i] < 0.f) return false;
            if (i < 3) nLenSq += static_cast<double>(waterPlane[i]) * waterPlane[i];
        }
        if (std::fabs(std::sqrt(nLenSq) - 1.0) > 1e-3)
            return false;
        const float signedDist =
            cameraOrigin[0] * waterPlane[0] +
            cameraOrigin[1] * waterPlane[1] +
            cameraOrigin[2] * waterPlane[2] +
            waterPlane[3];
        if (!std::isfinite(signedDist)) return false;
        // Camera side must match underwaterCamera flag
        if (underwaterCamera && signedDist > 1e-3f) return false;
        if (!underwaterCamera && signedDist < -1e-3f) return false;
        return true;
    }
};

struct NativeHdriEnvironmentContract
{
    bool enabled = false;
    Id hdriAssetId = 0;
    std::uint64_t hdriRevision = 0;
    float intensity = 1.0f;
    float rotationRadians = 0.0f;
    std::array<float, 3> tintLinear{1.f, 1.f, 1.f};

    bool valid() const noexcept
    {
        if (!enabled) return true;
        if (!hdriAssetId || !hdriRevision ||
            !std::isfinite(intensity) || intensity <= 0.f ||
            !std::isfinite(rotationRadians))
            return false;
        for (float c : tintLinear)
            if (!std::isfinite(c) || c < 0.f) return false;
        return true;
    }
};

struct NativePlanarMirrorContract
{
    bool enabled = false;
    Id mirrorTextureAssetId = 0;
    std::uint64_t mirrorTextureRevision = 0;
    std::array<float, 4> clipPlane{0.f, 1.f, 0.f, 0.f}; // normal.xyz, d
    float reflectivity = 0.8f;
    bool cameraMirrored = false;

    bool validForProfile(NativeCameraProfileKind profileKind, const NativeCameraStateContract& camera) const noexcept
    {
        if (!enabled) return true;
        if (!std::isfinite(reflectivity) || reflectivity <= 0.f || reflectivity > 1.f)
            return false;
        double nLenSq = 0.0;
        for (unsigned i = 0; i < 4; ++i)
        {
            if (!std::isfinite(clipPlane[i])) return false;
            if (i < 3) nLenSq += static_cast<double>(clipPlane[i]) * clipPlane[i];
        }
        if (std::fabs(std::sqrt(nLenSq) - 1.0) > 1e-3)
            return false;
        if (profileKind == NativeCameraProfileKind::PlanarHeroMirror)
        {
            if (!cameraMirrored || !camera.mirrored)
                return false;
        }
        else if (profileKind == NativeCameraProfileKind::MainScene)
        {
            if (!mirrorTextureAssetId || !mirrorTextureRevision)
                return false;
        }
        else
        {
            return false;
        }
        return true;
    }
};

struct NativeDepthOfFieldContract
{
    bool enabled = false;
    float focalDistance = 4.0f;
    float focalLengthMm = 50.0f;
    float fStop = 2.8f;
    float maxCoCRadiusPixels = 4.0f;

    bool valid() const noexcept
    {
        if (!enabled) return true;
        return std::isfinite(focalDistance) && focalDistance > 0.05f &&
               std::isfinite(focalLengthMm) && focalLengthMm > 1.0f &&
               std::isfinite(fStop) && fStop >= 0.5f && fStop <= 64.0f &&
               std::isfinite(maxCoCRadiusPixels) && maxCoCRadiusPixels >= 1.0f && maxCoCRadiusPixels <= 32.0f;
    }
};

struct NativeSsgiContract
{
    bool enabled = false;
    float intensity = 0.45f;
    float radius = 2.5f;
    std::uint32_t raySteps = 8;
    std::array<float, 3> bounceTint{0.85f, 0.82f, 0.78f};

    bool valid() const noexcept
    {
        if (!enabled) return true;
        if (!std::isfinite(intensity) || intensity <= 0.f || intensity > 4.f ||
            !std::isfinite(radius) || radius <= 0.f ||
            raySteps == 0 || raySteps > 64)
            return false;
        for (float c : bounceTint)
            if (!std::isfinite(c) || c < 0.f) return false;
        return true;
    }
};

struct NativeSssContract
{
    bool enabled = false;
    float diffusionWidth = 0.35f;
    std::array<float, 3> falloffColor{0.9f, 0.35f, 0.25f};

    bool valid() const noexcept
    {
        if (!enabled) return true;
        if (!std::isfinite(diffusionWidth) || diffusionWidth <= 0.f || diffusionWidth > 2.f)
            return false;
        for (float c : falloffColor)
            if (!std::isfinite(c) || c < 0.f) return false;
        return true;
    }
};

struct NativeVolumetricsContract
{
    bool enabled = false;
    float density = 0.15f;
    float anisotropyG = 0.6f;
    std::uint32_t marchSteps = 16;
    std::array<float, 3> scatterColor{0.95f, 0.9f, 0.8f};

    bool valid() const noexcept
    {
        if (!enabled) return true;
        if (!std::isfinite(density) || density <= 0.f || density > 2.f ||
            !std::isfinite(anisotropyG) || anisotropyG <= -1.f || anisotropyG >= 1.f ||
            marchSteps == 0 || marchSteps > 128)
            return false;
        for (float c : scatterColor)
            if (!std::isfinite(c) || c < 0.f) return false;
        return true;
    }
};

struct NativeCloudShadowContract
{
    bool enabled = false;
    Id cloudMaskAssetId = 0;
    std::uint64_t cloudMaskRevision = 0;
    float coverage = 0.5f;
    float shadowDarkening = 0.45f;
    std::array<float, 2> windOffset{0.1f, 0.05f};

    bool valid() const noexcept
    {
        if (!enabled) return true;
        if (!cloudMaskAssetId || !cloudMaskRevision ||
            !std::isfinite(coverage) || coverage <= 0.f || coverage > 1.f ||
            !std::isfinite(shadowDarkening) || shadowDarkening <= 0.f || shadowDarkening > 1.f)
            return false;
        for (float v : windOffset)
            if (!std::isfinite(v)) return false;
        return true;
    }
};

struct NativeSceneProfilePacket
{
    NativeFrontendFramePacket basePacket{};
    NativeCameraProfileKind profileKind = NativeCameraProfileKind::MainScene;
    std::uint32_t subPassIndex = 0;
    std::uint32_t activeFeatureMask = 0;
    bool enforceStrictStageOrder = true;

    NativeDefaultProbeLightPassContract defaultProbeLights{};
    NativeWaterOpticsContract waterOptics{};
    NativeHdriEnvironmentContract hdriEnvironment{};
    NativePlanarMirrorContract planarMirror{};
    NativeDepthOfFieldContract depthOfField{};
    NativeSsgiContract ssgi{};
    NativeSssContract sss{};
    NativeVolumetricsContract volumetrics{};
    NativeCloudShadowContract cloudShadows{};

    std::vector<NativeLocalLightContract> mainLocalLights;
    Id publishedOutputAssetId = 0;
    std::uint64_t publishedOutputRevision = 0;
    Id impostorAtlasAssetId = 0;
    std::uint64_t impostorAtlasRevision = 0;
    Id directionalShadowAssetId = 0;
    std::uint64_t directionalShadowRevision = 0;
    Id projectorShadowAssetId = 0;
    std::uint64_t projectorShadowRevision = 0;
    Id defaultProbeAssetId = 0;
    std::uint64_t defaultProbeRevision = 0;
    Id localProbeAssetId = 0;
    std::uint64_t localProbeRevision = 0;
    float shadowAttenuationFactor = 1.0f;
    float probeEnvironmentBoost = 0.0f;
};

struct NativeScenePhysicalCensus
{
    NativeCameraProfileKind profileKind = NativeCameraProfileKind::MainScene;
    std::uint32_t subPassIndex = 0;
    std::uint32_t totalSceneDraws = 0;
    std::uint32_t totalUiDraws = 0;
    std::uint64_t totalIndices = 0;
    std::uint64_t totalTriangles = 0;

    std::uint32_t slotsWithBaseColor = 0;
    std::uint32_t slotsWithNormal = 0;
    std::uint32_t slotsWithMetallicRoughness = 0;
    std::uint32_t slotsWithEmissive = 0;
    std::uint32_t fourSlotPbrDraws = 0;

    std::uint32_t riggedDraws = 0;
    std::uint32_t totalSkinJoints = 0;
    std::uint32_t shadowCasterDraws = 0;
    std::uint64_t shadowCasterTriangles = 0;

    std::uint32_t simpleOpaqueAndMaskDraws = 0;
    std::uint32_t grassAndVegetationDraws = 0;
    std::uint32_t terrainDraws = 0;
    std::uint32_t legacyAndShinyDraws = 0;
    std::uint32_t bumpAndPostBumpDraws = 0;
    std::uint32_t fullbrightDraws = 0;
    std::uint32_t pbrOpaqueAndMaskDraws = 0;
    std::uint32_t pbrAlphaBlendDraws = 0;
    std::uint32_t particleDraws = 0;
    std::uint32_t alphaBeforeWaterDraws = 0;
    std::uint32_t waterSurfaceDraws = 0;
    std::uint32_t alphaAfterWaterDraws = 0;
    std::uint32_t customGltfAndControlAvatarDraws = 0;
    std::uint32_t deferredSpecularGlareDraws = 0;

    std::uint32_t localPointLightCount = 0;
    std::uint32_t localSpotLightCount = 0;
    std::uint32_t clippedLocalLightProofs = 0;
    bool underwaterCameraActive = false;
    bool strictStageOrderMaintained = true;

    std::array<std::uint32_t, 12> drawsByStage{};
    std::uint32_t observedFeatureMask = 0;
};

enum class NativeSceneProfileAdmissionCheck : unsigned
{
    Ready = 0,
    InvalidBaseFramePacket,
    InvalidFeatureMatrix,
    UnknownFeatureBit,
    InvalidCameraProfileParameters,
    ForbiddenFeatureInCameraProfile,
    ForbiddenDrawInCameraProfile,
    AlphaWaterOrderViolation,
    DefaultProbeLightOrderViolation,
    StageSequenceViolation,
    MissingActiveFeatureDraws,
    MissingWaterOpticsContract,
    WaterCameraSideMismatch,
    MissingHdriEnvironmentContract,
    InvalidMirrorClipPlaneOrCamera,
    InvalidDepthOfFieldContract,
    InvalidSsgiContract,
    InvalidSssContract,
    InvalidVolumetricsContract,
    InvalidCloudShadowContract,
    InvalidDefaultProbeLightContract,
};

inline const char* nativeSceneProfileAdmissionCheckName(NativeSceneProfileAdmissionCheck check) noexcept
{
    switch (check)
    {
    case NativeSceneProfileAdmissionCheck::Ready: return "Ready";
    case NativeSceneProfileAdmissionCheck::InvalidBaseFramePacket: return "InvalidBaseFramePacket";
    case NativeSceneProfileAdmissionCheck::InvalidFeatureMatrix: return "InvalidFeatureMatrix";
    case NativeSceneProfileAdmissionCheck::UnknownFeatureBit: return "UnknownFeatureBit";
    case NativeSceneProfileAdmissionCheck::InvalidCameraProfileParameters: return "InvalidCameraProfileParameters";
    case NativeSceneProfileAdmissionCheck::ForbiddenFeatureInCameraProfile: return "ForbiddenFeatureInCameraProfile";
    case NativeSceneProfileAdmissionCheck::ForbiddenDrawInCameraProfile: return "ForbiddenDrawInCameraProfile";
    case NativeSceneProfileAdmissionCheck::AlphaWaterOrderViolation: return "AlphaWaterOrderViolation";
    case NativeSceneProfileAdmissionCheck::DefaultProbeLightOrderViolation: return "DefaultProbeLightOrderViolation";
    case NativeSceneProfileAdmissionCheck::StageSequenceViolation: return "StageSequenceViolation";
    case NativeSceneProfileAdmissionCheck::MissingActiveFeatureDraws: return "MissingActiveFeatureDraws";
    case NativeSceneProfileAdmissionCheck::MissingWaterOpticsContract: return "MissingWaterOpticsContract";
    case NativeSceneProfileAdmissionCheck::WaterCameraSideMismatch: return "WaterCameraSideMismatch";
    case NativeSceneProfileAdmissionCheck::MissingHdriEnvironmentContract: return "MissingHdriEnvironmentContract";
    case NativeSceneProfileAdmissionCheck::InvalidMirrorClipPlaneOrCamera: return "InvalidMirrorClipPlaneOrCamera";
    case NativeSceneProfileAdmissionCheck::InvalidDepthOfFieldContract: return "InvalidDepthOfFieldContract";
    case NativeSceneProfileAdmissionCheck::InvalidSsgiContract: return "InvalidSsgiContract";
    case NativeSceneProfileAdmissionCheck::InvalidSssContract: return "InvalidSssContract";
    case NativeSceneProfileAdmissionCheck::InvalidVolumetricsContract: return "InvalidVolumetricsContract";
    case NativeSceneProfileAdmissionCheck::InvalidCloudShadowContract: return "InvalidCloudShadowContract";
    case NativeSceneProfileAdmissionCheck::InvalidDefaultProbeLightContract: return "InvalidDefaultProbeLightContract";
    }
    return "InvalidNativeSceneProfileAdmissionCheck";
}

struct NativeSceneProfileAdmissionResult
{
    NativeSceneProfileAdmissionCheck check = NativeSceneProfileAdmissionCheck::Ready;
    std::uint32_t missingOrForbiddenFeatureMask = 0;
    NativeScenePhysicalCensus census{};

    bool admitted() const noexcept { return check == NativeSceneProfileAdmissionCheck::Ready; }
};

inline bool isAlphaBlendMaterialFamily(NativeMaterialFamily family) noexcept
{
    return family == NativeMaterialFamily::PbrAlphaBlend ||
           family == NativeMaterialFamily::SimpleAlphaBlend ||
           family == NativeMaterialFamily::LegacyAlphaBlend ||
           family == NativeMaterialFamily::ParticleAlpha ||
           family == NativeMaterialFamily::ParticleAdditive;
}

inline std::uint32_t classifyDrawM3Features(const NativeSceneDrawCommand& draw) noexcept
{
    std::uint32_t mask = 0;
    switch (draw.material.family)
    {
    case NativeMaterialFamily::SimpleOpaque:
    case NativeMaterialFamily::SimpleAlphaMask:
        mask |= nativeM3FeatureBit(NativeM3Feature::SimpleOpaqueAndMask);
        break;
    case NativeMaterialFamily::GrassMask:
    case NativeMaterialFamily::TreeVegetation:
        mask |= nativeM3FeatureBit(NativeM3Feature::GrassAndTreeVegetation);
        break;
    case NativeMaterialFamily::TerrainLegacy:
    case NativeMaterialFamily::TerrainPbr:
        mask |= nativeM3FeatureBit(NativeM3Feature::TerrainLegacyAndPbr);
        break;
    case NativeMaterialFamily::LegacyMaterial:
    case NativeMaterialFamily::FullbrightShiny:
    case NativeMaterialFamily::LegacyAlphaBlend:
        mask |= nativeM3FeatureBit(NativeM3Feature::LegacyMaterialAndShiny);
        break;
    case NativeMaterialFamily::Bump:
    case NativeMaterialFamily::PostBump:
        mask |= nativeM3FeatureBit(NativeM3Feature::BumpAndPostBump);
        break;
    case NativeMaterialFamily::Fullbright:
        mask |= nativeM3FeatureBit(NativeM3Feature::Fullbright);
        break;
    case NativeMaterialFamily::PbrOpaque:
    case NativeMaterialFamily::PbrAlphaMask:
        mask |= nativeM3FeatureBit(NativeM3Feature::PbrMultiSrvOpaqueAndMask);
        break;
    case NativeMaterialFamily::PbrAlphaBlend:
        mask |= nativeM3FeatureBit(NativeM3Feature::PbrAlphaBlend);
        break;
    case NativeMaterialFamily::WaterSurface:
        mask |= nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater);
        break;
    case NativeMaterialFamily::ParticleAlpha:
    case NativeMaterialFamily::ParticleAdditive:
        mask |= nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
        break;
    case NativeMaterialFamily::CustomGltfAvatar:
    case NativeMaterialFamily::ControlAvatar:
        mask |= nativeM3FeatureBit(NativeM3Feature::CustomGltfAndControlAvatar);
        break;
    case NativeMaterialFamily::SimpleAlphaBlend:
        mask |= nativeM3FeatureBit(NativeM3Feature::SimpleOpaqueAndMask);
        break;
    case NativeMaterialFamily::Ui2D:
        break;
    }

    if (draw.material.rigged || draw.isAvatarBody)
        mask |= nativeM3FeatureBit(NativeM3Feature::RiggedAvatarSkinning);
    if (draw.isCustomGltfOrControlAvatar)
        mask |= nativeM3FeatureBit(NativeM3Feature::CustomGltfAndControlAvatar);
    if (draw.passStage == NativeScenePassStage::WorldAlphaBeforeWater)
        mask |= nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPreWater);
    if (draw.passStage == NativeScenePassStage::WaterSurfaceAndOptics)
        mask |= nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater);
    if (draw.passStage == NativeScenePassStage::WorldAlphaAfterWater)
        mask |= nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPostWater);
    if (draw.passStage != NativeScenePassStage::ShadowCaster)
    {
        if (draw.material.specularGlareAlpha > 0.f)
            mask |= nativeM3FeatureBit(NativeM3Feature::DeferredSpecularGlareAlpha);
        if (draw.material.sssStrength > 0.f)
            mask |= nativeM3FeatureBit(NativeM3Feature::SubsurfaceScattering);
    }
    return mask;
}

inline bool isDrawAllowedInCameraProfile(
    const NativeSceneDrawCommand& draw,
    NativeCameraProfileKind profileKind,
    std::uint32_t* outForbiddenMask = nullptr) noexcept
{
    const std::uint32_t drawFeatures = classifyDrawM3Features(draw);
    const auto& matrix = m3FeatureProfileMatrix();
    const auto profileIdx = static_cast<std::size_t>(profileKind);
    if (profileIdx >= static_cast<std::size_t>(NativeCameraProfileKind::Count))
        return false;

    std::uint32_t forbidden = 0;
    for (std::size_t f = 0; f < matrix.size(); ++f)
    {
        const std::uint32_t bit = 1u << static_cast<unsigned>(f);
        if ((drawFeatures & bit) != 0u)
        {
            if (matrix[f].policyByProfile[profileIdx] == NativeProfileSupportPolicy::IntentionallyExcludedByProfile)
                forbidden |= bit;
        }
    }

    if ((draw.passStage == NativeScenePassStage::DefaultProbeBaseSoften ||
         draw.passStage == NativeScenePassStage::DefaultProbeAdditiveLocalLights ||
         draw.passStage == NativeScenePassStage::DefaultProbeAtmosphere) &&
        profileKind != NativeCameraProfileKind::ReflectionProbeDefaultFace)
    {
        forbidden |= nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
    }

    if (profileKind == NativeCameraProfileKind::ReflectionProbeLocalFace)
    {
        if (isAlphaBlendMaterialFamily(draw.material.family) ||
            draw.renderState.blendMode != NativeBlendMode::Opaque)
        {
            forbidden |= nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPreWater);
        }
    }

    if (profileKind == NativeCameraProfileKind::ShadowCascade ||
        profileKind == NativeCameraProfileKind::ProjectorShadow)
    {
        if (!draw.castsShadow ||
            isAlphaBlendMaterialFamily(draw.material.family) ||
            draw.renderState.blendMode != NativeBlendMode::Opaque ||
            draw.passStage == NativeScenePassStage::WorldAlphaBeforeWater ||
            draw.passStage == NativeScenePassStage::WaterSurfaceAndOptics ||
            draw.passStage == NativeScenePassStage::WorldAlphaAfterWater ||
            draw.passStage == NativeScenePassStage::FullbrightAndShiny ||
            draw.passStage == NativeScenePassStage::PostBump ||
            draw.passStage == NativeScenePassStage::UiOverlay)
        {
            forbidden |= drawFeatures ? drawFeatures : 1u;
        }
    }

    if (outForbiddenMask) *outForbiddenMask = forbidden;
    return forbidden == 0u;
}

// Deterministic profile-aware draw filtering for auxiliary camera producers
// (e.g. building a valid ReflectionProbeLocalFace or ShadowCascade packet from a scene draw list).
inline std::vector<NativeSceneDrawCommand> filterDrawsForCameraProfile(
    const std::vector<NativeSceneDrawCommand>& sourceDraws,
    NativeCameraProfileKind profileKind,
    std::uint32_t* outExcludedDrawCount = nullptr)
{
    std::vector<NativeSceneDrawCommand> kept;
    kept.reserve(sourceDraws.size());
    std::uint32_t excluded = 0;
    for (const auto& d : sourceDraws)
    {
        NativeSceneDrawCommand copy = d;
        if (profileKind == NativeCameraProfileKind::ShadowCascade ||
            profileKind == NativeCameraProfileKind::ProjectorShadow)
        {
            if (d.castsShadow &&
                !isAlphaBlendMaterialFamily(d.material.family) &&
                d.renderState.blendMode == NativeBlendMode::Opaque &&
                (d.passStage == NativeScenePassStage::ShadowCaster ||
                 d.passStage == NativeScenePassStage::OpaqueWorld))
            {
                copy.passStage = NativeScenePassStage::ShadowCaster;
                copy.shader.program = NativeShaderProgramKind::ShadowCasterDepth;
                copy.renderState.blendMode = NativeBlendMode::Opaque;
                copy.renderState.depthEnable = true;
                copy.renderState.depthWrite = true;
                copy.material.sssStrength = 0.0f;
                copy.material.specularGlareAlpha = 0.0f;
            }
        }
        else if (profileKind == NativeCameraProfileKind::ReflectionProbeLocalFace)
        {
            copy.material.sssStrength = 0.0f;
        }

        if (isDrawAllowedInCameraProfile(copy, profileKind))
        {
            kept.push_back(std::move(copy));
        }
        else
        {
            ++excluded;
        }
    }
    if (outExcludedDrawCount) *outExcludedDrawCount = excluded;
    return kept;
}

inline NativeSceneProfileAdmissionResult evaluateSceneProfileAdmission(
    const NativeSceneProfilePacket& packet) noexcept
{
    NativeSceneProfileAdmissionResult result{};
    result.census.profileKind = packet.profileKind;
    result.census.subPassIndex = packet.subPassIndex;

    if (!validateM3FeatureProfileMatrix())
    {
        result.check = NativeSceneProfileAdmissionCheck::InvalidFeatureMatrix;
        return result;
    }

    if (static_cast<unsigned>(packet.profileKind) >= static_cast<unsigned>(NativeCameraProfileKind::Count))
    {
        result.check = NativeSceneProfileAdmissionCheck::InvalidCameraProfileParameters;
        return result;
    }

    if (!packet.basePacket.valid() ||
        !std::isfinite(packet.shadowAttenuationFactor) || packet.shadowAttenuationFactor < 0.f ||
        !std::isfinite(packet.probeEnvironmentBoost) || packet.probeEnvironmentBoost < 0.f)
    {
        result.check = NativeSceneProfileAdmissionCheck::InvalidBaseFramePacket;
        return result;
    }

    if ((packet.activeFeatureMask & ~kKnownNativeM3FeatureMask) != 0u)
    {
        result.check = NativeSceneProfileAdmissionCheck::UnknownFeatureBit;
        result.missingOrForbiddenFeatureMask = packet.activeFeatureMask & ~kKnownNativeM3FeatureMask;
        return result;
    }

    // Validate camera profile geometry & subPassIndex bounds
    const auto& cam = packet.basePacket.camera;
    switch (packet.profileKind)
    {
    case NativeCameraProfileKind::MainScene:
        if (packet.subPassIndex != 0)
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidCameraProfileParameters;
            return result;
        }
        break;
    case NativeCameraProfileKind::ShadowCascade:
        if (packet.subPassIndex >= 4 ||
            cam.viewport.width != cam.viewport.height ||
            !packet.basePacket.uiDraws.empty())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidCameraProfileParameters;
            return result;
        }
        break;
    case NativeCameraProfileKind::ProjectorShadow:
        if (packet.subPassIndex >= 2 || !packet.basePacket.uiDraws.empty())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidCameraProfileParameters;
            return result;
        }
        break;
    case NativeCameraProfileKind::ReflectionProbeDefaultFace:
    case NativeCameraProfileKind::ReflectionProbeLocalFace:
        if (packet.subPassIndex >= 6 ||
            cam.viewport.width != cam.viewport.height ||
            std::fabs(cam.fovYRadians - 1.57079632679f) > 0.025f ||
            !packet.basePacket.uiDraws.empty())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidCameraProfileParameters;
            return result;
        }
        break;
    case NativeCameraProfileKind::ImpostorAtlas:
        if (!packet.basePacket.uiDraws.empty())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidCameraProfileParameters;
            return result;
        }
        break;
    case NativeCameraProfileKind::PlanarHeroMirror:
        if (!cam.mirrored || !packet.planarMirror.enabled ||
            !packet.planarMirror.validForProfile(packet.profileKind, cam) ||
            !packet.basePacket.uiDraws.empty())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidMirrorClipPlaneOrCamera;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::HeroPlanarMirror);
            return result;
        }
        break;
    default:
        result.check = NativeSceneProfileAdmissionCheck::InvalidCameraProfileParameters;
        return result;
    }

    // Check activeFeatureMask against profile support policy
    const auto& matrix = m3FeatureProfileMatrix();
    const auto profileIdx = static_cast<std::size_t>(packet.profileKind);
    for (std::size_t f = 0; f < matrix.size(); ++f)
    {
        const std::uint32_t bit = 1u << static_cast<unsigned>(f);
        if ((packet.activeFeatureMask & bit) != 0u)
        {
            if (matrix[f].policyByProfile[profileIdx] == NativeProfileSupportPolicy::IntentionallyExcludedByProfile)
            {
                result.check = NativeSceneProfileAdmissionCheck::ForbiddenFeatureInCameraProfile;
                result.missingOrForbiddenFeatureMask |= bit;
                return result;
            }
        }
    }

    // Validate dedicated contracts whenever either the contract is enabled or the feature bit is active
    const auto hasFeature = [&](NativeM3Feature f) noexcept {
        return (packet.activeFeatureMask & nativeM3FeatureBit(f)) != 0u;
    };

    if (hasFeature(NativeM3Feature::WaterAboveAndUnderwater) ||
        hasFeature(NativeM3Feature::WaterCaustics) ||
        packet.waterOptics.enabled)
    {
        if (!packet.waterOptics.enabled)
        {
            result.check = NativeSceneProfileAdmissionCheck::MissingWaterOpticsContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater);
            return result;
        }
        // Check camera side vs underwaterCamera specifically so we can report WaterCameraSideMismatch
        const float signedDist =
            cam.origin[0] * packet.waterOptics.waterPlane[0] +
            cam.origin[1] * packet.waterOptics.waterPlane[1] +
            cam.origin[2] * packet.waterOptics.waterPlane[2] +
            packet.waterOptics.waterPlane[3];
        if ((packet.waterOptics.underwaterCamera && signedDist > 1e-3f) ||
            (!packet.waterOptics.underwaterCamera && signedDist < -1e-3f))
        {
            result.check = NativeSceneProfileAdmissionCheck::WaterCameraSideMismatch;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater);
            return result;
        }
        if (!packet.waterOptics.valid(cam.origin) ||
            (hasFeature(NativeM3Feature::WaterCaustics) && !packet.waterOptics.causticsEnabled))
        {
            result.check = NativeSceneProfileAdmissionCheck::MissingWaterOpticsContract;
            result.missingOrForbiddenFeatureMask =
                nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater) |
                (hasFeature(NativeM3Feature::WaterCaustics) ? nativeM3FeatureBit(NativeM3Feature::WaterCaustics) : 0u);
            return result;
        }
        result.census.underwaterCameraActive = packet.waterOptics.underwaterCamera;
    }

    if (hasFeature(NativeM3Feature::HdriEnvironmentSky) || packet.hdriEnvironment.enabled)
    {
        if (!packet.hdriEnvironment.enabled || !packet.hdriEnvironment.valid())
        {
            result.check = NativeSceneProfileAdmissionCheck::MissingHdriEnvironmentContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::HdriEnvironmentSky);
            return result;
        }
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::HdriEnvironmentSky);
    }

    if (hasFeature(NativeM3Feature::HeroPlanarMirror) || packet.planarMirror.enabled)
    {
        if (!packet.planarMirror.enabled ||
            !packet.planarMirror.validForProfile(packet.profileKind, cam))
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidMirrorClipPlaneOrCamera;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::HeroPlanarMirror);
            return result;
        }
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::HeroPlanarMirror);
    }

    if (hasFeature(NativeM3Feature::DepthOfField) || packet.depthOfField.enabled)
    {
        if (!packet.depthOfField.enabled || !packet.depthOfField.valid())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidDepthOfFieldContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::DepthOfField);
            return result;
        }
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::DepthOfField);
    }

    if (hasFeature(NativeM3Feature::ScreenSpaceGlobalIllumination) || packet.ssgi.enabled)
    {
        if (!packet.ssgi.enabled || !packet.ssgi.valid())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidSsgiContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::ScreenSpaceGlobalIllumination);
            return result;
        }
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ScreenSpaceGlobalIllumination);
    }

    if (hasFeature(NativeM3Feature::SubsurfaceScattering) || packet.sss.enabled)
    {
        if (!packet.sss.enabled || !packet.sss.valid())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidSssContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::SubsurfaceScattering);
            return result;
        }
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::SubsurfaceScattering);
    }

    if (hasFeature(NativeM3Feature::VolumetricLighting) || packet.volumetrics.enabled)
    {
        if (!packet.volumetrics.enabled || !packet.volumetrics.valid())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidVolumetricsContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::VolumetricLighting);
            return result;
        }
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::VolumetricLighting);
    }

    if (hasFeature(NativeM3Feature::CloudShadows) || packet.cloudShadows.enabled)
    {
        if (!packet.cloudShadows.enabled || !packet.cloudShadows.valid())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidCloudShadowContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::CloudShadows);
            return result;
        }
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::CloudShadows);
    }

    if (packet.defaultProbeLights.enabled ||
        (packet.profileKind == NativeCameraProfileKind::ReflectionProbeDefaultFace &&
         hasFeature(NativeM3Feature::ParticleSystemAndLights)))
    {
        if (packet.profileKind != NativeCameraProfileKind::ReflectionProbeDefaultFace ||
            !packet.defaultProbeLights.enabled)
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidDefaultProbeLightContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
            return result;
        }
        if (!packet.defaultProbeLights.executedAfterBaseSoften ||
            !packet.defaultProbeLights.executedBeforeAtmosphereAndWater)
        {
            result.check = NativeSceneProfileAdmissionCheck::DefaultProbeLightOrderViolation;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
            return result;
        }
        if (!packet.defaultProbeLights.valid())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidDefaultProbeLightContract;
            result.missingOrForbiddenFeatureMask = nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
            return result;
        }
        result.census.localPointLightCount += static_cast<std::uint32_t>(packet.defaultProbeLights.pointLights.size());
        result.census.localSpotLightCount += static_cast<std::uint32_t>(packet.defaultProbeLights.spotLights.size());
        result.census.clippedLocalLightProofs += packet.defaultProbeLights.clippedLightProofCount;
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
    }

    for (const auto& ml : packet.mainLocalLights)
    {
        if (!ml.valid())
        {
            result.check = NativeSceneProfileAdmissionCheck::InvalidDefaultProbeLightContract;
            return result;
        }
        if (ml.isSpot) ++result.census.localSpotLightCount;
        else ++result.census.localPointLightCount;
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
    }

    // Walk all physical draws, accumulate physical census, and enforce stage ordering + profile rules
    result.census.totalSceneDraws = static_cast<std::uint32_t>(packet.basePacket.sceneDraws.size());
    result.census.totalUiDraws = static_cast<std::uint32_t>(packet.basePacket.uiDraws.size());

    unsigned highestStageSeen = 0;
    bool seenWaterStage = false;
    bool seenAlphaAfterWater = false;
    bool seenDefaultProbeAdditiveLights = false;
    bool seenDefaultProbeAtmosphere = false;

    for (const auto& draw : packet.basePacket.sceneDraws)
    {
        std::uint32_t forbiddenMask = 0;
        if (!isDrawAllowedInCameraProfile(draw, packet.profileKind, &forbiddenMask))
        {
            result.check = NativeSceneProfileAdmissionCheck::ForbiddenDrawInCameraProfile;
            result.missingOrForbiddenFeatureMask = forbiddenMask;
            return result;
        }

        const unsigned stageOrd = static_cast<unsigned>(draw.passStage);
        ++result.census.drawsByStage[stageOrd];

        if (packet.enforceStrictStageOrder)
        {
            if (isAlphaBlendMaterialFamily(draw.material.family) &&
                draw.passStage != NativeScenePassStage::WorldAlphaBeforeWater &&
                draw.passStage != NativeScenePassStage::WorldAlphaAfterWater &&
                draw.passStage != NativeScenePassStage::DefaultProbeAdditiveLocalLights)
            {
                result.census.strictStageOrderMaintained = false;
                result.check = NativeSceneProfileAdmissionCheck::AlphaWaterOrderViolation;
                result.missingOrForbiddenFeatureMask =
                    nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPreWater);
                return result;
            }

            if (draw.passStage == NativeScenePassStage::WaterSurfaceAndOptics)
            {
                if (seenAlphaAfterWater)
                {
                    result.census.strictStageOrderMaintained = false;
                    result.check = NativeSceneProfileAdmissionCheck::AlphaWaterOrderViolation;
                    result.missingOrForbiddenFeatureMask =
                        nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater) |
                        nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPostWater);
                    return result;
                }
                seenWaterStage = true;
            }
            else if (draw.passStage == NativeScenePassStage::WorldAlphaBeforeWater)
            {
                if (seenWaterStage || seenAlphaAfterWater)
                {
                    result.census.strictStageOrderMaintained = false;
                    result.check = NativeSceneProfileAdmissionCheck::AlphaWaterOrderViolation;
                    result.missingOrForbiddenFeatureMask =
                        nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPreWater);
                    return result;
                }
            }
            else if (draw.passStage == NativeScenePassStage::WorldAlphaAfterWater)
            {
                seenAlphaAfterWater = true;
            }
            else if (draw.passStage == NativeScenePassStage::DefaultProbeBaseSoften)
            {
                if (seenDefaultProbeAdditiveLights || seenDefaultProbeAtmosphere || seenWaterStage)
                {
                    result.census.strictStageOrderMaintained = false;
                    result.check = NativeSceneProfileAdmissionCheck::DefaultProbeLightOrderViolation;
                    result.missingOrForbiddenFeatureMask =
                        nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
                    return result;
                }
            }
            else if (draw.passStage == NativeScenePassStage::DefaultProbeAtmosphere)
            {
                seenDefaultProbeAtmosphere = true;
            }
            else if (draw.passStage == NativeScenePassStage::DefaultProbeAdditiveLocalLights)
            {
                if (seenDefaultProbeAtmosphere || seenWaterStage)
                {
                    result.census.strictStageOrderMaintained = false;
                    result.check = NativeSceneProfileAdmissionCheck::DefaultProbeLightOrderViolation;
                    result.missingOrForbiddenFeatureMask =
                        nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
                    return result;
                }
                seenDefaultProbeAdditiveLights = true;
            }

            if (stageOrd < highestStageSeen)
            {
                result.census.strictStageOrderMaintained = false;
                result.check = NativeSceneProfileAdmissionCheck::StageSequenceViolation;
                return result;
            }
            highestStageSeen = stageOrd;
        }

        result.census.totalIndices += draw.indexCount;
        result.census.totalTriangles += draw.indexCount / 3u;

        if (draw.material.slotCount >= 1) ++result.census.slotsWithBaseColor;
        if (draw.material.slotCount >= 2) ++result.census.slotsWithNormal;
        if (draw.material.slotCount >= 3) ++result.census.slotsWithMetallicRoughness;
        if (draw.material.slotCount >= 4)
        {
            ++result.census.slotsWithEmissive;
            ++result.census.fourSlotPbrDraws;
        }

        if (draw.material.rigged)
        {
            ++result.census.riggedDraws;
            result.census.totalSkinJoints += static_cast<std::uint32_t>(draw.skinJoints.size());
        }

        if (draw.castsShadow)
        {
            ++result.census.shadowCasterDraws;
            result.census.shadowCasterTriangles += draw.indexCount / 3u;
        }

        const std::uint32_t drawFeatures = classifyDrawM3Features(draw);
        result.census.observedFeatureMask |= drawFeatures;

        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::SimpleOpaqueAndMask))
            ++result.census.simpleOpaqueAndMaskDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::GrassAndTreeVegetation))
            ++result.census.grassAndVegetationDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::TerrainLegacyAndPbr))
            ++result.census.terrainDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::LegacyMaterialAndShiny))
            ++result.census.legacyAndShinyDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::BumpAndPostBump))
            ++result.census.bumpAndPostBumpDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::Fullbright))
            ++result.census.fullbrightDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::PbrMultiSrvOpaqueAndMask))
            ++result.census.pbrOpaqueAndMaskDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::PbrAlphaBlend))
            ++result.census.pbrAlphaBlendDraws;
        if (draw.material.family == NativeMaterialFamily::ParticleAlpha ||
            draw.material.family == NativeMaterialFamily::ParticleAdditive)
            ++result.census.particleDraws;
        if (draw.passStage == NativeScenePassStage::WorldAlphaBeforeWater)
            ++result.census.alphaBeforeWaterDraws;
        if (draw.passStage == NativeScenePassStage::WaterSurfaceAndOptics ||
            draw.material.family == NativeMaterialFamily::WaterSurface)
            ++result.census.waterSurfaceDraws;
        if (draw.passStage == NativeScenePassStage::WorldAlphaAfterWater)
            ++result.census.alphaAfterWaterDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::CustomGltfAndControlAvatar))
            ++result.census.customGltfAndControlAvatarDraws;
        if (drawFeatures & nativeM3FeatureBit(NativeM3Feature::DeferredSpecularGlareAlpha))
            ++result.census.deferredSpecularGlareDraws;
    }

    if (packet.waterOptics.causticsEnabled)
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::WaterCaustics);
    if (packet.profileKind == NativeCameraProfileKind::ShadowCascade ||
        packet.profileKind == NativeCameraProfileKind::ProjectorShadow ||
        packet.directionalShadowAssetId != 0 ||
        packet.projectorShadowAssetId != 0 ||
        packet.shadowAttenuationFactor < 1.0f)
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ShadowCascadesAndProjectors);
    if (packet.profileKind == NativeCameraProfileKind::ReflectionProbeDefaultFace ||
        packet.profileKind == NativeCameraProfileKind::ReflectionProbeLocalFace ||
        packet.defaultProbeAssetId != 0 ||
        packet.localProbeAssetId != 0 ||
        packet.probeEnvironmentBoost > 0.0f)
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ReflectionProbesNative);
    if (packet.profileKind == NativeCameraProfileKind::ImpostorAtlas)
    {
        result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ImpostorAtlasNative);
    }
    else if (packet.impostorAtlasAssetId != 0)
    {
        for (const auto& draw : packet.basePacket.sceneDraws)
        {
            for (unsigned s = 0; s < draw.material.slotCount; ++s)
            {
                if (draw.material.slots[s].assetId == packet.impostorAtlasAssetId)
                {
                    result.census.observedFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ImpostorAtlasNative);
                    break;
                }
            }
        }
    }

    // Every feature declared in activeFeatureMask must be physically observed (no silent missing draws!)
    for (std::size_t f = 0; f < matrix.size(); ++f)
    {
        const std::uint32_t bit = 1u << static_cast<unsigned>(f);
        if ((packet.activeFeatureMask & bit) != 0u)
        {
            if ((result.census.observedFeatureMask & bit) == 0u)
            {
                result.check = NativeSceneProfileAdmissionCheck::MissingActiveFeatureDraws;
                result.missingOrForbiddenFeatureMask |= bit;
            }
        }
    }

    if (result.missingOrForbiddenFeatureMask != 0u &&
        result.check == NativeSceneProfileAdmissionCheck::Ready)
    {
        result.check = NativeSceneProfileAdmissionCheck::MissingActiveFeatureDraws;
    }

    return result;
}
}
