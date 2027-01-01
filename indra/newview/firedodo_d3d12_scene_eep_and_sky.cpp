// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_eep_and_sky.cpp
 * @brief EEP sky lighting, display/exposure policy snapshot, and EEP proof exchange entrypoints (M4a).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_eep_and_sky_internal.h"
#include "firedodo_display_environment_profile.h"
#include "firedodo_native_display_policy.h"
#include "firedodo_native_exposure_capture.h"
#include "firedodo_color_lut.h"
#include "lldir.h"
#include "llenvironment.h"
#include "llsettingssky.h"
#include "llviewershadermgr.h"
#include "llfloatertools.h"
#include "lltoolmgr.h"
#include "llviewermediafocus.h"
#include "llviewerwindow.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llcriticaldamp.h"
#include "llviewerobject.h"
#include "lldrawable.h"
#include "llface.h"
#include "llviewercontrol.h"
#include "llviewercamera.h"
#include "llframetimer.h"
#include "pipeline.h"
#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

extern bool gSnapshot;
extern bool gCubeSnapshot;
extern bool gSnapshotNoPost;

namespace firedodo_d3d12_scene
{
    bool validNativePbrSkyLightingSurface(const firedodo_native::TerrainLightingParameters& value) noexcept
    {
        // This packet transports raw surface-light inputs, not the private fog
        // fixture contract. MAX_Y=0 and finite debug scales are valid author data.
        if (value.classicMode != 0.f && value.classicMode != 1.f) return false;
        for (const auto* fields : {&value.lightDirection, &value.sunlight, &value.ambient, &value.blueDensity})
            for (float component : *fields) if (!std::isfinite(component)) return false;
        for (float component : {value.cloudShadow, value.hazeDensity, value.densityMultiplier,
                                value.maxY, value.skySunlightScale, value.skyAmbientScale, value.lightNorm[1]})
            if (!std::isfinite(component)) return false;
        return true;
    }

    thread_local FiredodoWorldEepSkyTextureProof* sWorldEepSkyTextureProof = nullptr;
    thread_local FiredodoWorldEepLightingReadProof* sWorldEepLightingReadProof = nullptr;

    struct WorldEepLightingInput
    {
        const FiredodoWorldEepLighting* values;
        FiredodoWorldEepLightingSource source;
    };

    WorldEepLightingInput selectWorldEepLightingInputs(const FiredodoWorldEepLighting* completed,
        const FiredodoWorldEepLighting* publication, U64 revision, bool forceLegacy) noexcept
    {
        using Source = FiredodoWorldEepLightingSource;
        if (forceLegacy) return {nullptr, Source::ForcedLegacy};
        if (completed && completed->isCurrent(revision)) return {completed, Source::CompletedPacket};
        if (!publication) return {nullptr, Source::SettingsFallback};
        return {publication, publication->revision == revision ? Source::PublishedEnvironment : Source::RetainedEnvironment};
    }

    FiredodoWorldEepSkyTextureSource selectWorldEepSkyTextureSource(
        const FiredodoWorldEepLighting* completed, U64 currentRevision, bool forceLegacy) noexcept
    {
        using Source = FiredodoWorldEepSkyTextureSource;
        if (forceLegacy) return Source::ForcedLegacy;
        if (!completed) return Source::AbsentCurrent;
        if (!completed->isCurrent(currentRevision)) return Source::StaleCurrent;
        return Source::Typed;
    }

