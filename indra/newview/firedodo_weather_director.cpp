/**
 * @file firedodo_weather_director.cpp
 * @brief Local client-side Weather Director implementation and viewer settings bridge.
 */

#ifndef FIREDODO_WEATHER_STANDALONE
#include "llviewerprecompiledheaders.h"
#include "llviewercontrol.h"
#endif

#include "firedodo_weather_director.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace firedodo_weather
{
    namespace
    {
        inline float clamp01(float v) noexcept
        {
            return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
        }

        inline float sanitizeRange(float v, float lo, float hi, float fallback) noexcept
        {
            return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
        }

        inline float smoothstep01(float edge0, float edge1, float x) noexcept
        {
            if (edge1 <= edge0)
            {
                return (x >= edge1) ? 1.0f : 0.0f;
            }
            const float t = clamp01((x - edge0) / (edge1 - edge0));
            return t * t * (3.0f - 2.0f * t);
        }

        inline float approachLinear(float cur, float target, float maxDelta) noexcept
        {
            if (maxDelta <= 0.0f)
            {
                return cur;
            }
            const float diff = target - cur;
            if (std::fabs(diff) <= maxDelta)
            {
                return target;
            }
            return cur + ((diff > 0.0f) ? maxDelta : -maxDelta);
        }

        // Datadriven weather preset table matching doc/firedodo_vadersystem_plan_2026-12-12.md (Section 2).
        constexpr std::array<WeatherPresetParams, static_cast<std::size_t>(WeatherPresetId::Count)> kWeatherPresets = {{
            // Clear
            {WeatherPresetId::Clear, "clear", "Clear",
             0.10f, 0.00f, 1.0f, 0.05f, 0.00f, 0.75f, 0.00f, 0.00f, 0.0f, 24.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.00f, 0.00f},
            // Partly Cloudy
            {WeatherPresetId::PartlyCloudy, "partly_cloudy", "Partly Cloudy",
             0.45f, 0.10f, 2.5f, 0.15f, 0.00f, 0.75f, 0.00f, 0.00f, 1200.0f, 40.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.15f, 0.06f},
            // Overcast
            {WeatherPresetId::Overcast, "overcast", "Overcast",
             0.90f, 0.38f, 3.5f, 0.20f, 0.00f, 0.75f, 0.00f, 0.00f, 420.0f, 48.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.52f, 0.18f},
            // Morning Fog
            {WeatherPresetId::Fog, "fog", "Morning Fog",
             0.65f, 0.22f, 0.5f, 0.05f, 0.00f, 0.75f, 0.00f, 0.00f, 75.0f, 14.0f, 2.0f, 0.25f, 0.00f, 0.00f, 0.34f, 0.14f},
            // Drizzle
            {WeatherPresetId::Drizzle, "drizzle", "Drizzle",
             0.80f, 0.42f, 2.0f, 0.15f, 0.25f, 0.65f, 0.00f, 0.00f, 260.0f, 44.0f, 2.0f, 0.45f, 0.00f, 0.00f, 0.48f, 0.16f},
            // Rain
            {WeatherPresetId::Rain, "rain", "Rain",
             0.95f, 0.58f, 5.0f, 0.35f, 0.65f, 1.00f, 0.00f, 0.00f, 165.0f, 56.0f, 2.0f, 0.85f, 0.00f, 0.00f, 0.68f, 0.20f},
            // Storm
            {WeatherPresetId::Storm, "storm", "Storm",
             1.00f, 0.78f, 14.0f, 0.80f, 1.00f, 1.35f, 0.00f, 0.00f, 95.0f, 68.0f, 2.0f, 1.00f, 0.00f, 0.85f, 0.82f, 0.16f},
            // Sleet
            {WeatherPresetId::Sleet, "sleet", "Sleet",
             0.95f, 0.55f, 7.0f, 0.45f, 0.40f, 0.90f, 0.35f, 0.45f, 140.0f, 50.0f, 2.0f, 0.75f, 0.25f, 0.00f, 0.65f, 0.18f},
            // Light Snow
            {WeatherPresetId::LightSnow, "light_snow", "Light Snow",
             0.80f, 0.25f, 1.5f, 0.15f, 0.00f, 0.75f, 0.28f, 0.80f, 360.0f, 45.0f, 2.0f, 0.00f, 0.25f, 0.00f, 0.40f, 0.22f},
            // Heavy Snow
            {WeatherPresetId::HeavySnow, "heavy_snow", "Heavy Snow",
             0.98f, 0.38f, 4.5f, 0.35f, 0.00f, 0.75f, 0.75f, 0.65f, 125.0f, 52.0f, 2.0f, 0.00f, 0.85f, 0.00f, 0.62f, 0.25f},
            // Blizzard
            {WeatherPresetId::Blizzard, "blizzard", "Blizzard",
             1.00f, 0.52f, 16.0f, 0.90f, 0.00f, 0.75f, 1.00f, 0.95f, 55.0f, 40.0f, 2.0f, 0.00f, 1.00f, 0.10f, 0.76f, 0.20f},
            // Thunderstorm (heavy storm clouds, frequent close lightning & rolling thunder, heavy rain, strong gusts)
            {WeatherPresetId::Thunderstorm, "thunderstorm", "Thunderstorm",
             1.00f, 0.86f, 15.0f, 0.85f, 1.00f, 1.45f, 0.00f, 0.00f, 85.0f, 72.0f, 2.0f, 1.00f, 0.00f, 1.00f, 0.88f, 0.14f},
        }};

        std::mutex gGlobalWeatherSnapshotMutex;
        FiredodoWeatherFrameSnapshot gGlobalWeatherSnapshot{};
        WeatherDirector gGlobalWeatherDirector{};
    } // namespace

    bool FiredodoWeatherFrameSnapshot::valid() const noexcept
    {
        auto finiteRange = [](float v, float lo, float hi) noexcept {
            return std::isfinite(v) && v >= lo && v <= hi;
        };
        return finiteRange(phaseProgress, 0.0f, 1.0f) &&
               std::isfinite(weatherTimeSec) &&
               finiteRange(enhancedEepStrength, 0.0f, 2.0f) &&
               finiteRange(waterWaveStrength, 0.0f, 2.0f) &&
               finiteRange(sunlightScale, 0.05f, 2.0f) &&
               finiteRange(ambientScale, 0.1f, 3.0f) &&
               finiteRange(cloudCoverage, 0.0f, 1.0f) &&
               finiteRange(cloudDarkness, 0.0f, 1.0f) &&
               finiteRange(cloudBlendWeight, 0.0f, 1.0f) &&
               finiteRange(fogExtinction, 0.0f, 1.0f) &&
               std::isfinite(fogBaseZ) &&
               finiteRange(fogScaleHeight, 0.5f, 2000.0f) &&
               finiteRange(fogFarMaxDist, 16.0f, 4096.0f) &&
               finiteRange(rainIntensity, 0.0f, 1.0f) &&
               finiteRange(rainDropSize, 0.2f, 3.0f) &&
               finiteRange(snowIntensity, 0.0f, 1.0f) &&
               finiteRange(snowSwirl, 0.0f, 1.0f) &&
               finiteRange(wetness, 0.0f, 1.0f) &&
               finiteRange(snowCover, 0.0f, 1.0f) &&
               std::isfinite(windXY[0]) && std::isfinite(windXY[1]) &&
               finiteRange(windGustiness, 0.0f, 1.0f) &&
               finiteRange(fogBankExtinction, 0.0f, 1.0f) &&
               finiteRange(fogBankFadeM, 0.1f, 500.0f) &&
               finiteRange(fogBankScaleHeight, 0.5f, 2000.0f) &&
               finiteRange(coastalFrontHalfWidth, 2.0f, 1000.0f);
    }

    float FiredodoWeatherFrameSnapshot::evalCoastalFrontWeightAtXY(float worldX, float worldY) const noexcept
    {
        if (!coastalFrontActive)
        {
            return 1.0f;
        }
        const float dx = worldX - coastalFrontOriginXY[0];
        const float dy = worldY - coastalFrontOriginXY[1];
        const float proj = dx * coastalFrontDirXY[0] + dy * coastalFrontDirXY[1];
        const float signedDistFromCenter = std::fabs(proj - coastalFrontPosAlongDir);
        const float halfW = std::max(coastalFrontHalfWidth, 4.0f);
        const float edgeSoft = std::max(halfW * 0.35f, 6.0f);
        return 1.0f - smoothstep01(std::max(halfW - edgeSoft, 0.0f), halfW + edgeSoft, signedDistFromCenter);
    }

    float FiredodoWeatherFrameSnapshot::evalCoastalFrontSurfaceWakeAtXY(float worldX, float worldY) const noexcept
    {
        if (!coastalFrontActive)
        {
            return 1.0f;
        }
        const float dx = worldX - coastalFrontOriginXY[0];
        const float dy = worldY - coastalFrontOriginXY[1];
        const float proj = dx * coastalFrontDirXY[0] + dy * coastalFrontDirXY[1];
        const float halfW = std::max(coastalFrontHalfWidth, 4.0f);
        // Leading edge sits at frontPos + halfW; surface ramps wet across the squall band,
        // then dries slowly over a trailing wake of ~2.4x halfWidth behind the squall.
        const float leadEdge = coastalFrontPosAlongDir + halfW;
        const float behindLead = leadEdge - proj;
        if (behindLead <= 0.0f)
        {
            return 0.0f;
        }
        const float rampInLen = std::max(halfW * 0.75f, 8.0f);
        const float smoothIn = smoothstep01(0.0f, rampInLen, behindLead);
        const float trailStart = halfW * 2.0f;
        if (behindLead <= trailStart)
        {
            return smoothIn;
        }
        const float wakeLen = std::max(halfW * 2.4f, 90.0f);
        const float smoothDry = 1.0f - smoothstep01(trailStart, trailStart + wakeLen, behindLead);
        return smoothIn * smoothDry;
    }

    const WeatherPresetParams& getWeatherPresetParams(WeatherPresetId id) noexcept
    {
        const std::size_t idx = static_cast<std::size_t>(id);
        if (idx >= kWeatherPresets.size())
        {
            return kWeatherPresets[0];
        }
        return kWeatherPresets[idx];
    }

    WeatherPresetId parseWeatherPresetKey(std::string_view key) noexcept
    {
        for (const auto& p : kWeatherPresets)
        {
            if (key == p.key)
            {
                return p.id;
            }
        }
        return WeatherPresetId::Clear;
    }

    const char* weatherPresetKey(WeatherPresetId id) noexcept
    {
        return getWeatherPresetParams(id).key;
    }

    WeatherClimateProfile parseWeatherClimateProfileKey(std::string_view key) noexcept
    {
        if (key == "nordic_coast")  return WeatherClimateProfile::NordicCoast;
        if (key == "temperate")     return WeatherClimateProfile::Temperate;
        if (key == "alpine_winter") return WeatherClimateProfile::AlpineWinter;
        return WeatherClimateProfile::Manual;
    }

    const char* weatherClimateProfileKey(WeatherClimateProfile id) noexcept
    {
        switch (id)
        {
            case WeatherClimateProfile::NordicCoast:  return "nordic_coast";
            case WeatherClimateProfile::Temperate:    return "temperate";
            case WeatherClimateProfile::AlpineWinter: return "alpine_winter";
            case WeatherClimateProfile::Manual:
            default:                                  return "manual";
        }
    }

    const char* weatherPhaseDisplayName(WeatherPhase phase) noexcept
    {
        switch (phase)
        {
            case WeatherPhase::Clear:         return "Clear";
            case WeatherPhase::Gathering:     return "Gathering";
            case WeatherPhase::Precipitation: return "Precipitation";
            case WeatherPhase::Storm:         return "Storm";
            case WeatherPhase::Clearing:      return "Clearing";
            case WeatherPhase::Drying:        return "Drying";
            default:                          return "Clear";
        }
    }

    float visibilityMetersToExtinction(float visibilityM) noexcept
    {
        if (!std::isfinite(visibilityM) || visibilityM <= 0.0f || visibilityM >= 5000.0f)
        {
            return 0.0f;
        }
        // Koschmieder 2% contrast threshold: -ln(0.02) ~= 3.912023
        const float clampedVis = std::clamp(visibilityM, 8.0f, 5000.0f);
        return std::clamp(3.912023f / clampedVis, 0.0f, 0.5f);
    }

    void applyWeatherToEepLighting(
        const FiredodoWeatherFrameSnapshot& snap,
        EepLightingBlendValues& ioLighting) noexcept
    {
        if (!snap.active)
        {
            return;
        }

        const float sunScale = sanitizeRange(snap.sunlightScale, 0.10f, 1.0f, 1.0f);
        const float ambScale = sanitizeRange(snap.ambientScale, 0.50f, 1.50f, 1.0f);
        const float blendW = clamp01(snap.cloudBlendWeight);
        const float targetCloudCov = clamp01(snap.cloudCoverage);
        const float darkFactor = 1.0f - clamp01(snap.cloudDarkness) * 0.55f * blendW;

        const float flashAmbientPulse = clamp01(snap.lightningFlashIntensity);
        static constexpr float kLightningTint[3] = {0.30f, 0.36f, 0.48f};
        for (std::size_t i = 0u; i < 3u; ++i)
        {
            ioLighting.sunRgb[i] = std::max(0.0f, ioLighting.sunRgb[i] * sunScale);
            ioLighting.moonRgb[i] = std::max(0.0f, ioLighting.moonRgb[i] * (0.45f + 0.55f * sunScale));
            ioLighting.ambientRgb[i] = std::max(
                0.0f, ioLighting.ambientRgb[i] * ambScale + flashAmbientPulse * kLightningTint[i]);
            ioLighting.cloudRawRgb[i] = std::clamp(
                ioLighting.cloudRawRgb[i] * darkFactor + flashAmbientPulse * kLightningTint[i] * 0.85f, 0.0f, 1.0f);
        }

        if (blendW > 1e-4f)
        {
            const bool origCloudless = (ioLighting.cloudScale < 0.05f) ||
                (ioLighting.cloudShadow < 0.02f && ioLighting.cloudDensity1 < 0.05f);

            // Live-test fix (2026-12-13 #1): NEVER interpolate cloudScale from 0 -> 0.42 over blendW!
            // In SL's sky dome shader, UV = (rawDomeUv - 0.5) / cloudScale, so lerping cloudScale from near-zero
            // zooms a single ring/donut outward from zenith. Keep cloudScale steady at a natural spatial scale
            // and grow cloud coverage/opacity uniformly across the entire sky via cloudShadow & cloudDensity1.
            constexpr float kNaturalCloudScale = 0.42f;
            if (ioLighting.cloudScale < kNaturalCloudScale && targetCloudCov > 0.15f)
            {
                ioLighting.cloudScale = kNaturalCloudScale;
            }

            const float desiredShadow = std::max(ioLighting.cloudShadow, targetCloudCov);
            ioLighting.cloudShadow = std::clamp(
                ioLighting.cloudShadow + (desiredShadow - ioLighting.cloudShadow) * blendW,
                0.0f, 1.0f);

            const float minCloudDens1 = 0.95f;
            if (targetCloudCov > 0.15f)
            {
                const float smoothFade = blendW * blendW * (3.0f - 2.0f * blendW);
                if (origCloudless)
                {
                    ioLighting.cloudDensity1 = std::clamp(minCloudDens1 * smoothFade, 0.0f, 1.0f);
                }
                else if (ioLighting.cloudDensity1 < minCloudDens1)
                {
                    ioLighting.cloudDensity1 = ioLighting.cloudDensity1 + (minCloudDens1 - ioLighting.cloudDensity1) * smoothFade;
                }
            }
        }
    }

    void WeatherDirector::resetToSharedEnvironment() noexcept
    {
        if (mLastMode != WeatherMode::SharedEnvironment)
        {
            ++mHistoryResetSerial;
        }
        mLastMode = WeatherMode::SharedEnvironment;
        mLastPreset = WeatherPresetId::Clear;
        mLastPreviewLocked = false;
        mLastFogBankEnabled = false;
        mLastCoastalFrontEnabled = false;
        mCloudWindFactor = 0.0f;
        mFogFactor = 0.0f;
        mPrecipFactor = 0.0f;
        mWetness = 0.0f;
        mSnowCover = 0.0f;
        mCoastalFrontElapsedSec = 0.0f;
        mCurCloudCoverage = 0.10f;
        mCurCloudDarkness = 0.0f;
        mCurSunlightDim = 0.0f;
        mCurAmbientBoost = 0.0f;
        mCurWindSpeed = 1.0f;
        mCurWindGust = 0.05f;
        mCurFogExtinction = 0.0f;
        mCurRainRate = 0.0f;
        mCurRainDropSize = 0.75f;
        mCurSnowRate = 0.0f;
        mCurSnowSwirl = 0.0f;
        mCurThunderRate = 0.0f;
        mLightningCooldownSec = 6.0f;
        mLightningFlashAgeSec = 10.0f;
        mManualLightningPending = false;
        mAccumCloudDriftXY = {0.0f, 0.0f};
        mAccumPrecipWindDriftXY = {0.0f, 0.0f};
        mAccumRainFallOffsetM = 0.0f;
        mAccumSnowFallOffsetM = 0.0f;

        mPublished = FiredodoWeatherFrameSnapshot{};
        mPublished.historyResetSerial = mHistoryResetSerial;
    }

    void WeatherDirector::requestTemporalHistoryReset() noexcept
    {
        ++mHistoryResetSerial;
        mPublished.historyResetSerial = mHistoryResetSerial;
    }

    void WeatherDirector::restartCoastalFront() noexcept
    {
        mCoastalFrontElapsedSec = 0.0f;
        ++mHistoryResetSerial;
        mPublished.historyResetSerial = mHistoryResetSerial;
    }

    void WeatherDirector::requestManualLightning() noexcept
    {
        mManualLightningPending = true;
    }

    float evalRegionWaterWaveHeightCpu(
        float worldX,
        float worldY,
        float timeSec,
        float wave1DirX,
        float wave1DirY,
        float wave2DirX,
        float wave2DirY,
        float windX,
        float windY,
        float waveletScale,
        float waveStrength,
        float geoWaveScale) noexcept
    {
        const float effStrength = sanitizeRange(waveStrength, 0.0f, 1.5f, 0.0f);
        const float effGeo = sanitizeRange(geoWaveScale, 0.0f, 1.5f, 0.0f);
        if (effStrength <= 1e-3f || effGeo <= 1e-3f ||
            !std::isfinite(worldX) || !std::isfinite(worldY) || !std::isfinite(timeSec))
        {
            return 0.0f;
        }

        const float w1x = sanitizeRange(wave1DirX, -20.0f, 20.0f, 1.05f);
        const float w1y = sanitizeRange(wave1DirY, -20.0f, 20.0f, -0.42f);
        const float w2x = sanitizeRange(wave2DirX, -20.0f, 20.0f, 1.11f);
        const float w2y = sanitizeRange(wave2DirY, -20.0f, 20.0f, -1.16f);
        const float wx = sanitizeRange(windX, -30.0f, 30.0f, 0.0f);
        const float wy = sanitizeRange(windY, -30.0f, 30.0f, 0.0f);

        const float pRawX = w1x + wx * 0.24f;
        const float pRawY = w1y + wy * 0.24f;
        const float pLen = std::sqrt(pRawX * pRawX + pRawY * pRawY);
        const float primaryEnergy = std::clamp(pLen, 0.15f, 7.0f);
        const float primaryDirX = (pLen > 1e-4f) ? (pRawX / pLen) : 0.85f;
        const float primaryDirY = (pLen > 1e-4f) ? (pRawY / pLen) : -0.52f;

        const float cLen = std::sqrt(w2x * w2x + w2y * w2y);
        const float crossEnergy = std::clamp(cLen, 0.10f, 5.5f);
        const float crossDirX = (cLen > 1e-4f) ? (w2x / cLen) : 0.55f;
        const float crossDirY = (cLen > 1e-4f) ? (w2y / cLen) : 0.83f;

        const float scaleMod = std::clamp(2.0f / std::max(waveletScale, 0.25f), 0.65f, 1.50f);
        const float windEnergy = clamp01(std::sqrt(wx * wx + wy * wy) * 0.065f);
        const float chopBoost = 0.85f + (1.38f - 0.85f) * windEnergy;
        constexpr float kBase = 6.28318530718f / 256.0f;
        constexpr float kIntX[6] = { 9.0f, 7.0f, -15.0f, 22.0f, -29.0f, 37.0f };
        constexpr float kIntY[6] = { -3.0f, 11.0f, 12.0f, -16.0f, -21.0f, 33.0f };
        constexpr float kBaseAmps[6] = { 0.240f, 0.170f, 0.115f, 0.072f, 0.044f, 0.025f };

        float totalH = 0.0f;
        for (int i = 0; i < 6; ++i)
        {
            const float kx = kIntX[i] * kBase;
            const float ky = kIntY[i] * kBase;
            const float kMag = std::sqrt(kx * kx + ky * ky);
            const float invK = 1.0f / std::max(kMag, 1e-5f);
            const float kDirX = kx * invK;
            const float kDirY = ky * invK;
            const float omega = std::sqrt(9.81f * kMag);

            const float alignPrimary = 0.38f + 0.62f * clamp01((kDirX * primaryDirX + kDirY * primaryDirY) * 0.5f + 0.5f);
            const float alignCross   = 0.38f + 0.62f * clamp01((kDirX * crossDirX + kDirY * crossDirY) * 0.5f + 0.5f);
            const float energy = (i < 3)
                ? ((0.72f + (1.38f - 0.72f) * clamp01(primaryEnergy * 0.28f)) * alignPrimary)
                : ((0.68f + (1.35f - 0.68f) * clamp01(crossEnergy * 0.28f)) * alignCross * chopBoost);

            const float amp = kBaseAmps[i] * energy * effStrength * scaleMod;
            const float phase = (kx * worldX + ky * worldY) - omega * timeSec;
            totalH += amp * std::sin(phase);
        }

        // Exact match to GPU firedodoEvalRegionWaterGerstner vertical cap (+/- 0.72m * effGeo).
        const float maxCapM = 0.72f * effGeo;
        return std::clamp(totalH * effGeo, -maxCapM, maxCapM);
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::currentSnapshot() const noexcept
    {
        return mPublished;
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::evaluateEnhancedEep(
        const WeatherDirectorConfig& cfg,
        float dtSec) noexcept
    {
        const float dt = sanitizeRange(dtSec, 0.0f, 0.25f, 0.0f);
        mLiveTimeSec += dt;

        // Smooth region wind over ~15s (Section 9B: 10-30s low-pass) for water wave modulation.
        const float rawWx = sanitizeRange(cfg.regionWindXY[0], -30.0f, 30.0f, 1.0f);
        const float rawWy = sanitizeRange(cfg.regionWindXY[1], -30.0f, 30.0f, 0.25f);
        if (!mHasSmoothedWind)
        {
            mSmoothedRegionWindXY = {rawWx, rawWy};
            mHasSmoothedWind = true;
        }
        else if (dt > 0.0f)
        {
            const float alpha = 1.0f - std::exp(-dt / 15.0f);
            mSmoothedRegionWindXY[0] += (rawWx - mSmoothedRegionWindXY[0]) * alpha;
            mSmoothedRegionWindXY[1] += (rawWy - mSmoothedRegionWindXY[1]) * alpha;
        }

        const float enhWindScale = sanitizeRange(cfg.windScale, 0.0f, 2.0f, 1.0f);
        std::array<float, 2> effEnhWindXY = {
            mSmoothedRegionWindXY[0] * enhWindScale,
            mSmoothedRegionWindXY[1] * enhWindScale};
        if (std::isfinite(cfg.windDirectionDeg) && cfg.windDirectionDeg >= 0.0f)
        {
            constexpr float kDegToRad = 0.017453292519943295f;
            const float rad = std::fmod(cfg.windDirectionDeg, 360.0f) * kDegToRad;
            const float speed = std::max(0.5f, std::sqrt(
                mSmoothedRegionWindXY[0] * mSmoothedRegionWindXY[0] +
                mSmoothedRegionWindXY[1] * mSmoothedRegionWindXY[1])) * enhWindScale;
            effEnhWindXY = {std::cos(rad) * speed, std::sin(rad) * speed};
        }

        if (dt > 0.0f)
        {
            auto wrapPositive = [](float v, float period) noexcept -> float {
                float r = std::fmod(v, period);
                return (r < 0.0f) ? (r + period) : r;
            };
            mAccumCloudDriftXY[0] = wrapPositive(mAccumCloudDriftXY[0] + effEnhWindXY[0] * dt * 1.45f, 2048.0f);
            mAccumCloudDriftXY[1] = wrapPositive(mAccumCloudDriftXY[1] + effEnhWindXY[1] * dt * 1.45f, 2048.0f);
        }

        if (mLastMode != WeatherMode::EnhancedEep)
        {
            ++mHistoryResetSerial;
        }

        // Enhanced EEP strictly refines existing EEP cloud shadows, haze, and water waves.
        // It NEVER starts rain, snow, wetness, or fog banks automatically (TPV 2.k).
        FiredodoWeatherFrameSnapshot out{};
        out.active = false;
        out.enhancedEepActive = true;
        out.mode = WeatherMode::EnhancedEep;
        out.weatherTimeSec = mLiveTimeSec;
        out.enhancedEepStrength = sanitizeRange(cfg.enhancedEepStrength, 0.0f, 1.5f, 0.75f);
        out.waterWaveStrength = sanitizeRange(cfg.waterWaveStrength, 0.0f, 1.5f, 0.50f);
        out.waterGeoWaveScale = sanitizeRange(cfg.waterGeoWaveScale, 0.0f, 1.5f, 0.75f);
        out.waterShoreFoamStrength = sanitizeRange(cfg.waterShoreFoamStrength, 0.0f, 1.5f, 0.85f);
        out.volumetricCloudsEnabled = cfg.volumetricCloudsEnabled;
        out.weatherAudioEnabled = false; // Enhanced EEP never triggers precipitation or storm audio.
        out.weatherAudioVolume = sanitizeRange(cfg.weatherAudioVolume, 0.0f, 1.5f, 0.75f);
        out.windXY = effEnhWindXY;
        out.cloudDriftXY = mAccumCloudDriftXY;
        out.historyResetSerial = mHistoryResetSerial;
        return out;
    }

    void WeatherDirector::applyLocalProfileAndZones(
        const WeatherDirectorConfig& cfg,
        float evalTimeSec,
        FiredodoWeatherFrameSnapshot& ioSnap) const noexcept
    {
        ioSnap.climateProfile = cfg.climateProfile;
        ioSnap.shelterOcclusionEnabled = cfg.shelterOcclusionEnabled;
        float effWaveStr = sanitizeRange(cfg.waterWaveStrength, 0.0f, 1.5f, 0.0f);
        if (effWaveStr > 0.01f && (ioSnap.targetPreset == WeatherPresetId::Storm || ioSnap.targetPreset == WeatherPresetId::Thunderstorm))
        {
            const float stormFloor = (ioSnap.targetPreset == WeatherPresetId::Thunderstorm) ? 1.10f : 0.85f;
            effWaveStr = std::max(effWaveStr, stormFloor * std::clamp(ioSnap.cloudBlendWeight, 0.35f, 1.0f));
        }
        ioSnap.waterWaveStrength = effWaveStr;
        ioSnap.waterGeoWaveScale = sanitizeRange(cfg.waterGeoWaveScale, 0.0f, 1.5f, 0.75f);
        ioSnap.waterShoreFoamStrength = sanitizeRange(cfg.waterShoreFoamStrength, 0.0f, 1.5f, 0.85f);
        ioSnap.volumetricCloudsEnabled = cfg.volumetricCloudsEnabled;
        ioSnap.weatherAudioEnabled = cfg.weatherAudioEnabled;
        ioSnap.weatherAudioVolume = sanitizeRange(cfg.weatherAudioVolume, 0.0f, 1.5f, 0.75f);

        // Local climate profiles modulate cloud/wind/fog variation reproducibly from localSeed + time.
        // Per plan Section 2, they NEVER auto-start rain or snow; precipitation stays manually chosen.
        if (cfg.climateProfile != WeatherClimateProfile::Manual)
        {
            const float seedPhase = static_cast<float>(cfg.localSeed % 4096u) * 0.0173f;
            const float slowWave = 0.5f + 0.5f * std::sin(evalTimeSec * 0.025f + seedPhase);
            const float medWave = 0.5f + 0.5f * std::sin(evalTimeSec * 0.071f + seedPhase * 2.13f);
            if (cfg.climateProfile == WeatherClimateProfile::NordicCoast)
            {
                ioSnap.cloudCoverage = clamp01(std::max(ioSnap.cloudCoverage, 0.35f + 0.45f * slowWave));
                ioSnap.cloudBlendWeight = std::max(ioSnap.cloudBlendWeight, 0.45f + 0.35f * slowWave);
                ioSnap.windXY[0] *= (1.15f + 0.35f * medWave);
                ioSnap.windXY[1] *= (1.15f + 0.35f * medWave);
                if (ioSnap.targetPreset != WeatherPresetId::Clear)
                {
                    ioSnap.fogExtinction = std::clamp(ioSnap.fogExtinction + 0.0025f * slowWave, 0.0f, 0.5f);
                }
            }
            else if (cfg.climateProfile == WeatherClimateProfile::Temperate)
            {
                ioSnap.cloudCoverage = clamp01(std::max(ioSnap.cloudCoverage, 0.20f + 0.40f * slowWave));
                ioSnap.cloudBlendWeight = std::max(ioSnap.cloudBlendWeight, 0.25f + 0.35f * slowWave);
                ioSnap.windXY[0] *= (0.95f + 0.25f * medWave);
                ioSnap.windXY[1] *= (0.95f + 0.25f * medWave);
            }
            else if (cfg.climateProfile == WeatherClimateProfile::AlpineWinter)
            {
                ioSnap.cloudCoverage = clamp01(std::max(ioSnap.cloudCoverage, 0.45f + 0.40f * slowWave));
                ioSnap.cloudBlendWeight = std::max(ioSnap.cloudBlendWeight, 0.50f + 0.35f * slowWave);
                ioSnap.windXY[0] *= (1.25f + 0.45f * medWave);
                ioSnap.windXY[1] *= (1.25f + 0.45f * medWave);
            }
        }

        // Local OBB Fog Bank (Section 3 & 5C: works anywhere including skyboxes).
        if (cfg.fogBankEnabled)
        {
            const float bankExt = visibilityMetersToExtinction(
                sanitizeRange(cfg.fogBankVisibilityM, 8.0f, 1500.0f, 45.0f));
            if (bankExt > 1e-5f)
            {
                ioSnap.fogBankActive = true;
                ioSnap.fogBankCenter = {
                    std::isfinite(cfg.fogBankCenter[0]) ? cfg.fogBankCenter[0] : 128.0f,
                    std::isfinite(cfg.fogBankCenter[1]) ? cfg.fogBankCenter[1] : 128.0f,
                    std::isfinite(cfg.fogBankCenter[2]) ? cfg.fogBankCenter[2] : ioSnap.fogBaseZ};
                ioSnap.fogBankHalfExtents = {
                    sanitizeRange(cfg.fogBankHalfExtents[0], 2.0f, 256.0f, 35.0f),
                    sanitizeRange(cfg.fogBankHalfExtents[1], 2.0f, 256.0f, 35.0f),
                    sanitizeRange(cfg.fogBankHalfExtents[2], 1.5f, 128.0f, 12.0f)};
                ioSnap.fogBankFadeM = sanitizeRange(cfg.fogBankFadeM, 0.5f, 100.0f, 10.0f);
                ioSnap.fogBankExtinction = bankExt;
                ioSnap.fogBankBaseZ = ioSnap.fogBankCenter[2] - ioSnap.fogBankHalfExtents[2] * 0.5f;
                ioSnap.fogBankScaleHeight = sanitizeRange(cfg.fogBankScaleHeightM, 1.0f, 250.0f, 10.0f);
            }
        }

        // Local Coastal Squall Front (Section 2: sweeps spatially across the scene from origin along heading).
        if (cfg.coastalFrontEnabled)
        {
            constexpr float kDegToRad = 0.017453292519943295f;
            const float rad = sanitizeRange(cfg.coastalFrontHeadingDeg, -360.0f, 360.0f, 45.0f) * kDegToRad;
            const float speed = sanitizeRange(cfg.coastalFrontSpeedMs, 0.5f, 40.0f, 6.0f);
            const float halfW = sanitizeRange(cfg.coastalFrontHalfWidthM, 8.0f, 256.0f, 45.0f);
            const float frontT = cfg.previewLocked ? (clamp01(cfg.previewTimeline01) * 60.0f) : mCoastalFrontElapsedSec;
            // Start slightly behind origin so the squall visibly approaches from coast (-halfW -> +260m).
            const float travelSpan = 260.0f + halfW * 2.0f;
            const float posAlong = -halfW + std::fmod(std::max(0.0f, frontT * speed), travelSpan);

            ioSnap.coastalFrontActive = true;
            ioSnap.coastalFrontOriginXY = {
                std::isfinite(cfg.coastalFrontOriginXY[0]) ? cfg.coastalFrontOriginXY[0] : 128.0f,
                std::isfinite(cfg.coastalFrontOriginXY[1]) ? cfg.coastalFrontOriginXY[1] : 128.0f};
            ioSnap.coastalFrontDirXY = {std::cos(rad), std::sin(rad)};
            ioSnap.coastalFrontPosAlongDir = posAlong;
            ioSnap.coastalFrontHalfWidth = halfW;
        }
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::buildSnapshotFromFactors(
        const WeatherDirectorConfig& cfg,
        const WeatherPresetParams& preset,
        float cloudWindFactor,
        float fogFactor,
        float precipFactor,
        float wetnessValue,
        float snowValue,
        WeatherPhase phase,
        float phaseProgress,
        float evalTimeSec) const noexcept
    {
        FiredodoWeatherFrameSnapshot out{};
        out.active = true;
        out.enhancedEepActive = false;
        out.mode = WeatherMode::PersonalWeather;
        out.targetPreset = preset.id;
        out.phase = phase;
        out.phaseProgress = clamp01(phaseProgress);
        out.weatherTimeSec = std::isfinite(evalTimeSec) ? evalTimeSec : 0.0f;

        const float cw = clamp01(cloudWindFactor);
        const float ff = clamp01(fogFactor);
        const float pf = clamp01(precipFactor);

        const float effCloudCov = std::clamp(0.10f + (mCurCloudCoverage - 0.10f) * cw, 0.0f, 1.0f);
        const float effCloudDark = clamp01(mCurCloudDarkness * cw);
        const float effSunDim = clamp01(mCurSunlightDim * cw);
        const float effAmbBoost = clamp01(mCurAmbientBoost * cw);

        out.sunlightScale = std::clamp(1.0f - effSunDim, 0.15f, 1.0f);
        out.ambientScale = std::clamp(1.0f + effAmbBoost, 0.85f, 1.45f);
        out.cloudCoverage = effCloudCov;
        out.cloudDarkness = effCloudDark;
        out.cloudBlendWeight = cw;

        out.fogExtinction = std::clamp(mCurFogExtinction * ff, 0.0f, 0.5f);
        out.fogBaseZ = std::isfinite(cfg.fogBaseZ) ? cfg.fogBaseZ : 22.0f;
        out.fogScaleHeight = sanitizeRange(cfg.fogScaleHeightM, 1.0f, 500.0f, preset.fogScaleHeightM);
        out.fogFarMaxDist = 512.0f;

        const float precipMul = sanitizeRange(cfg.rainIntensityScale, 0.0f, 2.0f, 1.0f);
        const float wetMul = sanitizeRange(cfg.wetnessScale, 0.0f, 1.5f, 1.0f);
        const float snowMul = sanitizeRange(cfg.snowCoverScale, 0.0f, 1.5f, 1.0f);
        out.rainIntensity = clamp01(mCurRainRate * pf * precipMul);
        out.rainDropSize = sanitizeRange(mCurRainDropSize, 0.35f, 2.0f, 1.0f);
        out.snowIntensity = clamp01(mCurSnowRate * pf * precipMul);
        out.snowSwirl = clamp01(mCurSnowSwirl);
        out.wetness = clamp01(wetnessValue * wetMul);
        out.snowCover = clamp01(snowValue * snowMul);

        // Derive wind direction from explicit user heading (>= 0), coastal front heading, or smoothed region wind.
        float dirX = mHasSmoothedWind ? mSmoothedRegionWindXY[0]
            : (std::isfinite(cfg.regionWindXY[0]) ? cfg.regionWindXY[0] : 1.0f);
        float dirY = mHasSmoothedWind ? mSmoothedRegionWindXY[1]
            : (std::isfinite(cfg.regionWindXY[1]) ? cfg.regionWindXY[1] : 0.25f);
        if (std::isfinite(cfg.windDirectionDeg) && cfg.windDirectionDeg >= 0.0f)
        {
            constexpr float kDegToRad = 0.017453292519943295f;
            const float rad = std::fmod(cfg.windDirectionDeg, 360.0f) * kDegToRad;
            dirX = std::cos(rad);
            dirY = std::sin(rad);
        }
        else if (cfg.coastalFrontEnabled)
        {
            constexpr float kDegToRad = 0.017453292519943295f;
            const float rad = sanitizeRange(cfg.coastalFrontHeadingDeg, -360.0f, 360.0f, 45.0f) * kDegToRad;
            dirX = std::cos(rad);
            dirY = std::sin(rad);
        }
        const float dirLen = std::sqrt(dirX * dirX + dirY * dirY);
        if (dirLen > 1e-3f)
        {
            dirX /= dirLen;
            dirY /= dirLen;
        }
        else
        {
            dirX = 0.894427f;
            dirY = 0.447214f;
        }
        const float gustPhase = std::sin(out.weatherTimeSec * 0.43f) * 0.5f +
                                std::sin(out.weatherTimeSec * 1.17f + 1.3f) * 0.5f;
        const float userWindScale = sanitizeRange(cfg.windScale, 0.0f, 2.0f, 1.0f);
        const float steadyWindSpeed = std::max(0.25f, 1.0f + (mCurWindSpeed - 1.0f) * cw);
        const float effWindSpeed = std::max(0.0f, steadyWindSpeed * userWindScale *
            (1.0f + mCurWindGust * 0.35f * gustPhase));
        out.windXY = {dirX * effWindSpeed, dirY * effWindSpeed};
        // Deterministic steady advection default for photo-preview scrub (overwritten by live integrator in evaluateLive).
        auto wrapPositive = [](float v, float period) noexcept -> float {
            float r = std::fmod(v, period);
            return (r < 0.0f) ? (r + period) : r;
        };
        const float previewDriftSpeed = std::max(0.0f, preset.windSpeedMs * userWindScale);
        const float previewPrecipSpeed = (previewDriftSpeed * 0.26f) / (1.0f + previewDriftSpeed * 0.055f);
        out.cloudDriftXY = {
            wrapPositive(dirX * std::max(0.4f, previewDriftSpeed) * out.weatherTimeSec * 1.65f, 2048.0f),
            wrapPositive(dirY * std::max(0.4f, previewDriftSpeed) * out.weatherTimeSec * 1.65f, 2048.0f)};
        out.precipWindDriftXY = {
            wrapPositive(dirX * previewPrecipSpeed * out.weatherTimeSec, 2400.0f),
            wrapPositive(dirY * previewPrecipSpeed * out.weatherTimeSec, 2400.0f)};
        out.precipRainFallOffsetM = (3.8f + out.rainIntensity * 2.4f) * out.weatherTimeSec;
        out.precipSnowFallOffsetM = (0.55f + out.snowIntensity * 0.55f) * out.weatherTimeSec;
        out.windGustiness = clamp01(mCurWindGust * cw);
        out.thunderRate = clamp01(mCurThunderRate * pf);
        out.lightningDirXY = mLightningDirXY;
        out.lightningDistanceM = mLightningBoltDistM;
        out.lightningBoltId = mLightningBoltId;
        if (mLightningFlashAgeSec >= 0.0f && mLightningFlashAgeSec < 0.55f)
        {
            const float a = mLightningFlashAgeSec;
            const float primaryFlash = std::exp(-a * 15.0f);
            const float d2 = a - 0.11f;
            const float restrikeFlash = 0.70f * std::exp(-(d2 * d2) / 0.0014f);
            const float distAtten = std::clamp(1.20f - (mLightningBoltDistM / 3000.0f), 0.35f, 1.0f);
            out.lightningFlashIntensity = clamp01((primaryFlash + restrikeFlash) * distAtten);
        }
        else
        {
            out.lightningFlashIntensity = 0.0f;
        }
        out.historyResetSerial = mHistoryResetSerial;

        applyLocalProfileAndZones(cfg, evalTimeSec, out);
        return out;
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::evaluatePhotoPreview(const WeatherDirectorConfig& cfg) noexcept
    {
        const WeatherPresetParams& preset = getWeatherPresetParams(cfg.targetPreset);
        const float t = clamp01(cfg.previewTimeline01);

        const bool timelineJumped =
            (!mLastPreviewLocked) ||
            (mLastMode != WeatherMode::PersonalWeather) ||
            (mLastPreset != cfg.targetPreset) ||
            (std::fabs(t - mLastPreviewTimeline01) > 1e-4f) ||
            (std::fabs(cfg.fogBaseZ - mLastFogBaseZ) > 0.05f) ||
            (std::fabs(cfg.fogScaleHeightM - mLastFogScaleH) > 0.05f) ||
            (std::fabs(cfg.visibilityOverrideM - mLastVisibilityOverrideM) > 0.25f) ||
            (cfg.fogBankEnabled != mLastFogBankEnabled) ||
            (cfg.coastalFrontEnabled != mLastCoastalFrontEnabled);
        if (timelineJumped)
        {
            ++mHistoryResetSerial;
        }

        // Set smoothed parameter targets directly to preset values for deterministic scrub.
        mCurCloudCoverage = preset.cloudCoverage;
        mCurCloudDarkness = preset.cloudDarkness;
        mCurSunlightDim = preset.sunlightDim;
        mCurAmbientBoost = preset.ambientBoost;
        mCurWindSpeed = preset.windSpeedMs;
        mCurWindGust = preset.windGustiness;
        mCurRainRate = preset.rainRate;
        mCurRainDropSize = preset.rainDropSize;
        mCurSnowRate = preset.snowRate;
        mCurSnowSwirl = preset.snowSwirl;
        mCurThunderRate = preset.thunderRate;
        mLightningFlashAgeSec = 10.0f;

        const float targetVis = (preset.id == WeatherPresetId::Clear)
            ? 0.0f
            : ((cfg.visibilityOverrideM > 1.0f) ? cfg.visibilityOverrideM : preset.fogVisibilityM);
        mCurFogExtinction = visibilityMetersToExtinction(targetVis);

        if (preset.id == WeatherPresetId::Clear)
        {
            mCloudWindFactor = 0.0f;
            mFogFactor = 0.0f;
            mPrecipFactor = 0.0f;
            mWetness = 0.0f;
            mSnowCover = 0.0f;
            return buildSnapshotFromFactors(
                cfg, preset, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                WeatherPhase::Clear, t, t * 180.0f);
        }

        // Complete causal weather arc across [0..1]:
        const float cwRise = smoothstep01(0.12f, 0.34f, t);
        const float cwFall = 1.0f - smoothstep01(0.68f, 0.90f, t);
        const float cloudWind = cwRise * cwFall;

        const float fogRise = 0.45f * smoothstep01(0.16f, 0.34f, t) + 0.55f * smoothstep01(0.34f, 0.46f, t);
        const float fogFall = 1.0f - smoothstep01(0.68f, 0.92f, t);
        const float fog = fogRise * fogFall;

        const float precipRise = smoothstep01(0.34f, 0.44f, t);
        const float precipFall = 1.0f - smoothstep01(0.62f, 0.72f, t);
        const float precip = precipRise * precipFall;

        const float wetRise = smoothstep01(0.34f, 0.62f, t);
        const float wetFall = 1.0f - smoothstep01(0.76f, 1.00f, t);
        const float wetness = preset.wetnessTarget * wetRise * wetFall;

        const float snowRise = smoothstep01(0.34f, 0.65f, t);
        const float snowFall = 1.0f - smoothstep01(0.80f, 1.00f, t);
        const float snowCover = preset.snowCoverTarget * snowRise * snowFall;

        WeatherPhase phase = WeatherPhase::Clear;
        float phaseProgress = 0.0f;
        const bool hasPrecipPreset = (preset.rainRate > 1e-3f || preset.snowRate > 1e-3f);
        if (t < 0.12f)
        {
            phase = WeatherPhase::Clear;
            phaseProgress = t / 0.12f;
        }
        else if (t < 0.34f)
        {
            phase = WeatherPhase::Gathering;
            phaseProgress = (t - 0.12f) / 0.22f;
        }
        else if (t < 0.68f)
        {
            if (preset.thunderRate > 0.35f)
            {
                phase = WeatherPhase::Storm;
            }
            else if (hasPrecipPreset)
            {
                phase = WeatherPhase::Precipitation;
            }
            else
            {
                phase = WeatherPhase::Gathering;
            }
            phaseProgress = (t - 0.34f) / 0.34f;
        }
        else if (t < 0.84f)
        {
            phase = WeatherPhase::Clearing;
            phaseProgress = (t - 0.68f) / 0.16f;
        }
        else
        {
            phase = (wetness > 0.02f || snowCover > 0.02f) ? WeatherPhase::Drying : WeatherPhase::Clear;
            phaseProgress = (t - 0.84f) / 0.16f;
        }

        mCloudWindFactor = cloudWind;
        mFogFactor = fog;
        mPrecipFactor = precip;
        mWetness = wetness;
        mSnowCover = snowCover;

        return buildSnapshotFromFactors(
            cfg, preset, cloudWind, fog, precip, wetness, snowCover,
            phase, phaseProgress, t * 180.0f);
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::evaluateLive(const WeatherDirectorConfig& cfg, float dtSec) noexcept
    {
        const float dt = sanitizeRange(dtSec, 0.0f, 0.25f, 0.0f);
        mLiveTimeSec += dt;

        // Smooth region wind over ~15s low-pass
        const float rawWx = sanitizeRange(cfg.regionWindXY[0], -30.0f, 30.0f, 1.0f);
        const float rawWy = sanitizeRange(cfg.regionWindXY[1], -30.0f, 30.0f, 0.25f);
        if (!mHasSmoothedWind)
        {
            mSmoothedRegionWindXY = {rawWx, rawWy};
            mHasSmoothedWind = true;
        }
        else if (dt > 0.0f)
        {
            const float alpha = 1.0f - std::exp(-dt / 15.0f);
            mSmoothedRegionWindXY[0] += (rawWx - mSmoothedRegionWindXY[0]) * alpha;
            mSmoothedRegionWindXY[1] += (rawWy - mSmoothedRegionWindXY[1]) * alpha;
        }

        if (cfg.coastalFrontEnabled)
        {
            if (!mLastCoastalFrontEnabled)
            {
                mCoastalFrontElapsedSec = 0.0f;
            }
            mCoastalFrontElapsedSec += dt;
        }
        else
        {
            mCoastalFrontElapsedSec = 0.0f;
        }

        const WeatherPresetParams& preset = getWeatherPresetParams(cfg.targetPreset);
        const float transSec = sanitizeRange(cfg.transitionSec, 0.0f, 300.0f, 20.0f);
        const bool snapInstant = (transSec <= 0.15f);

        const bool bankMoved = cfg.fogBankEnabled && (
            !mLastFogBankEnabled ||
            std::fabs(cfg.fogBankCenter[0] - mLastFogBankCenter[0]) > 0.25f ||
            std::fabs(cfg.fogBankCenter[1] - mLastFogBankCenter[1]) > 0.25f ||
            std::fabs(cfg.fogBankCenter[2] - mLastFogBankCenter[2]) > 0.25f);
        if (mLastMode != WeatherMode::PersonalWeather || mLastPreviewLocked ||
            bankMoved ||
            (!cfg.fogBankEnabled && mLastFogBankEnabled) ||
            std::fabs(cfg.fogBaseZ - mLastFogBaseZ) > 0.25f ||
            std::fabs(cfg.fogScaleHeightM - mLastFogScaleH) > 0.25f)
        {
            ++mHistoryResetSerial;
        }

        const bool isClearTarget = (preset.id == WeatherPresetId::Clear);
        const float targetVis = isClearTarget
            ? 0.0f
            : ((cfg.visibilityOverrideM > 1.0f) ? cfg.visibilityOverrideM : preset.fogVisibilityM);
        const float targetFogExt = visibilityMetersToExtinction(targetVis);

        const bool targetHasCloudWind = !isClearTarget;
        const bool targetHasFog = (!isClearTarget && targetFogExt > 1e-5f);
        const bool targetHasPrecip = (preset.rainRate > 1e-3f || preset.snowRate > 1e-3f);

        if (snapInstant)
        {
            mCurCloudCoverage = preset.cloudCoverage;
            mCurCloudDarkness = preset.cloudDarkness;
            mCurSunlightDim = preset.sunlightDim;
            mCurAmbientBoost = preset.ambientBoost;
            mCurWindSpeed = preset.windSpeedMs;
            mCurWindGust = preset.windGustiness;
            mCurFogExtinction = targetFogExt;
            mCurRainRate = preset.rainRate;
            mCurRainDropSize = preset.rainDropSize;
            mCurSnowRate = preset.snowRate;
            mCurSnowSwirl = preset.snowSwirl;
            mCurThunderRate = preset.thunderRate;

            mCloudWindFactor = targetHasCloudWind ? 1.0f : 0.0f;
            mFogFactor = targetHasFog ? 1.0f : 0.0f;
            mPrecipFactor = targetHasPrecip ? 1.0f : 0.0f;
            mWetness = preset.wetnessTarget;
            mSnowCover = preset.snowCoverTarget;
        }
        else
        {
            const float paramRate = dt / std::max(transSec * 0.70f, 0.5f);
            mCurCloudCoverage = approachLinear(mCurCloudCoverage, preset.cloudCoverage, paramRate);
            mCurCloudDarkness = approachLinear(mCurCloudDarkness, preset.cloudDarkness, paramRate);
            mCurSunlightDim = approachLinear(mCurSunlightDim, preset.sunlightDim, paramRate);
            mCurAmbientBoost = approachLinear(mCurAmbientBoost, preset.ambientBoost, paramRate);
            mCurWindSpeed = approachLinear(mCurWindSpeed, preset.windSpeedMs, paramRate * 16.0f);
            mCurWindGust = approachLinear(mCurWindGust, preset.windGustiness, paramRate);
            mCurFogExtinction = approachLinear(mCurFogExtinction, targetFogExt, paramRate * 0.08f);
            mCurRainRate = approachLinear(mCurRainRate, preset.rainRate, paramRate);
            mCurRainDropSize = approachLinear(mCurRainDropSize, preset.rainDropSize, paramRate);
            mCurSnowRate = approachLinear(mCurSnowRate, preset.snowRate, paramRate);
            mCurSnowSwirl = approachLinear(mCurSnowSwirl, preset.snowSwirl, paramRate);
            mCurThunderRate = approachLinear(mCurThunderRate, preset.thunderRate, paramRate);

            // Causal hysteresis:
            const float cwRate = dt / std::max(transSec * 0.60f, 0.5f);
            const float cwTarget = targetHasCloudWind ? 1.0f : (mPrecipFactor > 0.05f ? 0.6f : 0.0f);
            mCloudWindFactor = approachLinear(mCloudWindFactor, cwTarget, cwRate);

            const float fogRate = dt / std::max(transSec * 0.85f, 0.5f);
            mFogFactor = approachLinear(mFogFactor, targetHasFog ? 1.0f : 0.0f, fogRate);

            if (targetHasPrecip)
            {
                if (mCloudWindFactor >= 0.45f)
                {
                    const float pRate = dt / std::max(transSec * 0.55f, 0.5f);
                    mPrecipFactor = approachLinear(mPrecipFactor, 1.0f, pRate);
                }
            }
            else
            {
                const float pClearRate = dt / std::max(transSec * 0.40f, 0.5f);
                mPrecipFactor = approachLinear(mPrecipFactor, 0.0f, pClearRate);
            }

            const float activeWetTarget = (mPrecipFactor > 0.05f || targetHasFog)
                ? (preset.wetnessTarget * std::max(mPrecipFactor, mFogFactor * 0.5f))
                : 0.0f;
            const float wetRate = (activeWetTarget >= mWetness)
                ? (dt / std::max(transSec * 1.4f, 2.0f))
                : (dt / std::max(transSec * 3.0f, 6.0f));
            mWetness = approachLinear(mWetness, activeWetTarget, wetRate);

            const float activeSnowTarget = (mPrecipFactor > 0.05f) ? (preset.snowCoverTarget * mPrecipFactor) : 0.0f;
            const float snowRate = (activeSnowTarget >= mSnowCover)
                ? (dt / std::max(transSec * 2.0f, 3.0f))
                : (dt / std::max(transSec * 4.0f, 8.0f));
            mSnowCover = approachLinear(mSnowCover, activeSnowTarget, snowRate);
        }

        WeatherPhase phase = WeatherPhase::Clear;
        float phaseProgress = 0.0f;
        const float activePrecip = std::max(mCurRainRate * mPrecipFactor, mCurSnowRate * mPrecipFactor);
        if (activePrecip > 0.05f)
        {
            if (preset.thunderRate > 0.35f && mPrecipFactor > 0.70f)
            {
                phase = WeatherPhase::Storm;
            }
            else if (!targetHasPrecip)
            {
                phase = WeatherPhase::Clearing;
            }
            else
            {
                phase = WeatherPhase::Precipitation;
            }
            phaseProgress = mPrecipFactor;
        }
        else if (targetHasCloudWind && (mCloudWindFactor < 0.99f || targetHasPrecip))
        {
            phase = WeatherPhase::Gathering;
            phaseProgress = mCloudWindFactor;
        }
        else if (!targetHasCloudWind && (mCloudWindFactor > 0.05f || mFogFactor > 0.05f))
        {
            phase = WeatherPhase::Clearing;
            phaseProgress = 1.0f - std::max(mCloudWindFactor, mFogFactor);
        }
        else if (!targetHasPrecip && (mWetness > 0.03f || mSnowCover > 0.03f))
        {
            phase = WeatherPhase::Drying;
            phaseProgress = 1.0f - std::max(mWetness, mSnowCover);
        }
        else if (targetHasCloudWind)
        {
            phase = WeatherPhase::Gathering;
            phaseProgress = 1.0f;
        }

        // Phase 4: Deterministic storm/thunderstorm lightning trigger & flash decay
        mLightningFlashAgeSec = std::min(mLightningFlashAgeSec + dt, 10.0f);
        if (mLastPreset != cfg.targetPreset && preset.thunderRate >= 0.90f)
        {
            // Entering dedicated Thunderstorm triggers a dramatic opening lightning bolt promptly
            mLightningCooldownSec = std::min(mLightningCooldownSec, 2.2f);
        }
        const float effThunderRate = clamp01(mCurThunderRate * std::max(mPrecipFactor, (preset.thunderRate >= 0.90f) ? (mCloudWindFactor * 0.55f) : 0.0f));
        if (mManualLightningPending || (effThunderRate > 0.05f && dt > 0.0f))
        {
            mLightningCooldownSec -= dt;
            if (mManualLightningPending || mLightningCooldownSec <= 0.0f)
            {
                mManualLightningPending = false;
                ++mLightningBoltId;
                std::uint32_t h = static_cast<std::uint32_t>(mLightningBoltId * 2654435761u) ^
                                  (cfg.localSeed * 2246822519u);
                h ^= (h >> 15u);
                h *= 2246822519u;
                h ^= (h >> 13u);
                const float u0 = static_cast<float>(h & 0xFFFFu) / 65535.0f;
                const float u1 = static_cast<float>((h >> 16u) & 0xFFFFu) / 65535.0f;
                const float angleRad = u0 * 6.28318530718f;
                mLightningDirXY = {std::cos(angleRad), std::sin(angleRad)};
                const bool isHeavyThunderstorm = (effThunderRate >= 0.85f) || (preset.id == WeatherPresetId::Thunderstorm);
                mLightningBoltDistM = isHeavyThunderstorm
                    ? (250.0f + u1 * 1050.0f)  // 250m..1300m (0.7s..3.8s crisp close-to-mid thunder)
                    : (280.0f + u1 * 1820.0f); // 280m..2100m (0.8s..6.1s thunder delay)
                mLightningFlashAgeSec = 0.0f;
                const float baseInterval = isHeavyThunderstorm
                    ? 4.5f
                    : ((effThunderRate > 0.45f) ? 7.5f : 18.0f);
                mLightningCooldownSec = baseInterval + u1 * baseInterval * 1.15f;
            }
        }

        FiredodoWeatherFrameSnapshot out = buildSnapshotFromFactors(
            cfg, preset, mCloudWindFactor, mFogFactor, mPrecipFactor, mWetness, mSnowCover,
            phase, phaseProgress, mLiveTimeSec);
        if (dt > 0.0f)
        {
            auto wrapPositive = [](float v, float period) noexcept -> float {
                float r = std::fmod(v, period);
                return (r < 0.0f) ? (r + period) : r;
            };
            // Integrate monotonic forward drift so wind gusts & preset changes never snap or reverse clouds/rain!
            const float wx = std::clamp(out.windXY[0], -32.0f, 32.0f);
            const float wy = std::clamp(out.windXY[1], -32.0f, 32.0f);
            mAccumCloudDriftXY[0] = wrapPositive(mAccumCloudDriftXY[0] + wx * dt * 1.65f, 2048.0f);
            mAccumCloudDriftXY[1] = wrapPositive(mAccumCloudDriftXY[1] + wy * dt * 1.65f, 2048.0f);
            // Aerodynamic drag cap keeps rain & snow falling downward at a realistic diagonal slant
            // instead of blowing nearly horizontal in high wind presets (matched in VSWeatherPrecip).
            const float wMag = std::sqrt(wx * wx + wy * wy);
            const float pScale = (wMag > 1e-4f) ? (0.26f / (1.0f + wMag * 0.055f)) : 0.0f;
            mAccumPrecipWindDriftXY[0] = wrapPositive(mAccumPrecipWindDriftXY[0] + (wx * pScale) * dt, 2400.0f);
            mAccumPrecipWindDriftXY[1] = wrapPositive(mAccumPrecipWindDriftXY[1] + (wy * pScale) * dt, 2400.0f);
            const float rainSpeed = 3.8f + out.rainIntensity * 2.4f;
            const float snowSpeed = 0.55f + out.snowIntensity * 0.55f;
            mAccumRainFallOffsetM += rainSpeed * dt;
            mAccumSnowFallOffsetM += snowSpeed * dt;
            if (mAccumRainFallOffsetM > 65536.0f) mAccumRainFallOffsetM -= 65536.0f;
            if (mAccumSnowFallOffsetM > 65536.0f) mAccumSnowFallOffsetM -= 65536.0f;
        }
        out.cloudDriftXY = mAccumCloudDriftXY;
        out.precipWindDriftXY = mAccumPrecipWindDriftXY;
        out.precipRainFallOffsetM = mAccumRainFallOffsetM;
        out.precipSnowFallOffsetM = mAccumSnowFallOffsetM;
        return out;
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::evaluate(const WeatherDirectorConfig& cfg, float dtSec) noexcept
    {
        if (cfg.mode == WeatherMode::SharedEnvironment)
        {
            resetToSharedEnvironment();
            return mPublished;
        }

        if (cfg.mode == WeatherMode::EnhancedEep)
        {
            const FiredodoWeatherFrameSnapshot snap = evaluateEnhancedEep(cfg, dtSec);
            mLastMode = WeatherMode::EnhancedEep;
            mLastPreviewLocked = false;
            mLastFogBankEnabled = false;
            mLastCoastalFrontEnabled = false;
            mPublished = snap;
            return snap;
        }

        const FiredodoWeatherFrameSnapshot snap = cfg.previewLocked
            ? evaluatePhotoPreview(cfg)
            : evaluateLive(cfg, dtSec);

        mLastMode = cfg.mode;
        mLastPreset = cfg.targetPreset;
        mLastPreviewLocked = cfg.previewLocked;
        mLastPreviewTimeline01 = clamp01(cfg.previewTimeline01);
        mLastFogBaseZ = cfg.fogBaseZ;
        mLastFogScaleH = cfg.fogScaleHeightM;
        mLastVisibilityOverrideM = cfg.visibilityOverrideM;
        mLastFogBankEnabled = cfg.fogBankEnabled;
        mLastFogBankCenter = cfg.fogBankCenter;
        mLastCoastalFrontEnabled = cfg.coastalFrontEnabled;
        mPublished = snap;
        return snap;
    }

    void publishGlobalWeatherSnapshot(const FiredodoWeatherFrameSnapshot& snap) noexcept
    {
        std::lock_guard<std::mutex> lock(gGlobalWeatherSnapshotMutex);
        gGlobalWeatherSnapshot = snap;
    }

    FiredodoWeatherFrameSnapshot readGlobalWeatherSnapshot() noexcept
    {
        std::lock_guard<std::mutex> lock(gGlobalWeatherSnapshotMutex);
        return gGlobalWeatherSnapshot;
    }

    WeatherDirector& globalWeatherDirector() noexcept
    {
        return gGlobalWeatherDirector;
    }

#ifndef FIREDODO_WEATHER_STANDALONE
    FiredodoWeatherFrameSnapshot updateWeatherDirectorFromViewerSettings(
        float dtSec,
        float regionWindX,
        float regionWindY,
        float waterHeightZ) noexcept
    {
        static LLCachedControl<S32> modeCtrl(gSavedSettings, "WildfireWeatherMode", 0);
        static LLCachedControl<std::string> presetCtrl(gSavedSettings, "WildfireWeatherPreset", "clear");
        static LLCachedControl<std::string> profileCtrl(gSavedSettings, "WildfireWeatherClimateProfile", "manual");
        static LLCachedControl<S32> seedCtrl(gSavedSettings, "WildfireWeatherLocalSeed", 4815);
        static LLCachedControl<F32> enhStrCtrl(gSavedSettings, "WildfireEnhancedEepStrength", 0.75f);
        static LLCachedControl<F32> waterWaveCtrl(gSavedSettings, "WildfireWaterWaveStrength", 0.50f);
        static LLCachedControl<F32> waterGeoWaveCtrl(gSavedSettings, "WildfireWaterGeoWaveScale", 0.75f);
        static LLCachedControl<F32> waterFoamCtrl(gSavedSettings, "WildfireWaterShoreFoamStrength", 0.85f);
        static LLCachedControl<bool> volCloudsCtrl(gSavedSettings, "WildfireWeatherVolumetricClouds", true);
        static LLCachedControl<bool> weatherAudioCtrl(gSavedSettings, "WildfireWeatherAudioEnabled", true);
        static LLCachedControl<F32> weatherAudioVolCtrl(gSavedSettings, "WildfireWeatherAudioVolume", 0.75f);
        static LLCachedControl<F32> visCtrl(gSavedSettings, "WildfireWeatherVisibilityM", 0.0f);
        static LLCachedControl<F32> fogBaseZCtrl(gSavedSettings, "WildfireWeatherFogBaseZ", 22.0f);
        static LLCachedControl<F32> fogScaleHCtrl(gSavedSettings, "WildfireWeatherFogScaleHeight", 18.0f);
        static LLCachedControl<F32> transSecCtrl(gSavedSettings, "WildfireWeatherTransitionSec", 20.0f);
        static LLCachedControl<F32> rainScaleCtrl(gSavedSettings, "WildfireWeatherRainScale", 1.0f);
        static LLCachedControl<F32> wetnessScaleCtrl(gSavedSettings, "WildfireWeatherWetnessScale", 1.0f);
        static LLCachedControl<F32> snowCoverScaleCtrl(gSavedSettings, "WildfireWeatherSnowCoverScale", 1.0f);
        static LLCachedControl<F32> windScaleCtrl(gSavedSettings, "WildfireWeatherWindScale", 1.0f);
        static LLCachedControl<F32> windDirCtrl(gSavedSettings, "WildfireWeatherWindDirectionDeg", -1.0f);
        static LLCachedControl<bool> shelterCtrl(gSavedSettings, "WildfireWeatherShelterOcclusion", true);
        static LLCachedControl<bool> bankEnabledCtrl(gSavedSettings, "WildfireWeatherFogBankEnabled", false);
        static LLCachedControl<F32> bankXCtrl(gSavedSettings, "WildfireWeatherFogBankX", 128.0f);
        static LLCachedControl<F32> bankYCtrl(gSavedSettings, "WildfireWeatherFogBankY", 128.0f);
        static LLCachedControl<F32> bankZCtrl(gSavedSettings, "WildfireWeatherFogBankZ", 22.0f);
        static LLCachedControl<F32> bankExtXYCtrl(gSavedSettings, "WildfireWeatherFogBankExtentXY", 35.0f);
        static LLCachedControl<F32> bankExtZCtrl(gSavedSettings, "WildfireWeatherFogBankExtentZ", 12.0f);
        static LLCachedControl<F32> bankFadeCtrl(gSavedSettings, "WildfireWeatherFogBankFadeM", 10.0f);
        static LLCachedControl<F32> bankVisCtrl(gSavedSettings, "WildfireWeatherFogBankVisibilityM", 45.0f);
        static LLCachedControl<bool> frontEnabledCtrl(gSavedSettings, "WildfireWeatherCoastalFrontEnabled", false);
        static LLCachedControl<F32> frontXCtrl(gSavedSettings, "WildfireWeatherCoastalFrontX", 128.0f);
        static LLCachedControl<F32> frontYCtrl(gSavedSettings, "WildfireWeatherCoastalFrontY", 128.0f);
        static LLCachedControl<F32> frontHeadingCtrl(gSavedSettings, "WildfireWeatherCoastalFrontHeading", 45.0f);
        static LLCachedControl<F32> frontSpeedCtrl(gSavedSettings, "WildfireWeatherCoastalFrontSpeed", 6.0f);
        static LLCachedControl<F32> frontWidthCtrl(gSavedSettings, "WildfireWeatherCoastalFrontWidth", 45.0f);
        static LLCachedControl<bool> previewLockedCtrl(gSavedSettings, "WildfireWeatherPreviewLocked", false);
        static LLCachedControl<F32> previewTimelineCtrl(gSavedSettings, "WildfireWeatherPreviewTimeline", 0.5f);

        const S32 rawMode = static_cast<S32>(modeCtrl);
        if (rawMode <= 0)
        {
            // Fast zero-cost path when Use Shared Environment is active.
            WeatherDirector& dir = globalWeatherDirector();
            const FiredodoWeatherFrameSnapshot cur = dir.currentSnapshot();
            if (!cur.active && !cur.enhancedEepActive && cur.mode == WeatherMode::SharedEnvironment)
            {
                return cur;
            }
            dir.resetToSharedEnvironment();
            const FiredodoWeatherFrameSnapshot cleared = dir.currentSnapshot();
            publishGlobalWeatherSnapshot(cleared);
            return cleared;
        }

        WeatherDirectorConfig cfg{};
        cfg.mode = (rawMode == 1) ? WeatherMode::EnhancedEep : WeatherMode::PersonalWeather;
        cfg.targetPreset = parseWeatherPresetKey(static_cast<std::string>(presetCtrl));
        cfg.climateProfile = parseWeatherClimateProfileKey(static_cast<std::string>(profileCtrl));
        cfg.localSeed = static_cast<std::uint32_t>(std::max<S32>(0, static_cast<S32>(seedCtrl)));
        cfg.enhancedEepStrength = static_cast<float>(enhStrCtrl);
        cfg.waterWaveStrength = static_cast<float>(waterWaveCtrl);
        cfg.waterGeoWaveScale = static_cast<float>(waterGeoWaveCtrl);
        cfg.waterShoreFoamStrength = static_cast<float>(waterFoamCtrl);
        cfg.volumetricCloudsEnabled = static_cast<bool>(volCloudsCtrl);
        cfg.weatherAudioEnabled = static_cast<bool>(weatherAudioCtrl);
        cfg.weatherAudioVolume = static_cast<float>(weatherAudioVolCtrl);
        cfg.visibilityOverrideM = static_cast<float>(visCtrl);
        const float rawBaseZ = static_cast<float>(fogBaseZCtrl);
        cfg.fogBaseZ = std::isfinite(rawBaseZ) ? rawBaseZ : (waterHeightZ + 2.0f);
        cfg.fogScaleHeightM = static_cast<float>(fogScaleHCtrl);
        cfg.transitionSec = static_cast<float>(transSecCtrl);
        cfg.rainIntensityScale = static_cast<float>(rainScaleCtrl);
        cfg.wetnessScale = static_cast<float>(wetnessScaleCtrl);
        cfg.snowCoverScale = static_cast<float>(snowCoverScaleCtrl);
        cfg.windScale = static_cast<float>(windScaleCtrl);
        cfg.windDirectionDeg = static_cast<float>(windDirCtrl);
        cfg.shelterOcclusionEnabled = static_cast<bool>(shelterCtrl);

        cfg.fogBankEnabled = static_cast<bool>(bankEnabledCtrl);
        cfg.fogBankCenter = {
            static_cast<float>(bankXCtrl),
            static_cast<float>(bankYCtrl),
            static_cast<float>(bankZCtrl)};
        const float extXY = static_cast<float>(bankExtXYCtrl);
        cfg.fogBankHalfExtents = {extXY, extXY, static_cast<float>(bankExtZCtrl)};
        cfg.fogBankFadeM = static_cast<float>(bankFadeCtrl);
        cfg.fogBankVisibilityM = static_cast<float>(bankVisCtrl);
        cfg.fogBankScaleHeightM = std::max(2.0f, static_cast<float>(bankExtZCtrl));

        cfg.coastalFrontEnabled = static_cast<bool>(frontEnabledCtrl);
        cfg.coastalFrontOriginXY = {static_cast<float>(frontXCtrl), static_cast<float>(frontYCtrl)};
        cfg.coastalFrontHeadingDeg = static_cast<float>(frontHeadingCtrl);
        cfg.coastalFrontSpeedMs = static_cast<float>(frontSpeedCtrl);
        cfg.coastalFrontHalfWidthM = static_cast<float>(frontWidthCtrl);

        cfg.previewLocked = static_cast<bool>(previewLockedCtrl);
        cfg.previewTimeline01 = static_cast<float>(previewTimelineCtrl);
        cfg.regionWindXY = {regionWindX, regionWindY};

        const FiredodoWeatherFrameSnapshot snap = globalWeatherDirector().evaluate(cfg, dtSec);
        publishGlobalWeatherSnapshot(snap);
        return snap;
    }
#endif
} // namespace firedodo_weather