    bool snapshotNativePbrSkyLighting(firedodo_native::TerrainLightingParameters& output,
                                      const FiredodoWorldEepLighting* completed, WorldEepLightingProof* proof,
                                      U64* typedRevision, FiredodoWorldEepLightingReadProof* readProof) noexcept
    try
    {
        if (!LLEnvironment::instanceExists() || gCubeSnapshot || LLPipeline::sReflectionRender ||
            LLPipeline::sShadowRender || LLPipeline::sRenderingHUDs) return false;
        auto& environment = LLEnvironment::instance();
        const auto* publication = environment.getPublishedSkyLighting();
        const auto revision = environment.getSkyLightingUniformRevision();
        if (readProof)
        {
            const bool forceLegacy = readProof->forceLegacy;
            *readProof = {};
            readProof->forceLegacy = forceLegacy;
            readProof->viewerFrame = LLFrameTimer::getFrameCount();
            readProof->offeredRevision = completed ? completed->revision : 0u;
            readProof->currentRevision = revision;
            readProof->publicationRevision = publication ? publication->revision : 0u;
        }
        const auto sky = environment.getCurrentSky();
        if (!sky) return false;
        firedodo_native::TerrainLightingParameters value;
        using namespace firedodo_display_environment;
        auto* const profile = current;
        using Source = FiredodoWorldEepLightingSource;
        // The original timing and wire-format diagnostics still compare their
        // own reference reader. New scoped observations select their A/B arm.
        const bool forceLegacy = readProof ? readProof->forceLegacy
            : profile && (!completed || !completed->isCurrent(revision));
        const auto input = selectWorldEepLightingInputs(completed, publication, revision, forceLegacy);
        if (readProof) readProof->source = input.source;
        const auto countLegacyLookup = [&](bool found) {
            if (profile)
            {
                ++profile->legacyLookups;
                profile->legacyFields += static_cast<U32>(found);
            }
            if (readProof)
            {
                ++readProof->legacyLookups;
                readProof->legacyFields += static_cast<U32>(found);
            }
        };
        const auto readFloat = [&](S32 index, float& result) {
            bool found = false;
            for (const auto group : {LLGLSLShader::SG_ANY, LLGLSLShader::SG_DEFAULT})
                for (const auto& entry : environment.mSkyUniforms[group].mFloats)
                    if (entry.mUniform == index) { result = entry.mValue; found = true; }
            countLegacyLookup(found);
            return found;
        };
        const auto readInt = [&](S32 index, S32& result) {
            bool found = false;
            for (const auto group : {LLGLSLShader::SG_ANY, LLGLSLShader::SG_DEFAULT})
                for (const auto& entry : environment.mSkyUniforms[group].mIntegers)
                    if (entry.mUniform == index) { result = entry.mValue; found = true; }
            countLegacyLookup(found);
            return found;
        };
        const auto readVector = [&](S32 index, std::array<float, 3>& result) {
            bool found = false;
            for (const auto group : {LLGLSLShader::SG_ANY, LLGLSLShader::SG_DEFAULT})
                for (const auto& entry : environment.mSkyUniforms[group].mVector3s)
                    if (entry.mUniform == index)
                    {
                        std::copy_n(entry.mValue.mV, 3u, result.begin());
                        found = true;
                    }
            countLegacyLookup(found);
            return found;
        };
        static LLCachedControl<bool> hdrEnabled(gSavedSettings, "RenderHDREnabled", true);
        static LLCachedControl<bool> autoAdjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);
        static LLCachedControl<F32> autoAmbScale(gSavedSettings, "RenderSkyAutoAdjustAmbientScale", 0.75f);
        static LLCachedControl<F32> autoBlueDensScale(gSavedSettings, "RenderSkyAutoAdjustBlueDensityScale", 1.f);
        static LLCachedControl<F32> autoSunScale(gSavedSettings, "RenderSkyAutoAdjustSunColorScale", 1.f);
        static LLCachedControl<F32> sunlightScale(gSavedSettings, "RenderSkySunlightScale", 1.5f);
        static LLCachedControl<F32> sunlightHdrScale(gSavedSettings, "RenderHDRSkySunlightScale", 1.5f);
        static LLCachedControl<F32> ambientScale(gSavedSettings, "RenderSkyAmbientScale", 1.5f);

        S32 classic = -1, sunUp = -1;
        const bool useCompleted = input.source == Source::CompletedPacket;
        const auto lookupStart = profile && forceLegacy ? Clock::now() : Clock::time_point{};
        const bool legacyReady = forceLegacy &&
            readInt(LLShaderMgr::CLASSIC_MODE, classic) && (classic == 0 || classic == 1) &&
            readInt(LLShaderMgr::SUN_UP_FACTOR, sunUp) && (sunUp == 0 || sunUp == 1) &&
            readVector(LLShaderMgr::AMBIENT, value.ambient) &&
            readVector(LLShaderMgr::BLUE_DENSITY, value.blueDensity) &&
            readVector(LLShaderMgr::LIGHTNORM, value.lightNorm) &&
            readFloat(LLShaderMgr::CLOUD_SHADOW, value.cloudShadow) &&
            readFloat(LLShaderMgr::HAZE_DENSITY, value.hazeDensity) &&
            readFloat(LLShaderMgr::DENSITY_MULTIPLIER, value.densityMultiplier) &&
            readFloat(LLShaderMgr::MAX_Y, value.maxY) &&
            readFloat(LLShaderMgr::SKY_SUNLIGHT_SCALE, value.skySunlightScale) &&
            readFloat(LLShaderMgr::SKY_AMBIENT_SCALE, value.skyAmbientScale);
        if (input.values)
        {
            const auto& fields = *input.values;
            classic = fields.classicMode;
            sunUp = fields.sunUp;
            value.ambient = fields.ambient;
            value.blueDensity = fields.blueDensity;
            value.lightNorm = fields.lightNorm;
            value.cloudShadow = fields.cloudShadow;
            value.hazeDensity = fields.hazeDensity;
            value.densityMultiplier = fields.densityMultiplier;
            value.maxY = fields.maxY;
            value.skySunlightScale = fields.skySunlightScale;
            value.skyAmbientScale = fields.skyAmbientScale;
        }
        if (profile && forceLegacy)
        {
            profile->lookupNs += elapsedNs(lookupStart);
            profile->legacySkyReads += static_cast<U32>(legacyReady);
        }
        if (!input.values && !legacyReady)
        {
            if (profile) ++profile->fallbacks;
            if (readProof) readProof->source = Source::SettingsFallback;
            const bool legacyAuto = sky->canAutoAdjust() && static_cast<bool>(autoAdjust);
            const float fallbackProbeAmb = sky->getReflectionProbeAmbiance(static_cast<bool>(autoAdjust));
            classic = (sky->canAutoAdjust() && !static_cast<bool>(autoAdjust) && fallbackProbeAmb <= 1e-4f) ? 1 : 0;
            sunUp = environment.getIsSunUp() ? 1 : 0;
            LLColor3 amb(sky->getTotalAmbient());
            LLColor3 bd = sky->getBlueDensity();
            if (sky->getReflectionProbeAmbiance() == 0.f && legacyAuto)
            {
                amb = amb * static_cast<F32>(autoAmbScale);
                bd = bd * static_cast<F32>(autoBlueDensScale);
            }
            std::copy_n(amb.mV, 3u, value.ambient.begin());
            std::copy_n(bd.mV, 3u, value.blueDensity.begin());
            const LLVector4 clampedLn = environment.getClampedLightNorm();
            std::copy_n(clampedLn.mV, 3u, value.lightNorm.begin());
            value.cloudShadow = sky->getCloudShadow();
            value.hazeDensity = sky->getHazeDensity();
            value.densityMultiplier = sky->getDensityMultiplier();
            value.maxY = sky->getMaxY();
            value.skySunlightScale = static_cast<bool>(hdrEnabled)
                ? static_cast<float>(sunlightHdrScale)
                : static_cast<float>(sunlightScale);
            value.skyAmbientScale = static_cast<float>(ambientScale);
        }
        if (proof)
        {
            proof->revision = revision;
            proof->supplied = completed != nullptr;
            proof->offered = completed ? completed->revision : 0u;
            proof->typed = useCompleted;
            proof->legacyReady = legacyReady;
        }
        if (proof || readProof)
        {
            const auto words = worldEepLightingWords<17>(classic, sunUp, value.ambient, value.blueDensity, value.lightNorm,
                value.cloudShadow, value.hazeDensity, value.densityMultiplier, value.maxY,
                value.skySunlightScale, value.skyAmbientScale);
            if (proof) proof->beforePolicy = words;
            if (readProof) readProof->input = words;
        }
        value.classicMode = static_cast<float>(classic);

        // The CPU policy is the ordinary setupHWLights + bindDeferredShader policy.
        // Classic syncLightState overrides the active color with this same HW color.
        LLColor4 sun, moon;
        sun.setVec(sky->getSunlightColor());
        moon.setVec(sky->getMoonlightColor());
        F32 max_color = llmax(sun.mV[0], sun.mV[1], sun.mV[2]);
        if (max_color > 1.f) sun *= 1.f / max_color;
        sun.clamp();
        max_color = llmax(moon.mV[0], moon.mV[1], moon.mV[2]);
        if (max_color > 1.f) moon *= 1.f / max_color;
        moon.clamp();
        LLVector3 direction = sunUp == 1 ? environment.getSunDirection() : environment.getMoonDirection();
        if (!environment.getIsSunUp() && !environment.getIsMoonUp())
        {
            sun.setVec(LLColor4(0.f, 0.f, 0.f, 1.f));
            moon.setVec(LLColor4(0.f, 0.f, 0.f, 1.f));
            direction = LLVector3(0.f, 1.f, 0.f);
        }
        if (autoAdjust && sky->canAutoAdjust()) sun *= autoSunScale;
        const LLColor4 selected = sunUp == 1 ? sun : moon;
        std::copy_n(selected.mV, 3u, value.sunlight.begin());
        std::copy_n(direction.mV, 3u, value.lightDirection.begin());
        if (classic == 1)
        {
            const LLColor4 ambient = sky->getTotalAmbient();
            std::copy_n(ambient.mV, 3u, value.ambient.begin());
        }
        // lightNorm is a separate WindLight-space value: preserve its clamped Y
        // without normalizing. The world-space light and normal share their basis.
        if (!validNativePbrSkyLightingSurface(value)) return false;
        if (typedRevision && useCompleted) *typedRevision = completed->revision;
        output = value;
        return true;
    }
    catch (const std::bad_alloc&)
    {
        // Lazy settings caches and sky getters can allocate. Keep this output
        // unchanged so the caller publishes only an explicit not-ready packet.
        return false;
    }

bool snapshotNativeDisplayAndExposurePolicy(
    firedodo_d3d12_cutover::CutoverDisplayAndExposurePolicy& output) noexcept
{
    try
    {
        const LLSettingsSky::ptr_t sky = LLEnvironment::instance().getCurrentSky();
        if (!sky) return false;

        static LLCachedControl<bool> shouldAutoAdjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);
        static LLCachedControl<bool> hdrEnabled(gSavedSettings, "RenderHDREnabled", true);
        static LLCachedControl<bool> disablePostProcessing(gSavedSettings, "RenderDisablePostProcessing", false);
        static LLCachedControl<F32> renderExposure(gSavedSettings, "RenderExposure", 1.0f);
        static LLCachedControl<U32> renderTonemapType(gSavedSettings, "RenderTonemapType", 1u);
        static LLCachedControl<bool> dynamicExposureEnabled(gSavedSettings, "RenderDynamicExposureEnabled", true);
        static LLCachedControl<bool> useExposureSkySettings(gSavedSettings, "RenderUseExposureSkySettings", false);
        static LLCachedControl<F32> dynamicExposureCoefficient(gSavedSettings, "RenderDynamicExposureCoefficient", 0.5f);
        static LLCachedControl<F32> diffuseLuminanceScale(gSavedSettings, "RenderDiffuseLuminanceScale", 0.5f);
        static LLCachedControl<F32> dynamicExposureSpeedError(gSavedSettings, "RenderDynamicExposureSpeedError", 0.1f);
        static LLCachedControl<F32> dynamicExposureSpeedTarget(gSavedSettings, "RenderDynamicExposureSpeedTarget", 2.0f);
        static LLCachedControl<bool> cinematicEyeAdaptation(gSavedSettings, "RenderCinematicEyeAdaptation", false);
        static LLCachedControl<bool> renderSnapshotNoPostCtrl(gSavedSettings, "RenderSnapshotNoPost", false);
        static LLCachedControl<U32> renderFsaaTypeCtrl(gSavedSettings, "RenderFSAAType", 0u);

        const bool autoAdjust = shouldAutoAdjust();
        const float probeAmbiance = sky->getReflectionProbeAmbiance(autoAdjust);
        const bool skyClassicMode = sky->canAutoAdjust() && !autoAdjust;
        firedodo_native::NativeDisplayPolicyInput displayInput{};
        // Native D3D12 SM 5.0+ always owns HDR shader capability; do not gate on OpenGL version.
        displayInput.hdr = static_cast<bool>(hdrEnabled);
        // Unify display transfer with world classicMode: PBR-era skies with probeAmbiance == 0 (or
        // DayTransition blends) still shade linear HDR PBR lighting and must stay on the HDR
        // tonemapper rather than dropping into un-tonemapped legacy gamma (gTransfer = 1).
        displayInput.legacy = skyClassicMode && (probeAmbiance <= 1e-4f);
        const bool snapshotNoPostActive =
            gSnapshotNoPost || (gSnapshot && static_cast<bool>(renderSnapshotNoPostCtrl));
        const bool postTurnedOff = snapshotNoPostActive ||
            (static_cast<bool>(disablePostProcessing) && gFloaterTools && gFloaterTools->isAvailable());
        displayInput.noPost = postTurnedOff || displayInput.legacy;
        displayInput.gamma = llclamp(sky->getGamma(), 0.01f, 8.0f);
        displayInput.manualExposure = renderExposure;
        displayInput.tonemapMix = llclamp(sky->getTonemapMix(autoAdjust), 0.0f, 1.0f);
        const U32 rawTonemapType = renderTonemapType;
        displayInput.tonemapType = (rawTonemapType <= 2u) ? rawTonemapType : 1u;

        firedodo_native::NativeDisplayPolicy displayPolicy{};
        if (!firedodo_native::selectNativeDisplayPolicy(displayInput, displayPolicy))
        {
            return false;
        }

        firedodo_d3d12_cutover::CutoverDisplayAndExposurePolicy candidate{};
        candidate.transfer = displayPolicy.transfer;
        candidate.hdr = displayInput.hdr;
        candidate.legacy = displayInput.legacy;
        // Legacy skies use transfer==1 (legacy gamma, skipping HDR tonemapping, dynamic exposure,
        // and color grading/LUT) without turning off AA, CAS sharpness, bloom, DoF, GTAO, or lens FX.
        candidate.noPost = postTurnedOff;
        candidate.legacyGamma = displayPolicy.gamma;
        candidate.manualExposure = displayPolicy.manualExposure;
        candidate.tonemapMix = displayPolicy.tonemapMix;
        candidate.dynamicExposureEnabled = static_cast<bool>(dynamicExposureEnabled);
        candidate.useSkySettings = static_cast<bool>(useExposureSkySettings);
        candidate.cinematicEyeAdaptation = static_cast<bool>(cinematicEyeAdaptation);

        const float rawCoeff = dynamicExposureCoefficient;
        const float rawDiffLum = diffuseLuminanceScale;
        firedodo_native::NativeExposureCaptureInput expInput{};
        expInput.dynamicEnabled = candidate.dynamicExposureEnabled;
        expInput.useSkySettings = candidate.useSkySettings;
        expInput.coefficient = (std::isfinite(rawCoeff) && rawCoeff > 0.0f) ? rawCoeff : 0.5f;
        expInput.diffuseLuminanceScale = (std::isfinite(rawDiffLum) && rawDiffLum >= 0.0f) ? rawDiffLum : 0.5f;
        expInput.probeAmbiance = std::isfinite(probeAmbiance) ? probeAmbiance : 0.0f;
        expInput.skyGamma = displayInput.gamma;
        expInput.hdrOffset = sky->getHDROffset(autoAdjust);
        expInput.hdrMin = sky->getHDRMin(autoAdjust);
        expInput.hdrMax = sky->getHDRMax(autoAdjust);

        firedodo_native::ExposureParameters expParams{};
        if (firedodo_native::captureNativeExposureParameters(expInput, expParams))
        {
            candidate.exposureCoefficient = expParams.coefficient;
            candidate.exposureMin = expParams.exposureMin;
            candidate.exposureMax = expParams.exposureMax;
            candidate.diffuseLuminanceScale = expParams.diffuseLuminanceScale;
        }
        else
        {
            candidate.exposureCoefficient = 0.5f;
            candidate.exposureMin = 1.0f;
            candidate.exposureMax = 1.0f;
            candidate.diffuseLuminanceScale = 0.5f;
        }

        const float rawSpeedErr = dynamicExposureSpeedError;
        const float rawSpeedTgt = dynamicExposureSpeedTarget;
        candidate.speedError = (std::isfinite(rawSpeedErr) && rawSpeedErr > 1e-5f && rawSpeedErr < 0.999f)
            ? rawSpeedErr : 0.1f;
        candidate.speedTarget = (std::isfinite(rawSpeedTgt) && rawSpeedTgt > 1e-4f)
            ? rawSpeedTgt : 2.0f;
        const float rawDt = gFrameIntervalSeconds.value();
        candidate.frameDeltaSeconds = std::isfinite(rawDt)
            ? std::clamp(rawDt, 0.0001f, 0.1f)
            : (1.0f / 60.0f);

        static LLCachedControl<bool> renderGlowCtrl(gSavedSettings, "RenderGlow", true);
        static LLCachedControl<F32> renderGlowStrengthCtrl(gSavedSettings, "RenderGlowStrength", 0.325f);
        static LLCachedControl<F32> renderGlowMinLumCtrl(gSavedSettings, "RenderGlowMinLuminance", 1.25f);
        static LLCachedControl<S32> renderGlowIterationsCtrl(gSavedSettings, "RenderGlowIterations", 2);
        static LLCachedControl<LLVector3> renderGlowLumWeightsCtrl(
            gSavedSettings, "RenderGlowLumWeights", LLVector3(0.2126f, 0.7152f, 0.0722f));
        const bool glowSettingOn = static_cast<bool>(renderGlowCtrl) && LLPipeline::sRenderGlow;
        const LLVector3 lumW = renderGlowLumWeightsCtrl();
        const float lumWeightSum = (std::isfinite(lumW.mV[0]) && std::isfinite(lumW.mV[1]) && std::isfinite(lumW.mV[2]))
            ? std::clamp(lumW.mV[0] + lumW.mV[1] + lumW.mV[2], 0.25f, 2.0f)
            : 1.0f;
        const float rawGlowStrength = static_cast<float>(renderGlowStrengthCtrl);
        const float rawMinLum = static_cast<float>(renderGlowMinLumCtrl);
        const S32 rawGlowIter = static_cast<S32>(renderGlowIterationsCtrl);
        candidate.bloomEnabled = !candidate.noPost && glowSettingOn && (rawGlowStrength > 0.001f);
        candidate.bloomIntensity = candidate.bloomEnabled
            ? std::clamp(rawGlowStrength * 0.28f * lumWeightSum, 0.01f, 1.50f)
            : 0.0f;
        // Direct 1:1 post-exposure linear HDR luminance threshold matching the Preferences slider & tooltip
        // (no hidden multiplier so 1.25 triggers bloom at 1.25 linear luminance, letting neon signs &
        // emissive fixtures glow while keeping ordinary diffuse daylight surfaces un-bloomed).
        candidate.bloomThreshold = std::isfinite(rawMinLum)
            ? std::clamp(rawMinLum, 0.25f, 4.0f)
            : 1.25f;
        candidate.bloomKnee = 0.18f;
        // Map RenderGlowIterations (0..3) cleanly across all 4 distinct bloom pyramid widths (2..5 mips)
        // so Width 0=tight (2 mips), 1=medium (3 mips), 2=wide (4 mips), 3=extra wide (5 mips).
        candidate.bloomIterations = static_cast<U32>(std::clamp<S32>(rawGlowIter + 2, 2, 5));

        // Wave C (5.1B): RenderFSAAType (0=Off, 1=FXAA, 2=SMAA; 3=DLSS).
        // When DLSS is selected (3) but unavailable (AMD/Intel/GTX or optional BYO-DLLs not installed),
        // automatically fall back to SMAA (2) so users still get anti-aliasing out of the box.
        const U32 rawFsaaType = static_cast<U32>(renderFsaaTypeCtrl);
        if (rawFsaaType == 1u || rawFsaaType == 2u)
        {
            candidate.fsaaMode = rawFsaaType;
        }
        else if (rawFsaaType == 3u)
        {
            const auto* bridge = FiredodoRenderBridge::getExistingInstance();
            const bool dlssAvailable = bridge && bridge->isDLSSSupported();
            const U32 rawDlssMode = gSavedSettings.controlExists("RenderDLSSMode")
                ? gSavedSettings.getU32("RenderDLSSMode")
                : 0u;
            candidate.fsaaMode = (dlssAvailable && rawDlssMode > 0u) ? 0u : 2u;
        }
        else
        {
            candidate.fsaaMode = 0u;
        }
        static LLCachedControl<F32> renderCasSharpnessCtrl(gSavedSettings, "RenderCASSharpness", 0.0f);
        const float rawCasSharpness = renderCasSharpnessCtrl();
        candidate.casSharpness = std::isfinite(rawCasSharpness)
            ? std::clamp(rawCasSharpness, 0.0f, 1.0f)
            : 0.0f;

        // R152: Optional camera look profile + vignette / film grain (SL-Faithful default = 0)
        static LLCachedControl<U32> renderLookProfileCtrl(gSavedSettings, "RenderLookProfile", 0u);
        static LLCachedControl<F32> renderLookVignetteCtrl(gSavedSettings, "RenderLookVignette", 0.0f);
        static LLCachedControl<F32> renderLookFilmGrainCtrl(gSavedSettings, "RenderLookFilmGrain", 0.0f);
        const U32 rawLookProfile = static_cast<U32>(renderLookProfileCtrl);
        candidate.lookProfile = (rawLookProfile <= 3u) ? rawLookProfile : 0u;
        const bool isTiledSnapshot =
            gSnapshot && LLViewerCamera::instanceExists() && LLViewerCamera::instance().getZoomFactor() > 1.0f;
        const float rawLookVignette = static_cast<float>(renderLookVignetteCtrl);
        candidate.lookVignette = (!isTiledSnapshot && std::isfinite(rawLookVignette))
            ? std::clamp(rawLookVignette, 0.0f, 1.0f)
            : 0.0f;
        const float rawLookFilmGrain = static_cast<float>(renderLookFilmGrainCtrl);
        candidate.lookFilmGrain = std::isfinite(rawLookFilmGrain)
            ? std::clamp(rawLookFilmGrain, 0.0f, 1.0f)
            : 0.0f;
        candidate.lookFrameIndex = static_cast<U32>(gFrameCount & 0xFFFFFFFFu);

        // Fas 3: 3D LUT (.cube) + linear HDR color grading snapshot (off/neutral by default)
        {
            static LLCachedControl<std::string> renderColorLutNameCtrl(gSavedSettings, "RenderColorLutName", std::string());
            static LLCachedControl<F32> renderColorLutStrengthCtrl(gSavedSettings, "RenderColorLutStrength", 1.0f);
            static LLCachedControl<F32> renderColorGradeTempCtrl(gSavedSettings, "RenderColorGradeTemperature", 0.0f);
            static LLCachedControl<F32> renderColorGradeTintCtrl(gSavedSettings, "RenderColorGradeTint", 0.0f);
            static LLCachedControl<F32> renderColorGradeContrastCtrl(gSavedSettings, "RenderColorGradeContrast", 1.0f);
            static LLCachedControl<F32> renderColorGradeSatCtrl(gSavedSettings, "RenderColorGradeSaturation", 1.0f);
            static LLCachedControl<F32> renderColorGradeVibCtrl(gSavedSettings, "RenderColorGradeVibrance", 0.0f);

            const bool gradeBlocked = postTurnedOff || gCubeSnapshot;
            const std::string appLutsDir = gDirUtilp
                ? gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "luts")
                : std::string();
            const std::string userLutsDir = gDirUtilp
                ? gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "luts")
                : std::string();
            firedodo_color_lut::updateAndPublishColorGradeSnapshot(
                gradeBlocked ? std::string_view() : std::string_view(renderColorLutNameCtrl()),
                appLutsDir,
                userLutsDir,
                gradeBlocked ? 0.0f : static_cast<float>(renderColorLutStrengthCtrl),
                gradeBlocked ? 0.0f : static_cast<float>(renderColorGradeTempCtrl),
                gradeBlocked ? 0.0f : static_cast<float>(renderColorGradeTintCtrl),
                gradeBlocked ? 1.0f : static_cast<float>(renderColorGradeContrastCtrl),
                gradeBlocked ? 1.0f : static_cast<float>(renderColorGradeSatCtrl),
                gradeBlocked ? 0.0f : static_cast<float>(renderColorGradeVibCtrl));
        }

        static LLCachedControl<F32> renderLocalExposureCtrl(gSavedSettings, "RenderLocalExposure", 50.0f);
        const float rawLocalExposure = static_cast<float>(renderLocalExposureCtrl);
        candidate.localExposure = (!postTurnedOff && !gCubeSnapshot && std::isfinite(rawLocalExposure))
            ? std::clamp(rawLocalExposure * 0.01f, 0.0f, 1.0f)
            : 0.0f;
        if (isTiledSnapshot)
        {
            // The tiles are counted from the lower left corner and the picture from the upper left one.
            const float zoom = LLViewerCamera::instance().getZoomFactor();
            const S32 across = llceil(zoom);
            const S32 tile = llmax<S32>(LLViewerCamera::instance().getZoomSubRegion(), 0);
            candidate.localExposurePart[0] = static_cast<float>(tile % across) / zoom;
            candidate.localExposurePart[1] = (zoom - 1.0f - static_cast<float>(tile / across)) / zoom;
            candidate.localExposurePart[2] = 1.0f / zoom;
        }

        // Wave C (4.3B): Phototools Depth-of-Field camera parameters & focus tracking
        const bool inBuildSkipDof =
            !LLPipeline::RenderDepthOfFieldInEditMode &&
            LLToolMgr::instanceExists() &&
            LLToolMgr::getInstance()->inBuildMode();
        candidate.dofEnabled =
            !candidate.noPost &&
            !gCubeSnapshot &&
            LLPipeline::RenderDepthOfField &&
            !LLPipeline::FreezeTime &&
            !inBuildSkipDof;
        static const bool sHasAltDofFNum = gSavedSettings.controlExists("RenderDepthOfFieldFNumber");
        static const bool sHasAltDofFocalLen = gSavedSettings.controlExists("RenderDepthOfFieldFocalLength");
        static const bool sHasAltDofMaxCoC = gSavedSettings.controlExists("RenderDepthOfFieldMaxCoC");
        const float rawDofFNum = sHasAltDofFNum
            ? gSavedSettings.getF32("RenderDepthOfFieldFNumber")
            : LLPipeline::CameraFNumber;
        const float rawDofFocalMm = sHasAltDofFocalLen
            ? gSavedSettings.getF32("RenderDepthOfFieldFocalLength")
            : LLPipeline::CameraFocalLength;
        const float rawDofMaxCoC = sHasAltDofMaxCoC
            ? gSavedSettings.getF32("RenderDepthOfFieldMaxCoC")
            : LLPipeline::CameraMaxCoF;
        candidate.dofFNumber = (std::isfinite(rawDofFNum) && rawDofFNum > 0.05f)
            ? std::clamp(rawDofFNum, 0.5f, 128.0f)
            : 9.0f;
        candidate.dofFocalLengthMm = (std::isfinite(rawDofFocalMm) && rawDofFocalMm > 0.1f)
            ? std::clamp(rawDofFocalMm, 1.0f, 1000.0f)
            : 50.0f;
        candidate.dofMaxCoCPixels = (std::isfinite(rawDofMaxCoC) && rawDofMaxCoC >= 0.0f)
            ? std::clamp(rawDofMaxCoC, 0.0f, 64.0f)
            : 12.0f;
        if (LLViewerCamera* dofCam = LLViewerCamera::getInstance())
        {
            static thread_local float sSmoothedFocusDist = 10.0f;
            static thread_local bool sHasSmoothedFocusDist = false;
            if (!LLPipeline::FSFocusPointLocked || !sHasSmoothedFocusDist)
            {
                LLVector3 focusAgent(0.0f, 0.0f, 0.0f);
                if (LLViewerMediaFocus::instanceExists())
                {
                    LLViewerObject* mediaObj = LLViewerMediaFocus::getInstance()->getFocusedObject();
                    if (mediaObj && mediaObj->mDrawable.notNull() && mediaObj->isSelected())
                    {
                        const S32 faceIdx = LLViewerMediaFocus::getInstance()->getFocusedFace();
                        if (faceIdx >= 0 && faceIdx < mediaObj->mDrawable->getNumFaces())
                        {
                            if (LLFace* mediaFace = mediaObj->mDrawable->getFace(faceIdx))
                            {
                                focusAgent = mediaFace->getPositionAgent();
                            }
                        }
                    }
                }
                if (focusAgent.isExactlyZero())
                {
                    if (LLPipeline::FSFocusPointFollowsPointer)
                    {
                        focusAgent.set(gDebugRaycastIntersection.getF32ptr());
                    }
                    else
                    {
                        focusAgent = gAgent.getPosAgentFromGlobal(gAgentCamera.getFocusGlobal());
                    }
                }
                const LLVector3 camPos = dofCam->getOrigin();
                const LLVector3 camAt = dofCam->getAtAxis();
                float rawFocusDist = !focusAgent.isExactlyZero()
                    ? ((focusAgent - camPos) * camAt)
                    : 0.0f;
                if (!std::isfinite(rawFocusDist) || rawFocusDist <= 0.05f)
                {
                    rawFocusDist = (dofCam->getPointOfInterest() - camPos) * camAt;
                }
                if (!std::isfinite(rawFocusDist) || rawFocusDist <= 0.05f)
                {
                    rawFocusDist = !focusAgent.isExactlyZero() ? (focusAgent - camPos).length() : 16.0f;
                }
                rawFocusDist = std::isfinite(rawFocusDist) ? std::clamp(rawFocusDist, 0.1f, 1000.0f) : 10.0f;
                if (!sHasSmoothedFocusDist || gSnapshot || LLPipeline::CameraFocusTransitionTime <= 0.01f)
                {
                    sSmoothedFocusDist = rawFocusDist;
                    sHasSmoothedFocusDist = true;
                }
                else if (!LLPipeline::FSFocusPointLocked)
                {
                    const float interp = std::clamp(
                        static_cast<float>(LLCriticalDamp::getInterpolant(LLPipeline::CameraFocusTransitionTime)),
                        0.0f,
                        1.0f);
                    sSmoothedFocusDist = sSmoothedFocusDist + (rawFocusDist - sSmoothedFocusDist) * interp;
                }
            }
            candidate.dofFocusDistance = std::isfinite(sSmoothedFocusDist)
                ? std::clamp(sSmoothedFocusDist, 0.1f, 1000.0f)
                : 10.0f;
            const float rawCamFov = dofCam->getView();
            candidate.dofFovRadians = std::isfinite(rawCamFov)
                ? std::clamp(rawCamFov, 0.05f, 3.05f)
                : 1.04719755f;
        }

        output = candidate;
        return true;
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
}

    FiredodoWorldEepSkyTextureProof* firedodoSceneGetWorldEepSkyTextureProof() noexcept
    {
        return sWorldEepSkyTextureProof;
    }

    FiredodoWorldEepLightingReadProof* firedodoSceneGetWorldEepLightingReadProof() noexcept
    {
        return sWorldEepLightingReadProof;
    }
} // namespace firedodo_d3d12_scene

using namespace firedodo_d3d12_scene;

FiredodoWorldEepSkyTextureProof* firedodoExchangeWorldEepSkyTextureProofForTest(
    FiredodoWorldEepSkyTextureProof* proof) noexcept
{
    return std::exchange(sWorldEepSkyTextureProof, proof);
}

FiredodoWorldEepLightingReadProof* firedodoExchangeWorldEepLightingReadProofForTest(
    FiredodoWorldEepLightingReadProof* proof) noexcept
{
    return std::exchange(sWorldEepLightingReadProof, proof);
}

