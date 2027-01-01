// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_weather_director.cpp
 * @brief Local client-side Weather Director implementation and viewer settings bridge.
 */

#ifndef FIREDODO_WEATHER_STANDALONE
#include "llviewerprecompiledheaders.h"
#include "llagentcamera.h"
#include "lldir.h"
#include "lldiriterator.h"
#include "llenvironment.h"
#include "llfile.h"
#include "llsdserialize.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#endif

#include "firedodo_weather_director.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <random>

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
            if (std::fabs(edge1 - edge0) <= 1e-6f)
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

        // Datadriven weather preset table matching doc/firedodo_vadersystem_plan_2026-12-12.md (Section 2 & 9B+)
        // plus Phase 6 default air temperature (baseTempC).
        // The last line of each: seaWindMs, baseTempC, hailRate.
        constexpr std::array<WeatherPresetParams, static_cast<std::size_t>(WeatherPresetId::Count)> kWeatherPresets = {{
            // Clear
            {WeatherPresetId::Clear, "clear", "Clear",
             0.10f, 0.00f, 1.0f, 0.05f, 0.00f, 0.75f, 0.00f, 0.00f, 0.0f, 24.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.00f,
             1.5f, 18.0f, 0.00f},
            // Partly Cloudy — a fair day: the haze is only seen far away
            {WeatherPresetId::PartlyCloudy, "partly_cloudy", "Partly Cloudy",
             0.45f, 0.10f, 2.5f, 0.15f, 0.00f, 0.75f, 0.00f, 0.00f, 3000.0f, 40.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.15f,
             3.0f, 15.0f, 0.00f},
            // Overcast
            {WeatherPresetId::Overcast, "overcast", "Overcast",
             0.90f, 0.38f, 3.5f, 0.20f, 0.00f, 0.75f, 0.00f, 0.00f, 420.0f, 48.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.52f,
             4.0f, 12.0f, 0.00f},
            // Morning Fog — almost no wind, near-glassy water
            {WeatherPresetId::Fog, "fog", "Morning Fog",
             0.65f, 0.22f, 0.5f, 0.05f, 0.00f, 0.75f, 0.00f, 0.00f, 75.0f, 14.0f, 2.0f, 0.25f, 0.00f, 0.00f, 0.34f,
             0.5f, 6.0f, 0.00f},
            // Drizzle
            {WeatherPresetId::Drizzle, "drizzle", "Drizzle",
             0.80f, 0.42f, 2.0f, 0.15f, 0.25f, 0.65f, 0.00f, 0.00f, 260.0f, 44.0f, 2.0f, 0.45f, 0.00f, 0.00f, 0.48f,
             3.5f, 11.0f, 0.00f},
            // Rain — a fresh breeze, a few whitecaps
            {WeatherPresetId::Rain, "rain", "Rain",
             0.95f, 0.58f, 5.0f, 0.35f, 0.65f, 1.00f, 0.00f, 0.00f, 165.0f, 56.0f, 2.0f, 0.85f, 0.00f, 0.00f, 0.68f,
             6.5f, 10.0f, 0.00f},
            // Storm — waves of about a metre that break, foam streaks along the wind (no auto thunder/lightning).
            // A storm at sea is clear air with rain in it: 1000 m keeps the waves and the horizon in the picture.
            {WeatherPresetId::Storm, "storm", "Storm",
             1.00f, 0.78f, 14.0f, 0.80f, 1.00f, 1.35f, 0.00f, 0.00f, 1000.0f, 68.0f, 2.0f, 1.00f, 0.00f, 0.00f, 0.82f,
             20.5f, 13.0f, 0.00f},
            // Sleet
            {WeatherPresetId::Sleet, "sleet", "Sleet",
             0.95f, 0.55f, 7.0f, 0.45f, 0.40f, 0.90f, 0.35f, 0.45f, 140.0f, 50.0f, 2.0f, 0.75f, 0.25f, 0.00f, 0.65f,
             8.0f, 0.4f, 0.00f},
            // Light Snow
            {WeatherPresetId::LightSnow, "light_snow", "Light Snow",
             0.80f, 0.25f, 1.5f, 0.15f, 0.00f, 0.75f, 0.28f, 0.80f, 360.0f, 45.0f, 2.0f, 0.00f, 0.25f, 0.00f, 0.40f,
             2.5f, -3.5f, 0.00f},
            // Heavy Snow
            {WeatherPresetId::HeavySnow, "heavy_snow", "Heavy Snow",
             0.98f, 0.38f, 4.5f, 0.35f, 0.00f, 0.75f, 0.75f, 0.65f, 125.0f, 52.0f, 2.0f, 0.00f, 0.85f, 0.00f, 0.62f,
             6.0f, -7.0f, 0.00f},
            // Blizzard (intense snowstorm & whiteout gusts, no thunder/lightning in snow!)
            {WeatherPresetId::Blizzard, "blizzard", "Blizzard",
             1.00f, 0.52f, 16.0f, 0.90f, 0.00f, 0.75f, 1.00f, 0.95f, 200.0f, 40.0f, 2.0f, 0.00f, 1.00f, 0.00f, 0.76f,
             21.0f, -14.0f, 0.00f},
            // Thunderstorm
            {WeatherPresetId::Thunderstorm, "thunderstorm", "Thunderstorm",
             1.00f, 0.86f, 15.0f, 0.85f, 1.00f, 1.45f, 0.00f, 0.00f, 1000.0f, 72.0f, 2.0f, 1.00f, 0.00f, 1.00f, 0.88f,
             22.0f, 24.0f, 0.00f},
            // Hail (cold squall with hard falling ice pellets and rain wash; no snow blanket, no auto thunder/lightning)
            {WeatherPresetId::Hail, "hail", "Hail",
             1.00f, 0.80f, 12.5f, 0.72f, 0.55f, 1.15f, 0.00f, 0.00f, 800.0f, 60.0f, 2.0f, 0.90f, 0.00f, 0.00f, 0.82f,
             15.0f, 3.5f, 1.00f},
        }};

        inline float computeAutoTargetTempC(
            const WeatherDirectorConfig& cfg,
            const WeatherPresetParams& preset) noexcept
        {
            const float sunSin = sanitizeRange(cfg.sunElevationSin, -1.0f, 1.0f, 0.50f);
            // Smooth diurnal delta from sun elevation: ~ -4.0 C pre-dawn/night, ~ +4.5 C midday, damped by clouds.
            const float dayT = clamp01((sunSin + 0.35f) / 1.15f);
            const float rawDiurnal = -4.0f + 8.5f * (dayT * dayT * (3.0f - 2.0f * dayT));
            const float cloudDamp = 1.0f - clamp01(preset.cloudCoverage) * 0.45f;
            const float diurnal = rawDiurnal * cloudDamp;

            float targetC = preset.baseTempC;
            switch (cfg.climateProfile)
            {
                case WeatherClimateProfile::NordicCoast:
                    targetC = 6.0f + (preset.baseTempC - 14.0f) * 0.55f + diurnal * 0.85f;
                    break;
                case WeatherClimateProfile::Temperate:
                    targetC = 16.0f + (preset.baseTempC - 14.0f) * 0.60f + diurnal;
                    break;
                case WeatherClimateProfile::AlpineWinter:
                    targetC = -7.0f + (preset.baseTempC - 14.0f) * 0.45f + diurnal * 0.80f;
                    break;
                case WeatherClimateProfile::AridHeat:
                    targetC = 33.0f + (preset.baseTempC - 14.0f) * 0.35f + diurnal * 1.45f;
                    break;
                case WeatherClimateProfile::Manual:
                default:
                {
                    const float dScale = (preset.id == WeatherPresetId::Sleet) ? 0.20f : 0.60f;
                    targetC = preset.baseTempC + diurnal * dScale;
                    break;
                }
            }
            return std::clamp(targetC, -25.0f, 45.0f);
        }

        inline float computeFeelsLikeTempC(
            float tempC,
            float windSpeedMs,
            float humidityHint01) noexcept
        {
            const float t = sanitizeRange(tempC, -25.0f, 45.0f, 16.0f);
            const float wKmh = std::max(0.0f, sanitizeRange(windSpeedMs, 0.0f, 50.0f, 0.0f) * 3.6f);
            if (t <= 10.0f && wKmh >= 4.8f)
            {
                const float vPow = std::pow(wKmh, 0.16f);
                const float wc = 13.12f + 0.6215f * t - 11.37f * vPow + 0.3965f * t * vPow;
                return std::clamp(wc, -45.0f, t);
            }
            if (t >= 26.0f)
            {
                const float hum = clamp01(humidityHint01);
                const float breezeCool = std::min(wKmh * 0.06f, 2.5f);
                const float hi = t + (t - 26.0f) * (0.14f + 0.24f * hum) - breezeCool;
                return std::clamp(hi, t - 3.0f, 55.0f);
            }
            return t;
        }

        inline void resolveThermalPrecipTargets(
            const WeatherPresetParams& preset,
            float tempC,
            bool phaseCoupling,
            float& outRainRate,
            float& outSnowRate,
            float& outWetTarget,
            float& outSnowTarget,
            float& outSnowSwirl) noexcept
        {
            outRainRate = preset.rainRate;
            outSnowRate = preset.snowRate;
            outWetTarget = preset.wetnessTarget;
            outSnowTarget = preset.snowCoverTarget;
            outSnowSwirl = preset.snowSwirl;
            if (!phaseCoupling)
            {
                return;
            }
            if (preset.hailRate > 0.0f)
            {
                // Preserve Hail character across cool/mild temperatures (-4..+22 C) instead of collapsing into plain rain.
                return;
            }
            const float totalPrecip = clamp01(std::max(preset.rainRate, preset.snowRate) +
                std::min(preset.rainRate, preset.snowRate) * 0.85f);
            if (totalPrecip <= 1e-3f)
            {
                return;
            }
            const float snowFrac = 1.0f - smoothstep01(-1.5f, 2.5f, tempC);
            outSnowRate = totalPrecip * snowFrac;
            outRainRate = totalPrecip * (1.0f - snowFrac);
            if (snowFrac >= 0.99f)
            {
                outSnowTarget = std::max(preset.snowCoverTarget, clamp01(totalPrecip * 0.92f));
                outWetTarget = 0.0f;
                outSnowSwirl = std::max(preset.snowSwirl, clamp01(0.42f + preset.windGustiness * 0.55f));
            }
            else if (snowFrac <= 0.01f)
            {
                outWetTarget = std::max(preset.wetnessTarget, clamp01(totalPrecip * 0.92f));
                outSnowTarget = 0.0f;
            }
            else
            {
                // Mixed Sleet transition around 0 C
                outWetTarget = std::max(preset.wetnessTarget, clamp01(totalPrecip * (1.0f - snowFrac * 0.45f)));
                outSnowTarget = std::max(preset.snowCoverTarget * snowFrac, clamp01(totalPrecip * snowFrac * 0.65f));
                outSnowSwirl = std::max(preset.snowSwirl, 0.45f);
            }
        }

        constexpr float kCalmSeaWindMs = 1.5f;

        inline SeaControls seaControlsFrom(const WeatherDirectorConfig& cfg) noexcept
        {
            SeaControls c{};
            c.waves = cfg.waterWaveStrength;
            c.length = cfg.waterWaveLengthScale;
            c.choppiness = cfg.waterWaveSteepnessScale;
            c.whitecaps = cfg.waterWhitecapStrength;
            c.swell = std::isfinite(cfg.waterWaveCrossSwell) ? cfg.waterWaveCrossSwell : -1.0f;
            return c;
        }

        inline bool resolveEnhancedWaterEnabled(const WeatherDirectorConfig& cfg) noexcept
        {
            if (cfg.enhancedWater == EnhancedWaterChoice::On)
            {
                return true;
            }
            if (cfg.enhancedWater == EnhancedWaterChoice::Off)
            {
                return false;
            }
            return cfg.mode != WeatherMode::SharedEnvironment;
        }

        // Fills in the sea of a snapshot. seaWindMs is what the weather gives; the user's own sea state wins.
        // lengthFactor is what the climate profile, or the ripples of the region, do to the length of the waves.
        inline void setSea(
            FiredodoWeatherFrameSnapshot& out,
            const WeatherDirectorConfig& cfg,
            float seaWindMs,
            float lengthFactor) noexcept
        {
            const float wind = (std::isfinite(cfg.waterSeaState) && cfg.waterSeaState >= 0.0f)
                ? seaWindForLevel(cfg.waterSeaState)
                : sanitizeRange(seaWindMs, 0.0f, 24.0f, 1.5f);
            // In steps, so that the spectrum is worked out again only now and then while the weather changes.
            out.seaWindMs = std::round(wind * 10.0f) * 0.1f;
            out.sea = regionSeaState(out.seaWindMs, seaControlsFrom(cfg), std::round(lengthFactor * 50.0f) * 0.02f);
        }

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
               std::isfinite(waterWavePhaseTimeSec) &&
               finiteRange(seaWindMs, 0.0f, 24.5f) &&
               std::isfinite(seaDirXY[0]) && std::isfinite(seaDirXY[1]) &&
               seaStateValid(sea) &&
               finiteRange(sunlightScale, 0.05f, 2.0f) &&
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
               finiteRange(hailIntensity, 0.0f, 1.0f) &&
               finiteRange(wetness, 0.0f, 1.0f) &&
               finiteRange(snowCover, 0.0f, 1.0f) &&
               std::isfinite(windXY[0]) && std::isfinite(windXY[1]) &&
               finiteRange(windGustiness, 0.0f, 1.0f) &&
               finiteRange(fogBankExtinction, 0.0f, 1.0f) &&
               finiteRange(fogBankFadeM, 0.1f, 500.0f) &&
               finiteRange(fogBankScaleHeight, 0.5f, 2000.0f) &&
               finiteRange(coastalFrontHalfWidth, 2.0f, 1000.0f) &&
               finiteRange(temperatureC, -30.0f, 55.0f) &&
               finiteRange(feelsLikeC, -60.0f, 70.0f) &&
               finiteRange(frostCover, 0.0f, 1.0f) &&
               finiteRange(iceFreeze, 0.0f, 1.0f) &&
               finiteRange(heatHazeIntensity, 0.0f, 2.0f) &&
               finiteRange(heatSteamIntensity, 0.0f, 1.0f) &&
               finiteRange(diamondDustIntensity, 0.0f, 1.0f) &&
               finiteRange(snowPowderFactor, 0.0f, 1.0f);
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
        if (key == "arid_heat")     return WeatherClimateProfile::AridHeat;
        return WeatherClimateProfile::Manual;
    }

    const char* weatherClimateProfileKey(WeatherClimateProfile id) noexcept
    {
        switch (id)
        {
            case WeatherClimateProfile::NordicCoast:  return "nordic_coast";
            case WeatherClimateProfile::Temperate:    return "temperate";
            case WeatherClimateProfile::AlpineWinter: return "alpine_winter";
            case WeatherClimateProfile::AridHeat:     return "arid_heat";
            case WeatherClimateProfile::Manual:
            default:                                  return "manual";
        }
    }

    bool isWeatherPresetCompatibleWithClimate(WeatherPresetId preset, WeatherClimateProfile profile) noexcept
    {
        if (profile == WeatherClimateProfile::Manual)
        {
            return true;
        }
        switch (preset)
        {
            case WeatherPresetId::Clear:
            case WeatherPresetId::PartlyCloudy:
            case WeatherPresetId::Overcast:
            case WeatherPresetId::Fog:
                return true;
            case WeatherPresetId::Drizzle:
            case WeatherPresetId::Rain:
            case WeatherPresetId::Storm:
            case WeatherPresetId::Thunderstorm:
                return profile != WeatherClimateProfile::AlpineWinter;
            case WeatherPresetId::Hail:
                return profile != WeatherClimateProfile::AlpineWinter &&
                       profile != WeatherClimateProfile::AridHeat;
            case WeatherPresetId::Sleet:
            case WeatherPresetId::LightSnow:
            case WeatherPresetId::HeavySnow:
            case WeatherPresetId::Blizzard:
                return profile != WeatherClimateProfile::AridHeat &&
                       profile != WeatherClimateProfile::Temperate;
            default:
                return true;
        }
    }

    WeatherClimateProfile recommendedClimateForPreset(WeatherPresetId preset) noexcept
    {
        switch (preset)
        {
            case WeatherPresetId::Drizzle:
            case WeatherPresetId::Rain:
            case WeatherPresetId::Storm:
            case WeatherPresetId::Thunderstorm:
            case WeatherPresetId::Hail:
                return WeatherClimateProfile::Temperate;
            case WeatherPresetId::Sleet:
            case WeatherPresetId::LightSnow:
            case WeatherPresetId::HeavySnow:
            case WeatherPresetId::Blizzard:
                return WeatherClimateProfile::AlpineWinter;
            default:
                return WeatherClimateProfile::Manual;
        }
    }

    WeatherPresetId recommendedPresetForClimate(WeatherClimateProfile profile, WeatherPresetId currentPreset) noexcept
    {
        if (isWeatherPresetCompatibleWithClimate(currentPreset, profile))
        {
            return currentPreset;
        }
        return (profile == WeatherClimateProfile::AridHeat)
            ? WeatherPresetId::Clear
            : WeatherPresetId::Overcast;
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

    const char* weatherScheduleClockModeKey(WeatherScheduleClockMode mode) noexcept
    {
        switch (mode)
        {
        case WeatherScheduleClockMode::LocalRealTime:     return "local_time";
        case WeatherScheduleClockMode::LocalCycle:        return "local_cycle";
        case WeatherScheduleClockMode::ActiveEepDayCycle: return "eep_day";
        default:                                          return "local_time";
        }
    }

    const char* weatherScheduleClockModeDisplayName(WeatherScheduleClockMode mode) noexcept
    {
        switch (mode)
        {
        case WeatherScheduleClockMode::LocalRealTime:     return "Local 24h Clock";
        case WeatherScheduleClockMode::LocalCycle:        return "Compressed Local Cycle";
        case WeatherScheduleClockMode::ActiveEepDayCycle: return "Active EEP Day Cycle";
        default:                                          return "Local 24h Clock";
        }
    }

    WeatherScheduleClockMode parseWeatherScheduleClockModeKey(std::string_view key) noexcept
    {
        if (key == "local_cycle" || key == "cycle")
        {
            return WeatherScheduleClockMode::LocalCycle;
        }
        if (key == "eep_day" || key == "eep")
        {
            return WeatherScheduleClockMode::ActiveEepDayCycle;
        }
        return WeatherScheduleClockMode::LocalRealTime;
    }

    const char* weatherRandomPoolKey(WeatherRandomPool pool) noexcept
    {
        switch (pool)
        {
        case WeatherRandomPool::All:          return "all";
        case WeatherRandomPool::FairMild:     return "fair_mild";
        case WeatherRandomPool::NordicCoast:  return "nordic_coast";
        case WeatherRandomPool::RainAndStorm: return "rain_storm";
        case WeatherRandomPool::Winter:       return "winter";
        case WeatherRandomPool::CustomMask:   return "custom";
        default:                              return "nordic_coast";
        }
    }

    const char* weatherRandomPoolDisplayName(WeatherRandomPool pool) noexcept
    {
        switch (pool)
        {
        case WeatherRandomPool::All:          return "All Weather";
        case WeatherRandomPool::FairMild:     return "Fair / Mild";
        case WeatherRandomPool::NordicCoast:  return "Nordic Coast";
        case WeatherRandomPool::RainAndStorm: return "Rain & Storm";
        case WeatherRandomPool::Winter:       return "Winter & Snow";
        case WeatherRandomPool::CustomMask:   return "Custom Pool";
        default:                              return "Nordic Coast";
        }
    }

    WeatherRandomPool parseWeatherRandomPoolKey(std::string_view key) noexcept
    {
        if (key == "all")          return WeatherRandomPool::All;
        if (key == "fair_mild")    return WeatherRandomPool::FairMild;
        if (key == "nordic_coast") return WeatherRandomPool::NordicCoast;
        if (key == "rain_storm")   return WeatherRandomPool::RainAndStorm;
        if (key == "winter")       return WeatherRandomPool::Winter;
        if (key == "custom")       return WeatherRandomPool::CustomMask;
        return WeatherRandomPool::NordicCoast;
    }

    std::uint32_t weatherRandomPoolPresetMask(WeatherRandomPool pool, std::uint32_t customMask) noexcept
    {
        auto bit = [](WeatherPresetId id) constexpr noexcept -> std::uint32_t {
            return 1u << static_cast<std::uint32_t>(id);
        };
        constexpr std::uint32_t kAllMask = (1u << static_cast<std::uint32_t>(WeatherPresetId::Count)) - 1u;
        switch (pool)
        {
        case WeatherRandomPool::All:
            return kAllMask;
        case WeatherRandomPool::FairMild:
            return bit(WeatherPresetId::Clear) |
                   bit(WeatherPresetId::PartlyCloudy) |
                   bit(WeatherPresetId::Overcast) |
                   bit(WeatherPresetId::Fog);
        case WeatherRandomPool::NordicCoast:
            return bit(WeatherPresetId::Clear) |
                   bit(WeatherPresetId::PartlyCloudy) |
                   bit(WeatherPresetId::Overcast) |
                   bit(WeatherPresetId::Fog) |
                   bit(WeatherPresetId::Drizzle) |
                   bit(WeatherPresetId::Rain) |
                   bit(WeatherPresetId::Storm) |
                   bit(WeatherPresetId::Thunderstorm) |
                   bit(WeatherPresetId::Hail);
        case WeatherRandomPool::RainAndStorm:
            return bit(WeatherPresetId::Overcast) |
                   bit(WeatherPresetId::Drizzle) |
                   bit(WeatherPresetId::Rain) |
                   bit(WeatherPresetId::Storm) |
                   bit(WeatherPresetId::Thunderstorm) |
                   bit(WeatherPresetId::Hail);
        case WeatherRandomPool::Winter:
            return bit(WeatherPresetId::Clear) |
                   bit(WeatherPresetId::PartlyCloudy) |
                   bit(WeatherPresetId::Overcast) |
                   bit(WeatherPresetId::Fog) |
                   bit(WeatherPresetId::Sleet) |
                   bit(WeatherPresetId::LightSnow) |
                   bit(WeatherPresetId::HeavySnow) |
                   bit(WeatherPresetId::Blizzard);
        case WeatherRandomPool::CustomMask:
        {
            const std::uint32_t masked = customMask & kAllMask;
            return (masked != 0u) ? masked : bit(WeatherPresetId::Clear);
        }
        default:
            return kAllMask;
        }
    }

    void normalizeWeatherSchedule(WeatherSchedule& ioSchedule) noexcept
    {
        if (ioSchedule.name.empty())
        {
            ioSchedule.name = "Custom Schedule";
        }
        if (static_cast<std::uint8_t>(ioSchedule.clockMode) >= static_cast<std::uint8_t>(WeatherScheduleClockMode::Count))
        {
            ioSchedule.clockMode = WeatherScheduleClockMode::LocalRealTime;
        }
        ioSchedule.cycleHours = sanitizeRange(ioSchedule.cycleHours, 0.25f, 24.0f, 2.0f);

        constexpr std::uint32_t kAllMask = (1u << static_cast<std::uint32_t>(WeatherPresetId::Count)) - 1u;
        for (auto& e : ioSchedule.entries)
        {
            if (e.startMinute >= 1440u)
            {
                e.startMinute = static_cast<std::uint16_t>(e.startMinute % 1440u);
            }
            if (static_cast<std::uint8_t>(e.fixedPreset) >= static_cast<std::uint8_t>(WeatherPresetId::Count))
            {
                e.fixedPreset = WeatherPresetId::Clear;
            }
            if (static_cast<std::uint8_t>(e.randomPool) >= static_cast<std::uint8_t>(WeatherRandomPool::Count))
            {
                e.randomPool = WeatherRandomPool::NordicCoast;
            }
            e.customPresetMask &= kAllMask;
            if (e.customPresetMask == 0u)
            {
                e.customPresetMask = kAllMask;
            }
            e.randomIntervalMin = std::clamp<std::uint16_t>(e.randomIntervalMin, 1u, 180u);
            e.targetTempC = sanitizeRange(e.targetTempC, -25.0f, 45.0f, 16.0f);
        }

        std::stable_sort(
            ioSchedule.entries.begin(),
            ioSchedule.entries.end(),
            [](const WeatherScheduleEntry& a, const WeatherScheduleEntry& b) noexcept {
                return a.startMinute < b.startMinute;
            });

        // Deduplicate identical startMinute slots (keep latest edited entry)
        std::vector<WeatherScheduleEntry> dedup;
        dedup.reserve(std::min<std::size_t>(ioSchedule.entries.size(), 24u));
        for (const auto& e : ioSchedule.entries)
        {
            if (!dedup.empty() && dedup.back().startMinute == e.startMinute)
            {
                dedup.back() = e;
            }
            else if (dedup.size() < 24u)
            {
                dedup.push_back(e);
            }
        }
        ioSchedule.entries = std::move(dedup);
    }

    WeatherSchedule makeBuiltInWeatherSchedule(std::string_view templateName)
    {
        WeatherSchedule s{};
        if (templateName == "Summer Showers")
        {
            s.name = "Summer Showers";
            s.clockMode = WeatherScheduleClockMode::LocalRealTime;
            s.cycleHours = 2.0f;
            s.entries = {
                {360u,  false, WeatherPresetId::Clear, WeatherRandomPool::FairMild,     0x1FFFu, 15u}, // 06:00 Clear
                {660u,  true,  WeatherPresetId::Clear, WeatherRandomPool::FairMild,     0x1FFFu, 20u}, // 11:00 Random Fair/Mild
                {840u,  true,  WeatherPresetId::Rain,  WeatherRandomPool::RainAndStorm, 0x1FFFu, 12u}, // 14:00 Random Rain & Storm
                {1110u, false, WeatherPresetId::Clear, WeatherRandomPool::FairMild,     0x1FFFu, 15u}, // 18:30 Clear
            };
        }
        else if (templateName == "Winter Cycle")
        {
            s.name = "Winter Cycle";
            s.clockMode = WeatherScheduleClockMode::LocalRealTime;
            s.cycleHours = 2.0f;
            s.entries = {
                {300u,  false, WeatherPresetId::Fog,          WeatherRandomPool::Winter, 0x1FFFu, 15u}, // 05:00 Morning Fog
                {480u,  true,  WeatherPresetId::LightSnow,    WeatherRandomPool::Winter, 0x1FFFu, 15u}, // 08:00 Random Winter
                {1140u, false, WeatherPresetId::LightSnow,    WeatherRandomPool::Winter, 0x1FFFu, 15u}, // 19:00 Light Snow
                {1380u, false, WeatherPresetId::PartlyCloudy, WeatherRandomPool::Winter, 0x1FFFu, 15u}, // 23:00 Partly Cloudy
            };
        }
        else
        {
            s.name = "Nordic Day";
            s.clockMode = WeatherScheduleClockMode::LocalRealTime;
            s.cycleHours = 2.0f;
            s.entries = {
                {330u,  false, WeatherPresetId::Fog,          WeatherRandomPool::NordicCoast, 0x1FFFu, 15u}, // 05:30 Morning Fog
                {510u,  true,  WeatherPresetId::PartlyCloudy, WeatherRandomPool::NordicCoast, 0x1FFFu, 15u}, // 08:30 Random Nordic Coast
                {1050u, false, WeatherPresetId::Clear,        WeatherRandomPool::NordicCoast, 0x1FFFu, 15u}, // 17:30 Evening Sun
                {1320u, false, WeatherPresetId::PartlyCloudy, WeatherRandomPool::NordicCoast, 0x1FFFu, 15u}, // 22:00 Partly Cloudy
            };
        }
        normalizeWeatherSchedule(s);
        return s;
    }

    std::vector<std::string> getBuiltInWeatherScheduleNames()
    {
        return {"Nordic Day", "Summer Showers", "Winter Cycle"};
    }

    std::string sanitizeWeatherScheduleFileStem(std::string_view name)
    {
        std::string out;
        out.reserve(std::min<std::size_t>(name.size(), 64u));
        bool lastWasUnderscore = false;
        for (char c : name)
        {
            const unsigned char uc = static_cast<unsigned char>(c);
            if (std::isalnum(uc) || c == '-' || c == '_')
            {
                out.push_back(c);
                lastWasUnderscore = false;
            }
            else if (c == ' ')
            {
                if (!out.empty() && !lastWasUnderscore)
                {
                    out.push_back('_');
                    lastWasUnderscore = true;
                }
            }
            if (out.size() >= 60u)
            {
                break;
            }
        }
        while (!out.empty() && (out.back() == '_' || out.back() == '-'))
        {
            out.pop_back();
        }
        if (out.empty())
        {
            return "Custom_Schedule";
        }
        return out;
    }

    std::string formatScheduleDayMinuteHHMM(float dayMinute)
    {
        float m = std::isfinite(dayMinute) ? std::fmod(dayMinute, 1440.0f) : 0.0f;
        if (m < 0.0f)
        {
            m += 1440.0f;
        }
        const int totalMin = std::clamp(static_cast<int>(std::floor(m + 1e-4f)), 0, 1439);
        const int hh = totalMin / 60;
        const int mm = totalMin % 60;
        char buf[16] = {};
        std::snprintf(buf, sizeof(buf), "%02d:%02d", hh, mm);
        return std::string(buf);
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

        const float blendW = clamp01(snap.cloudBlendWeight);
        const float targetCloudCov = clamp01(snap.cloudCoverage);
        const float darkFactor = 1.0f - clamp01(snap.cloudDarkness) * 0.55f * blendW;

        const float flashAmbientPulse = clamp01(snap.lightningFlashIntensity);
        static constexpr float kLightningTint[3] = {0.30f, 0.36f, 0.48f};
        for (std::size_t i = 0u; i < 3u; ++i)
        {
            ioLighting.ambientRgb[i] = std::max(0.0f, ioLighting.ambientRgb[i] + flashAmbientPulse * kLightningTint[i]);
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
        mCurrentTempC = 16.0f;
        mTempInitialized = false;
        mFrostCover = 0.0f;
        mIceFreeze = 0.0f;
        mHasSeaAngle = false;
        mAccumWavePhaseTimeSec = 0.0;
        mCoastalFrontElapsedSec = 0.0f;
        mCurCloudCoverage = 0.10f;
        mCurCloudDarkness = 0.0f;
        mCurSunlightDim = 0.0f;
        mCurWindSpeed = 1.0f;
        mCurWindGust = 0.05f;
        mCurFogExtinction = 0.0f;
        mCurRainRate = 0.0f;
        mCurRainDropSize = 0.75f;
        mCurSnowRate = 0.0f;
        mCurSnowSwirl = 0.0f;
        mCurHailRate = 0.0f;
        mCurThunderRate = 0.0f;
        mCurSeaWind = kCalmSeaWindMs;
        mLightningCooldownSec = 6.0f;
        mLightningFlashAgeSec = 10.0f;
        mManualLightningPending = false;
        ++mThunderCancelSerial;
        mAccumCloudDriftXY = {0.0f, 0.0f};
        mAccumPrecipWindDriftXY = {0.0f, 0.0f};
        mAccumSpindriftDriftXY = {0.0f, 0.0f};
        mAccumDiamondDustDriftXY = {0.0f, 0.0f};
        mAccumRainFallOffsetM = 0.0f;
        mAccumSnowFallOffsetM = 0.0f;
        mAccumHailFallOffsetM = 0.0f;
        mLastScheduleEnabled = false;
        mScheduleCycleExplicitJump = false;
        mScheduleLastSlotIndex = -1;
        mScheduleLastSlotIsRandom = false;
        mScheduleRandomTimerSec = 0.0f;
        mScheduleRollNowPending = false;
        clearLocalZoneShifts();

        mPublished = FiredodoWeatherFrameSnapshot{};
        mPublished.historyResetSerial = mHistoryResetSerial;
    }

    void WeatherDirector::shiftLocalZonesForRegionCrossing(float shiftX, float shiftY) noexcept
    {
        if (!std::isfinite(shiftX) || !std::isfinite(shiftY))
        {
            return;
        }
        std::lock_guard<std::mutex> lock(mLocalZoneShiftMutex);
        mFogBankRegionShiftXY[0] -= shiftX;
        mFogBankRegionShiftXY[1] -= shiftY;
        mFrontRegionShiftXY[0] -= shiftX;
        mFrontRegionShiftXY[1] -= shiftY;
    }

    void WeatherDirector::clearLocalZoneShifts() noexcept
    {
        std::lock_guard<std::mutex> lock(mLocalZoneShiftMutex);
        mFogBankRegionShiftXY = {0.0f, 0.0f};
        mFrontRegionShiftXY = {0.0f, 0.0f};
        mHasLastRawZoneOrigins = false;
    }

    void WeatherDirector::setActiveSchedule(WeatherSchedule schedule)
    {
        normalizeWeatherSchedule(schedule);
        std::lock_guard<std::mutex> lock(mScheduleMutex);
        mActiveSchedule = std::move(schedule);
        mScheduleInitialized = true;
        ++mScheduleRevision;
    }

    WeatherSchedule WeatherDirector::getActiveSchedule() const
    {
        std::lock_guard<std::mutex> lock(mScheduleMutex);
        if (!mScheduleInitialized)
        {
            return makeBuiltInWeatherSchedule("Nordic Day");
        }
        return mActiveSchedule;
    }

    bool WeatherDirector::hasActiveSchedule() const noexcept
    {
        std::lock_guard<std::mutex> lock(mScheduleMutex);
        return mScheduleInitialized;
    }

    void WeatherDirector::requestScheduleRandomRollNow() noexcept
    {
        std::lock_guard<std::mutex> lock(mScheduleMutex);
        mScheduleRollNowPending = true;
    }

    void WeatherDirector::jumpLocalCycleToMinute(float dayMinute) noexcept
    {
        std::lock_guard<std::mutex> lock(mScheduleMutex);
        float m = std::isfinite(dayMinute) ? std::fmod(dayMinute, 1440.0f) : 0.0f;
        if (m < 0.0f)
        {
            m += 1440.0f;
        }
        mScheduleCycleMinute = m;
        mScheduleCycleExplicitJump = true;
        mScheduleLastSlotIndex = -1;
    }

    void WeatherDirector::requestTemporalHistoryReset() noexcept
    {
        ++mHistoryResetSerial;
        mPublished.historyResetSerial = mHistoryResetSerial;
    }

    void WeatherDirector::restartCoastalFront() noexcept
    {
        mCoastalFrontElapsedSec = 0.0f;
        {
            std::lock_guard<std::mutex> lock(mLocalZoneShiftMutex);
            mFrontRegionShiftXY = {0.0f, 0.0f};
        }
        ++mHistoryResetSerial;
        mPublished.historyResetSerial = mHistoryResetSerial;
    }

    void WeatherDirector::requestManualLightning() noexcept
    {
        mManualLightningPending = true;
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::currentSnapshot() const noexcept
    {
        return mPublished;
    }

    void WeatherDirector::populateRegionSeaFromEep(
        const WeatherDirectorConfig& cfg,
        const std::array<float, 2>& effWindXY,
        float windScale,
        float dt,
        bool snapAtOnce,
        FiredodoWeatherFrameSnapshot& ioSnap) noexcept
    {
        ioSnap.waterWaveStrength = sanitizeRange(cfg.waterWaveStrength, 0.0f, 1.5f, 0.50f);
        ioSnap.waterGeoWaveScale = sanitizeRange(cfg.waterGeoWaveScale, 0.0f, 1.5f, 0.75f);
        ioSnap.waterShoreFoamStrength = sanitizeRange(cfg.waterShoreFoamStrength, 0.0f, 1.5f, 0.85f);

        // A region has no weather of its own to go by, so its wind makes anything from a calm to a fresh sea. How long
        // the waves are follows the size of the ripples that the region has chosen.
        const float windMag = std::sqrt(effWindXY[0] * effWindXY[0] + effWindXY[1] * effWindXY[1]);
        const float eepWavelet = sanitizeRange(cfg.eepWaveletScale, 0.25f, 8.0f, 2.0f);
        const float baseSeaWind = std::clamp(3.0f + 0.6f * windMag, 3.0f, 9.0f);
        const float scaledSeaWind = (windScale <= 1.0f)
            ? (baseSeaWind * windScale)
            : (baseSeaWind + (windScale - 1.0f) * 10.0f);
        setSea(ioSnap, cfg, scaledSeaWind, std::clamp(eepWavelet * 0.5f, 0.70f, 1.40f));
        // Explicit wind direction heading wins; otherwise follow region water/wind blend.
        if (std::isfinite(cfg.windDirectionDeg) && cfg.windDirectionDeg >= 0.0f)
        {
            constexpr float kDegToRad = 0.017453292519943295f;
            const float rad = std::fmod(cfg.windDirectionDeg, 360.0f) * kDegToRad;
            ioSnap.seaDirXY = {std::cos(rad), std::sin(rad)};
        }
        else
        {
            const std::array<float, 2> goes{
                sanitizeRange(cfg.eepWaveDirXY[0], -20.0f, 20.0f, 0.0f) + effWindXY[0] * 0.45f,
                sanitizeRange(cfg.eepWaveDirXY[1], -20.0f, 20.0f, 0.0f) + effWindXY[1] * 0.45f};
            const float goesLen = std::sqrt(goes[0] * goes[0] + goes[1] * goes[1]);
            ioSnap.seaDirXY = (goesLen > 1e-3f)
                ? std::array<float, 2>{goes[0] / goesLen, goes[1] / goesLen}
                : std::array<float, 2>{0.894427f, 0.447214f};
        }
        advanceWavePhase(cfg, dt);
        ioSnap.waterWavePhaseTimeSec = static_cast<float>(mAccumWavePhaseTimeSec);
        turnSea(ioSnap, snapAtOnce, dt);
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::evaluateSharedWaterOnly(const WeatherDirectorConfig& cfg, float dtSec) noexcept
    {
        const float dt = sanitizeRange(dtSec, 0.0f, 0.25f, 0.0f);
        mLiveTimeSec += dt;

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

        const float windScale = sanitizeRange(cfg.windScale, 0.0f, 2.0f, 1.0f);
        std::array<float, 2> effWindXY = {
            mSmoothedRegionWindXY[0] * windScale,
            mSmoothedRegionWindXY[1] * windScale};
        if (std::isfinite(cfg.windDirectionDeg) && cfg.windDirectionDeg >= 0.0f)
        {
            constexpr float kDegToRad = 0.017453292519943295f;
            const float rad = std::fmod(cfg.windDirectionDeg, 360.0f) * kDegToRad;
            const float speed = std::max(0.5f, std::sqrt(
                mSmoothedRegionWindXY[0] * mSmoothedRegionWindXY[0] +
                mSmoothedRegionWindXY[1] * mSmoothedRegionWindXY[1])) * windScale;
            effWindXY = {std::cos(rad) * speed, std::sin(rad) * speed};
        }

        const bool wasEnhancedWater = mPublished.enhancedWaterActive;
        if (mLastMode != WeatherMode::SharedEnvironment)
        {
            ++mHistoryResetSerial;
        }

        // Strictly preserves Shared Environment sky/clouds/fog/precip/audio; only enables Enhanced Water.
        FiredodoWeatherFrameSnapshot out{};
        out.active = false;
        out.enhancedEepActive = false;
        out.enhancedWaterActive = true;
        out.waterWakesEnabled = cfg.waterWakesEnabled;
        out.mode = WeatherMode::SharedEnvironment;
        out.weatherTimeSec = mLiveTimeSec;
        out.windXY = effWindXY;
        out.historyResetSerial = mHistoryResetSerial;
        populateRegionSeaFromEep(cfg, effWindXY, windScale, dt, !wasEnhancedWater, out);
        return out;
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

        if (dt > 0.0f && !cfg.cloudsPaused)
        {
            auto wrapPositive = [](float v, float period) noexcept -> float {
                float r = std::fmod(v, period);
                return (r < 0.0f) ? (r + period) : r;
            };
            mCloudTimeSec += dt;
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
        out.cloudTimeSec = mCloudTimeSec;
        out.enhancedEepStrength = sanitizeRange(cfg.enhancedEepStrength, 0.0f, 1.5f, 0.75f);
        out.enhancedWaterActive = resolveEnhancedWaterEnabled(cfg);
        out.waterWakesEnabled = out.enhancedWaterActive && cfg.waterWakesEnabled;
        if (out.enhancedWaterActive)
        {
            populateRegionSeaFromEep(cfg, effEnhWindXY, enhWindScale, dt, mLastMode != WeatherMode::EnhancedEep, out);
        }

        out.volumetricCloudsEnabled = cfg.volumetricCloudsEnabled;
        out.weatherAudioEnabled = false; // Enhanced EEP never triggers precipitation or storm audio.
        out.weatherAudioVolume = sanitizeRange(cfg.weatherAudioVolume, 0.0f, 1.5f, 0.75f);
        out.flowingRainEnabled = false;
        out.flowingRainStrength = 0.0f;
        out.windowRainDropsEnabled = false;
        out.snowTrailsEnabled = false;
        out.snowDepthCm = 0.0f;
        out.snowTrailQuality = 0u;
        out.terrainSnowLiftEnabled = false;
        out.vehicleAnimeshTracksEnabled = false;
        out.rainSplashesAndDripsEnabled = false;
        out.snowSpindriftAndBreathEnabled = false;
        out.snowFootstepAudioEnabled = false;
        out.windXY = effEnhWindXY;
        out.cloudTimeSec = mCloudTimeSec;
        out.cloudDriftXY = mAccumCloudDriftXY;
        out.historyResetSerial = mHistoryResetSerial;
        return out;
    }

    void WeatherDirector::advanceWavePhase(const WeatherDirectorConfig& cfg, float dt) noexcept
    {
        // A clock of its own, so that a new pace never makes the waves jump. It starts over every four hours, which
        // keeps it exact to less than a millisecond; the waves are made to fit (CSOceanTimeSpectrum).
        const double pace = sanitizeRange(cfg.waterWaveSpeedScale, 0.25f, 2.50f, 1.0f);
        mAccumWavePhaseTimeSec = std::fmod(mAccumWavePhaseTimeSec + std::max(static_cast<double>(dt), 0.0) * pace, 14400.0);
    }

    void WeatherDirector::turnSea(FiredodoWeatherFrameSnapshot& ioSnap, bool atOnce, float dt) noexcept
    {
        // Smooth enough to avoid jarring snaps, responsive enough (~1.5-2s) when dragging Wind Direction.
        const float target = std::atan2(ioSnap.seaDirXY[1], ioSnap.seaDirXY[0]);
        if (atOnce || !mHasSeaAngle)
        {
            mSeaAngle = target;
            mHasSeaAngle = true;
        }
        else
        {
            const float left = std::remainder(target - mSeaAngle, 6.2831853f);
            const float most = 1.6f * dt;
            mSeaAngle += std::clamp(left * (1.0f - std::exp(-dt / 1.5f)), -most, most);
        }
        ioSnap.seaDirXY = {std::cos(mSeaAngle), std::sin(mSeaAngle)};
    }

    void WeatherDirector::applyLocalProfileAndZones(
        const WeatherDirectorConfig& cfg,
        float evalTimeSec,
        FiredodoWeatherFrameSnapshot& ioSnap) const noexcept
    {
        ioSnap.climateProfile = cfg.climateProfile;
        ioSnap.shelterOcclusionEnabled = cfg.shelterOcclusionEnabled;
        ioSnap.avatarWeatherEnabled = cfg.avatarWeatherEnabled;
        ioSnap.flowingRainEnabled = cfg.flowingRainEnabled;
        ioSnap.flowingRainStrength = cfg.flowingRainEnabled
            ? sanitizeRange(cfg.flowingRainStrength, 0.0f, 1.5f, 1.0f)
            : 0.0f;
        // V14: Window raindrops toggle independently of wall/ground Flowing Rain.
        ioSnap.windowRainDropsEnabled = cfg.windowRainDropsEnabled;
        ioSnap.snowTrailsEnabled = cfg.snowTrailsEnabled;
        ioSnap.snowDepthCm = cfg.snowTrailsEnabled
            ? sanitizeRange(cfg.snowDepthCm, 0.0f, 30.0f, 8.0f)
            : 0.0f;
        ioSnap.snowTrailQuality = (cfg.snowTrailQuality >= 1u) ? 1u : 0u;
        ioSnap.terrainSnowLiftEnabled = cfg.snowTrailsEnabled && cfg.terrainSnowLiftEnabled;
        ioSnap.vehicleAnimeshTracksEnabled = cfg.snowTrailsEnabled && cfg.vehicleAnimeshTracksEnabled;
        ioSnap.rainSplashesAndDripsEnabled = cfg.rainSplashesAndDripsEnabled;
        ioSnap.snowSpindriftAndBreathEnabled = cfg.snowSpindriftAndBreathEnabled;
        ioSnap.snowFootstepAudioEnabled = cfg.snowFootstepAudioEnabled;
        ioSnap.enhancedWaterActive = resolveEnhancedWaterEnabled(cfg);
        ioSnap.waterWakesEnabled = ioSnap.enhancedWaterActive && cfg.waterWakesEnabled;
        if (ioSnap.enhancedWaterActive)
        {
            ioSnap.waterWaveStrength = sanitizeRange(cfg.waterWaveStrength, 0.0f, 1.5f, 0.0f);
            ioSnap.waterGeoWaveScale = sanitizeRange(cfg.waterGeoWaveScale, 0.0f, 1.5f, 0.75f);
            ioSnap.waterShoreFoamStrength = sanitizeRange(cfg.waterShoreFoamStrength, 0.0f, 1.5f, 0.85f);
        }
        else
        {
            ioSnap.waterWaveStrength = 0.0f;
            ioSnap.waterGeoWaveScale = 0.0f;
            ioSnap.waterShoreFoamStrength = 0.0f;
        }
        ioSnap.volumetricCloudsEnabled = cfg.volumetricCloudsEnabled;
        ioSnap.weatherAudioEnabled = cfg.weatherAudioEnabled;
        ioSnap.weatherAudioVolume = sanitizeRange(cfg.weatherAudioVolume, 0.0f, 1.5f, 0.75f);

        // Local climate profiles modulate cloud/wind/fog variation AND coastal vs lake wave character.
        // Per plan Section 2, they NEVER auto-start rain or snow; precipitation stays manually chosen.
        float profileSeaLength = 1.0f;
        float profileSeaWind = 1.0f;
        if (cfg.climateProfile != WeatherClimateProfile::Manual)
        {
            const float seedPhase = static_cast<float>(cfg.localSeed % 4096u) * 0.0173f;
            const float slowWave = 0.5f + 0.5f * std::sin(evalTimeSec * 0.025f + seedPhase);
            const float medWave = 0.5f + 0.5f * std::sin(evalTimeSec * 0.071f + seedPhase * 2.13f);
            if (cfg.climateProfile == WeatherClimateProfile::NordicCoast)
            {
                if (ioSnap.targetPreset != WeatherPresetId::Clear)
                {
                    ioSnap.cloudCoverage = clamp01(std::max(ioSnap.cloudCoverage, 0.35f + 0.45f * slowWave));
                    ioSnap.cloudBlendWeight = std::max(ioSnap.cloudBlendWeight, 0.45f + 0.35f * slowWave);
                    ioSnap.fogExtinction = std::clamp(ioSnap.fogExtinction + 0.0025f * slowWave, 0.0f, 0.5f);
                }
                ioSnap.windXY[0] *= (1.15f + 0.35f * medWave);
                ioSnap.windXY[1] *= (1.15f + 0.35f * medWave);
                profileSeaLength = 1.15f; // open ocean
            }
            else if (cfg.climateProfile == WeatherClimateProfile::Temperate)
            {
                if (ioSnap.targetPreset != WeatherPresetId::Clear)
                {
                    ioSnap.cloudCoverage = clamp01(std::max(ioSnap.cloudCoverage, 0.20f + 0.40f * slowWave));
                    ioSnap.cloudBlendWeight = std::max(ioSnap.cloudBlendWeight, 0.25f + 0.35f * slowWave);
                }
                ioSnap.windXY[0] *= (0.95f + 0.25f * medWave);
                ioSnap.windXY[1] *= (0.95f + 0.25f * medWave);
                profileSeaLength = 0.95f;
                profileSeaWind = 0.95f;
            }
            else if (cfg.climateProfile == WeatherClimateProfile::AlpineWinter)
            {
                if (ioSnap.targetPreset != WeatherPresetId::Clear)
                {
                    ioSnap.cloudCoverage = clamp01(std::max(ioSnap.cloudCoverage, 0.45f + 0.40f * slowWave));
                    ioSnap.cloudBlendWeight = std::max(ioSnap.cloudBlendWeight, 0.50f + 0.35f * slowWave);
                }
                ioSnap.windXY[0] *= (1.25f + 0.45f * medWave);
                ioSnap.windXY[1] *= (1.25f + 0.45f * medWave);
                profileSeaLength = 0.85f; // a lake: shorter and lower waves
                profileSeaWind = 0.90f;
            }
            else if (cfg.climateProfile == WeatherClimateProfile::AridHeat)
            {
                if (ioSnap.targetPreset != WeatherPresetId::Clear)
                {
                    // Dry desert gusts with sparser clouds unless heavy storm/rain is explicitly selected.
                    ioSnap.cloudCoverage = clamp01(ioSnap.cloudCoverage * (0.75f + 0.20f * slowWave));
                }
                ioSnap.windXY[0] *= (0.90f + 0.40f * medWave);
                ioSnap.windXY[1] *= (0.90f + 0.40f * medWave);
                profileSeaLength = 0.95f;
                profileSeaWind = 0.90f;
            }
        }

        // Wind Strength drives the sea in Auto mode: 0 = glassy calm, 1 = preset natural sea,
        // >1 = noticeably stronger breeze/gale even in Clear/Overcast presets.
        if (ioSnap.enhancedWaterActive)
        {
            const float baseSeaWind = mCurSeaWind * profileSeaWind;
            const float userWind = sanitizeRange(cfg.windScale, 0.0f, 2.0f, 1.0f);
            const float scaledSeaWind = (userWind <= 1.0f)
                ? (baseSeaWind * userWind)
                : (baseSeaWind * userWind + (userWind - 1.0f) * 10.0f);
            setSea(ioSnap, cfg, scaledSeaWind, profileSeaLength);
        }
        else
        {
            ioSnap.seaWindMs = 0.0f;
            ioSnap.sea = {};
        }
        // Photo Preview deterministically uses evalTimeSec; live mode overwrites with mAccumWavePhaseTimeSec.
        ioSnap.waterWavePhaseTimeSec = evalTimeSec * sanitizeRange(cfg.waterWaveSpeedScale, 0.25f, 2.50f, 1.0f);

        // Local OBB Fog Bank (Section 3 & 5C: works anywhere including skyboxes).
        std::array<float, 2> bankShiftXY{0.0f, 0.0f};
        std::array<float, 2> frontShiftXY{0.0f, 0.0f};
        {
            std::lock_guard<std::mutex> lock(mLocalZoneShiftMutex);
            bankShiftXY = mFogBankRegionShiftXY;
            frontShiftXY = mFrontRegionShiftXY;
        }
        if (cfg.fogBankEnabled)
        {
            const float bankExt = visibilityMetersToExtinction(
                sanitizeRange(cfg.fogBankVisibilityM, 8.0f, 1500.0f, 45.0f));
            if (bankExt > 1e-5f)
            {
                ioSnap.fogBankActive = true;
                ioSnap.fogBankCenter = {
                    (std::isfinite(cfg.fogBankCenter[0]) ? cfg.fogBankCenter[0] : 128.0f) + bankShiftXY[0],
                    (std::isfinite(cfg.fogBankCenter[1]) ? cfg.fogBankCenter[1] : 128.0f) + bankShiftXY[1],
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
            // V7: Honor explicit Wind Dir when set (>= 0) so steering Wind Dir steers the squall front too.
            const float effHeadingDeg = (std::isfinite(cfg.windDirectionDeg) && cfg.windDirectionDeg >= 0.0f)
                ? std::fmod(cfg.windDirectionDeg, 360.0f)
                : sanitizeRange(cfg.coastalFrontHeadingDeg, -360.0f, 360.0f, 45.0f);
            const float rad = effHeadingDeg * kDegToRad;
            const float speed = sanitizeRange(cfg.coastalFrontSpeedMs, 0.5f, 40.0f, 6.0f);
            const float halfW = sanitizeRange(cfg.coastalFrontHalfWidthM, 8.0f, 256.0f, 45.0f);
            const float frontT = cfg.previewLocked ? (clamp01(cfg.previewTimeline01) * 60.0f) : mCoastalFrontElapsedSec;
            // V7: Sweep cleanly through the full arrival, storm band, and trailing dry-out wake
            // without prematurely resetting back to the start every 58 seconds.
            const float maxTravel = 420.0f + halfW * 3.0f;
            const float posAlong = -halfW + std::min(std::max(0.0f, frontT * speed), maxTravel);

            ioSnap.coastalFrontActive = true;
            ioSnap.coastalFrontOriginXY = {
                (std::isfinite(cfg.coastalFrontOriginXY[0]) ? cfg.coastalFrontOriginXY[0] : 128.0f) + frontShiftXY[0],
                (std::isfinite(cfg.coastalFrontOriginXY[1]) ? cfg.coastalFrontOriginXY[1] : 128.0f) + frontShiftXY[1]};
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
        out.cloudTimeSec = out.weatherTimeSec;

        const float cw = clamp01(cloudWindFactor);
        const float ff = clamp01(fogFactor);
        const float pf = clamp01(precipFactor);

        const float effCloudCov = std::clamp(0.10f + (mCurCloudCoverage - 0.10f) * cw, 0.0f, 1.0f);
        const float effCloudDark = clamp01(mCurCloudDarkness * cw);
        const float effSunDim = clamp01(mCurSunlightDim * cw);

        out.sunlightScale = std::clamp(1.0f - effSunDim, 0.15f, 1.0f);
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
        out.hailIntensity = clamp01(mCurHailRate * pf * precipMul);
        out.precipDensityScale = precipMul;
        out.wetness = clamp01(wetnessValue * wetMul);
        out.snowCover = clamp01(snowValue * snowMul);

        // Phase 6: Populate physical temperature, thermal FX factors, and apparent temperature
        const float curTempC = sanitizeRange(mCurrentTempC, -25.0f, 45.0f, preset.baseTempC);
        const float sunSin = sanitizeRange(cfg.sunElevationSin, -1.0f, 1.0f, 0.50f);
        const float surfScaleGate = std::max(wetMul, snowMul);
        out.temperatureC = curTempC;
        out.sunElevationSin = sunSin;
        out.thermalSurfaceFxEnabled = cfg.thermalSurfaceFxEnabled;
        out.thermalPhaseCoupling = cfg.thermalPhaseCoupling;
        out.heatHazeEnabled = cfg.heatHazeEnabled;
        out.frostCover = cfg.thermalSurfaceFxEnabled ? clamp01(mFrostCover * clamp01(surfScaleGate)) : 0.0f;
        out.iceFreeze = cfg.thermalSurfaceFxEnabled ? clamp01(mIceFreeze * clamp01(surfScaleGate)) : 0.0f;
        const bool keepSnowDryActive = cfg.keepSnow && (out.snowCover > 0.02f) && (out.rainIntensity <= 0.02f);
        const float snowTempC = keepSnowDryActive
            ? std::min(curTempC, -6.0f)
            : curTempC;
        out.snowPowderFactor = smoothstep01(2.0f, -10.0f, snowTempC);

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
        out.seaDirXY = {dirX, dirY};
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
        const float previewSpinSpeed = std::clamp(previewDriftSpeed * 0.52f, 2.2f, 8.8f);
        out.precipWindDriftXY = {
            wrapPositive(dirX * previewPrecipSpeed * out.weatherTimeSec, 2400.0f),
            wrapPositive(dirY * previewPrecipSpeed * out.weatherTimeSec, 2400.0f)};
        out.spindriftDriftXY = {
            wrapPositive(dirX * previewSpinSpeed * out.weatherTimeSec, 2080.0f),
            wrapPositive(dirY * previewSpinSpeed * out.weatherTimeSec, 2080.0f)};
        out.diamondDustDriftXY = {
            wrapPositive(dirX * previewDriftSpeed * 0.18f * out.weatherTimeSec, 2000.0f),
            wrapPositive(dirY * previewDriftSpeed * 0.18f * out.weatherTimeSec, 2000.0f)};
        out.keepSnowActive = keepSnowDryActive;
        out.precipRainFallOffsetM = (3.8f + out.rainIntensity * 2.4f) * out.weatherTimeSec;
        out.precipSnowFallOffsetM = (0.55f + out.snowIntensity * 0.55f) * out.weatherTimeSec;
        out.precipHailFallOffsetM = (8.5f + out.hailIntensity * 4.0f) * out.weatherTimeSec;
        out.windGustiness = clamp01(mCurWindGust * cw);
        out.thunderRate = clamp01(mCurThunderRate * pf);
        out.lightningDirXY = mLightningDirXY;
        out.lightningDistanceM = mLightningBoltDistM;
        out.lightningStartWorld = mLightningStartWorld;
        out.lightningEndWorld = mLightningEndWorld;
        out.lightningIsCloudToGround = mLightningIsCloudToGround;
        out.lightningAgeSec = mLightningFlashAgeSec;
        out.lightningBoltId = mLightningBoltId;
        out.thunderCancelSerial = mThunderCancelSerial;
        if (mLightningFlashAgeSec >= 0.0f && mLightningFlashAgeSec < 0.75f)
        {
            // Photosensitive epilepsy safety (<= 3 flashes/sec per WCAG 2.3.1 / ITU-R BT.1702):
            // Emit at most 2 luminance peaks separated by ~0.39s (~2.56 Hz) per bolt, with bright
            // primary return stroke (~60ms hold) and clean decay below 0.01 by 0.75s.
            const float a = mLightningFlashAgeSec;
            const float primaryStroke = (a < 0.34f)
                ? std::exp(-std::max(a - 0.055f, 0.0f) * 11.5f)
                : 0.0f;
            const float secondaryRestrike = (a >= 0.400f)
                ? (0.48f * std::exp(-(a - 0.400f) * 13.0f))
                : 0.0f;
            const float distAtten = std::clamp(1.22f - (mLightningBoltDistM / 3000.0f), 0.45f, 1.0f);
            out.lightningFlashIntensity = clamp01((primaryStroke + secondaryRestrike) * distAtten);
        }
        else
        {
            out.lightningFlashIntensity = 0.0f;
        }
        out.historyResetSerial = mHistoryResetSerial;

        applyLocalProfileAndZones(cfg, evalTimeSec, out);

        // Finalize wind- and sunlight-dependent thermal metrics after local profile wind modulation.
        const float finalWindSpd = std::sqrt(out.windXY[0] * out.windXY[0] + out.windXY[1] * out.windXY[1]);
        const float humidityHint = clamp01(std::max(out.wetness, out.fogExtinction * 18.0f) * 0.75f + out.rainIntensity * 0.35f);
        out.feelsLikeC = computeFeelsLikeTempC(out.temperatureC, finalWindSpd, humidityHint);

        const float sunDirect = smoothstep01(0.06f, 0.38f, out.sunElevationSin) *
                                clamp01(out.sunlightScale * 1.15f) *
                                (1.0f - out.rainIntensity * 0.85f);
        const float hazeMul = sanitizeRange(cfg.heatHazeStrength, 0.0f, 1.5f, 1.0f);
        out.heatHazeIntensity = cfg.heatHazeEnabled
            ? std::clamp(smoothstep01(27.0f, 40.0f, out.temperatureC) * sunDirect * hazeMul, 0.0f, 1.5f)
            : 0.0f;
        out.heatSteamIntensity = cfg.thermalSurfaceFxEnabled
            ? clamp01(smoothstep01(22.0f, 34.0f, out.temperatureC) *
                      smoothstep01(0.10f, 0.45f, out.wetness) *
                      (1.0f - out.rainIntensity * 0.72f) *
                      (0.35f + 0.65f * sunDirect))
            : 0.0f;
        out.diamondDustIntensity = cfg.thermalSurfaceFxEnabled
            ? clamp01(smoothstep01(-9.0f, -18.0f, out.temperatureC) *
                      sunDirect *
                      (1.0f - out.snowIntensity * 0.75f))
            : 0.0f;
        return out;
    }

    void WeatherDirector::triggerLightningBolt(
        const WeatherDirectorConfig& cfg,
        const WeatherPresetParams& preset,
        bool wasManual,
        float effThunderRate) noexcept
    {
        ++mLightningBoltId;

        if (mLightningRngState == 0u)
        {
            std::uint64_t seedMix = 0xD1B54A32D192ED03ull ^
                                    (static_cast<std::uint64_t>(cfg.localSeed) * 0x9E3779B97F4A7C15ull);
            try
            {
                std::random_device rd;
                seedMix ^= (static_cast<std::uint64_t>(rd()) << 32u) | static_cast<std::uint64_t>(rd());
            }
            catch (...)
            {
                seedMix ^= static_cast<std::uint64_t>(std::time(nullptr)) * 0xBF58476D1CE4E5B9ull;
            }
            mLightningRngState = (seedMix != 0u) ? seedMix : 0xA0761D6478BD642Full;
        }
        auto nextU01 = [&]() noexcept -> float {
            std::uint64_t x = mLightningRngState;
            x ^= x >> 12u;
            x ^= x << 25u;
            x ^= x >> 27u;
            mLightningRngState = x;
            const std::uint64_t out64 = x * 0x2545F4914F6CDD1Dull;
            return static_cast<float>((out64 >> 40u) & 0xFFFFFFu) * (1.0f / 16777216.0f);
        };

        const float uFront   = nextU01();
        const float uAngle   = nextU01();
        const float uDist    = nextU01();
        const float uKind    = nextU01();
        const float uTopZ    = nextU01();
        const float uCluster = nextU01();
        const float uExp     = std::max(nextU01(), 1e-4f);
        const float uLull    = nextU01();

        float fwdX = std::isfinite(cfg.camForwardXY[0]) ? cfg.camForwardXY[0] : 0.0f;
        float fwdY = std::isfinite(cfg.camForwardXY[1]) ? cfg.camForwardXY[1] : 1.0f;
        const float fwdLenSq = fwdX * fwdX + fwdY * fwdY;
        if (fwdLenSq > 1e-5f)
        {
            const float invL = 1.0f / std::sqrt(fwdLenSq);
            fwdX *= invL;
            fwdY *= invL;
        }
        else
        {
            fwdX = 0.0f;
            fwdY = 1.0f;
        }
        const float fwdAngle = std::atan2(fwdY, fwdX);

        float angleRad = 0.0f;
        float visualBoltDistM = 200.0f;
        const bool isHeavyThunderstorm = (effThunderRate >= 0.85f) || (preset.id == WeatherPresetId::Thunderstorm);
        if (wasManual)
        {
            angleRad = fwdAngle + (uAngle * 2.0f - 1.0f) * 0.21f;
            visualBoltDistM = 140.0f + uDist * 80.0f;
            mLightningBoltDistM = visualBoltDistM;
            mLightningIsCloudToGround = true;
        }
        else
        {
            if (uFront < 0.84f)
            {
                angleRad = fwdAngle + (uAngle * 2.0f - 1.0f) * 0.66f;
            }
            else
            {
                const float sideSign = (uAngle < 0.5f) ? -1.0f : 1.0f;
                angleRad = fwdAngle + sideSign * (0.72f + nextU01() * 1.55f);
            }
            if (uDist < 0.72f)
            {
                const float dT = uDist / 0.72f;
                visualBoltDistM = 125.0f + (dT * dT * 0.40f + dT * 0.60f) * 255.0f;
                mLightningBoltDistM = visualBoltDistM;
            }
            else
            {
                const float dT = (uDist - 0.72f) / 0.28f;
                visualBoltDistM = 380.0f + dT * (isHeavyThunderstorm ? 340.0f : 440.0f);
                mLightningBoltDistM = visualBoltDistM + dT * 520.0f;
            }
            mLightningIsCloudToGround = (uKind < 0.74f);
        }

        mLightningDirXY = {std::cos(angleRad), std::sin(angleRad)};

        const float camX = std::isfinite(cfg.camWorldPos[0]) ? cfg.camWorldPos[0] : 128.0f;
        const float camY = std::isfinite(cfg.camWorldPos[1]) ? cfg.camWorldPos[1] : 128.0f;
        const float camZ = std::isfinite(cfg.camWorldPos[2]) ? cfg.camWorldPos[2] : 22.0f;
        const float waterZ = std::isfinite(cfg.waterHeightZ) ? cfg.waterHeightZ : 20.0f;
        const float baseZ = std::min(waterZ, camZ - 6.0f);
        const float idealTopAboveCam = std::clamp(visualBoltDistM * 0.42f, 82.0f, 220.0f) + uTopZ * 38.0f;
        const float cloudBaseZ = camZ + idealTopAboveCam;
        const float targetX = camX + mLightningDirXY[0] * visualBoltDistM;
        const float targetY = camY + mLightningDirXY[1] * visualBoltDistM;
        const float sideX = -mLightningDirXY[1];
        const float sideY =  mLightningDirXY[0];

        if (mLightningIsCloudToGround)
        {
            const float topShift = (nextU01() * 2.0f - 1.0f) * std::clamp(visualBoltDistM * 0.16f, 18.0f, 52.0f);
            mLightningStartWorld = {targetX + sideX * topShift, targetY + sideY * topShift, cloudBaseZ};
            mLightningEndWorld   = {targetX, targetY, baseZ - 4.0f};
        }
        else
        {
            const float span = std::clamp(visualBoltDistM * 0.45f, 65.0f, 210.0f);
            const float dirSign = (nextU01() < 0.5f) ? -1.0f : 1.0f;
            const float zMid = camZ + std::clamp(visualBoltDistM * 0.30f, 58.0f, 155.0f);
            const float zDrop = 24.0f + nextU01() * 48.0f;
            mLightningStartWorld = {targetX - sideX * (span * 0.5f * dirSign), targetY - sideY * (span * 0.5f * dirSign), zMid + zDrop * 0.55f};
            mLightningEndWorld   = {targetX + sideX * (span * 0.5f * dirSign), targetY + sideY * (span * 0.5f * dirSign), zMid - zDrop * 0.45f};
        }

        mLightningFlashAgeSec = 0.0f;

        if (isHeavyThunderstorm)
        {
            if (uCluster < 0.28f)
            {
                mLightningCooldownSec = 1.25f + uLull * 1.75f;
            }
            else if (uCluster > 0.82f)
            {
                mLightningCooldownSec = 16.0f + uLull * 14.0f;
            }
            else
            {
                mLightningCooldownSec = std::clamp(-7.5f * std::log(uExp), 3.0f, 16.5f);
            }
        }
        else
        {
            if (uCluster < 0.20f)
            {
                mLightningCooldownSec = 1.35f + uLull * 2.05f;
            }
            else if (uCluster > 0.80f)
            {
                mLightningCooldownSec = 22.0f + uLull * 16.0f;
            }
            else
            {
                mLightningCooldownSec = std::clamp(-11.5f * std::log(uExp), 3.8f, 24.0f);
            }
        }
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::evaluatePhotoPreview(const WeatherDirectorConfig& cfg, float dtSec) noexcept
    {
        const float dt = sanitizeRange(dtSec, 0.0f, 0.25f, 0.0f);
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
        const float targetTempC = cfg.temperatureAuto
            ? computeAutoTargetTempC(cfg, preset)
            : sanitizeRange(cfg.temperatureManualC, -25.0f, 45.0f, preset.baseTempC);
        mCurrentTempC = targetTempC;
        mTempInitialized = true;

        float effRainRate = preset.rainRate;
        float effSnowRate = preset.snowRate;
        float effWetTarget = preset.wetnessTarget;
        float effSnowTarget = preset.snowCoverTarget;
        float effSnowSwirl = preset.snowSwirl;
        resolveThermalPrecipTargets(
            preset, mCurrentTempC, cfg.thermalPhaseCoupling,
            effRainRate, effSnowRate, effWetTarget, effSnowTarget, effSnowSwirl);

        mCurCloudCoverage = preset.cloudCoverage;
        mCurCloudDarkness = preset.cloudDarkness;
        mCurSunlightDim = preset.sunlightDim;
        mCurWindSpeed = preset.windSpeedMs;
        mCurWindGust = preset.windGustiness;
        mCurRainRate = effRainRate;
        mCurRainDropSize = preset.rainDropSize;
        mCurSnowRate = effSnowRate;
        mCurSnowSwirl = effSnowSwirl;
        mCurHailRate = preset.hailRate;
        mCurThunderRate = preset.thunderRate;
        mCurSeaWind = preset.seaWindMs;
        // V19: Allow Test Lightning to fire immediately even while Lock Timeline is enabled,
        // while enforcing a >= 1.0s inter-bolt floor so even rapid clicks stay <= 3 flashes/sec.
        constexpr float kMinLightningBoltIntervalSec = 1.0f;
        mLightningFlashAgeSec = std::min(mLightningFlashAgeSec + dt, 10.0f);
        if (mManualLightningPending)
        {
            mManualLightningPending = false;
            if (mLightningFlashAgeSec >= kMinLightningBoltIntervalSec)
            {
                triggerLightningBolt(cfg, preset, true, 1.0f);
            }
        }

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
            mFrostCover = cfg.thermalSurfaceFxEnabled ? (smoothstep01(1.5f, -6.0f, mCurrentTempC) * 0.72f) : 0.0f;
            mIceFreeze = cfg.thermalSurfaceFxEnabled ? smoothstep01(0.5f, -3.5f, mCurrentTempC) : 0.0f;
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
        const float wetness = effWetTarget * wetRise * wetFall;

        const float snowRise = smoothstep01(0.34f, 0.65f, t);
        const float snowFall = 1.0f - smoothstep01(0.80f, 1.00f, t);
        const float snowCover = effSnowTarget * snowRise * snowFall;

        const float previewFrostCold = smoothstep01(1.5f, -6.0f, mCurrentTempC);
        const float previewMoistBoost = 0.65f + 0.35f * clamp01(wetness + fog * 0.8f + snowCover * 0.5f);
        mFrostCover = cfg.thermalSurfaceFxEnabled ? clamp01(previewFrostCold * previewMoistBoost) : 0.0f;
        mIceFreeze = cfg.thermalSurfaceFxEnabled ? smoothstep01(0.5f, -3.5f, mCurrentTempC) : 0.0f;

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

        // The sea lags behind the wind and lives on into Clearing / Drying.
        const float seaRise = smoothstep01(0.18f, 0.48f, t);
        const float seaFall = 1.0f - smoothstep01(0.76f, 1.00f, t);
        mCurSeaWind = kCalmSeaWindMs + (preset.seaWindMs - kCalmSeaWindMs) * seaRise * seaFall;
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

        // Phase 6: Smooth temperature approach and thermal precipitation phase resolution
        float targetTempC = cfg.temperatureAuto
            ? computeAutoTargetTempC(cfg, preset)
            : sanitizeRange(cfg.temperatureManualC, -25.0f, 45.0f, preset.baseTempC);
        // Fynd 26: Keep Snow promises crisp sunny winter scenes (e.g. Heavy Snow -> Clear); when Auto
        // temperature is active on a non-rain preset and snow is kept on the ground, hold thermal target
        // sub-zero so retained snow stays crisp dry powder instead of turning into warm wet slush
        // (while switching to Rain still warms and melts the snow as expected).
        if (cfg.keepSnow && cfg.temperatureAuto && (preset.rainRate <= 0.02f) &&
            (mSnowCover > 0.02f || preset.snowCoverTarget > 0.02f))
        {
            targetTempC = std::min(targetTempC, -6.0f);
        }
        if (!mTempInitialized || snapInstant || mLastMode != WeatherMode::PersonalWeather)
        {
            mCurrentTempC = targetTempC;
            mTempInitialized = true;
        }
        else if (dt > 0.0f)
        {
            const float tempRateCPerSec = 32.0f / std::max(transSec * 0.75f, 1.0f);
            mCurrentTempC = approachLinear(mCurrentTempC, targetTempC, tempRateCPerSec * dt);
        }

        float effRainRate = preset.rainRate;
        float effSnowRate = preset.snowRate;
        float effWetTarget = preset.wetnessTarget;
        float effSnowTarget = preset.snowCoverTarget;
        float effSnowSwirl = preset.snowSwirl;
        resolveThermalPrecipTargets(
            preset, mCurrentTempC, cfg.thermalPhaseCoupling,
            effRainRate, effSnowRate, effWetTarget, effSnowTarget, effSnowSwirl);

        const bool targetHasCloudWind = !isClearTarget;
        const bool targetHasFog = (!isClearTarget && targetFogExt > 1e-5f);
        const bool targetHasPrecip = (effRainRate > 1e-3f || effSnowRate > 1e-3f || preset.hailRate > 1e-3f);

        if (snapInstant)
        {
            mCurCloudCoverage = preset.cloudCoverage;
            mCurCloudDarkness = preset.cloudDarkness;
            mCurSunlightDim = preset.sunlightDim;
                mCurWindSpeed = preset.windSpeedMs;
            mCurWindGust = preset.windGustiness;
            mCurFogExtinction = targetFogExt;
            mCurRainRate = effRainRate;
            mCurRainDropSize = preset.rainDropSize;
            mCurSnowRate = effSnowRate;
            mCurSnowSwirl = effSnowSwirl;
            mCurHailRate = preset.hailRate;
            mCurThunderRate = preset.thunderRate;
            mCurSeaWind = preset.seaWindMs;

            mCloudWindFactor = targetHasCloudWind ? 1.0f : 0.0f;
            mFogFactor = targetHasFog ? 1.0f : 0.0f;
            mPrecipFactor = targetHasPrecip ? 1.0f : 0.0f;
            mWetness = effWetTarget;
            // V5: Honor Keep Accumulated Snow (and sub-zero retention) even when Transition == 0.
            const bool snapRainMelting = (effRainRate >= 0.05f) && (mCurrentTempC > 0.2f);
            const bool snapFreezingRetains = cfg.thermalPhaseCoupling && (mCurrentTempC <= 0.2f);
            if ((cfg.keepSnow || snapFreezingRetains) && !snapRainMelting && mLastMode == WeatherMode::PersonalWeather)
            {
                mSnowCover = std::max(effSnowTarget, mSnowCover);
            }
            else
            {
                mSnowCover = effSnowTarget;
            }

            const float snapCold = smoothstep01(1.5f, -6.0f, mCurrentTempC);
            const float snapMoist = 0.65f + 0.35f * clamp01(mWetness + mFogFactor * 0.8f + mSnowCover * 0.5f);
            mFrostCover = cfg.thermalSurfaceFxEnabled ? clamp01(snapCold * snapMoist) : 0.0f;
            mIceFreeze = cfg.thermalSurfaceFxEnabled ? smoothstep01(0.5f, -3.5f, mCurrentTempC) : 0.0f;
        }
        else
        {
            const float paramRate = dt / std::max(transSec * 0.70f, 0.5f);
            mCurCloudCoverage = approachLinear(mCurCloudCoverage, preset.cloudCoverage, paramRate);
            mCurCloudDarkness = approachLinear(mCurCloudDarkness, preset.cloudDarkness, paramRate);
            mCurSunlightDim = approachLinear(mCurSunlightDim, preset.sunlightDim, paramRate);
            mCurWindSpeed = approachLinear(mCurWindSpeed, preset.windSpeedMs, paramRate * 16.0f);
            mCurWindGust = approachLinear(mCurWindGust, preset.windGustiness, paramRate);
            // V6: When transitioning to Clear, hold mCurFogExtinction steady so mFogFactor fades
            // light haze smoothly over transSec instead of zeroing extinction in ~0.2s.
            if (!isClearTarget)
            {
                mCurFogExtinction = approachLinear(mCurFogExtinction, targetFogExt, paramRate * 0.08f);
            }
            else if (mFogFactor <= 1e-4f)
            {
                mCurFogExtinction = 0.0f;
            }
            mCurRainRate = approachLinear(mCurRainRate, effRainRate, paramRate);
            mCurRainDropSize = approachLinear(mCurRainDropSize, preset.rainDropSize, paramRate);
            mCurSnowRate = approachLinear(mCurSnowRate, effSnowRate, paramRate);
            mCurSnowSwirl = approachLinear(mCurSnowSwirl, effSnowSwirl, paramRate);
            mCurHailRate = approachLinear(mCurHailRate, preset.hailRate, paramRate);
            mCurThunderRate = approachLinear(mCurThunderRate, preset.thunderRate, paramRate);
            // A sea builds while the weather comes in and takes a good while longer to lie down again.
            const float seaRate = dt * 24.0f / std::max(transSec, 4.0f);
            mCurSeaWind = approachLinear(mCurSeaWind, preset.seaWindMs, (preset.seaWindMs > mCurSeaWind) ? seaRate : seaRate * 0.35f);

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

            // Snow accumulation & temperature-driven melt/retention
            const float prevSnowCover = mSnowCover;
            float activeSnowTarget = (mPrecipFactor > 0.05f) ? (effSnowTarget * mPrecipFactor) : 0.0f;
            const bool activeRainMelting = (mCurRainRate * mPrecipFactor >= 0.05f) && (mCurrentTempC > 0.2f);
            const bool freezingRetainsSnow = cfg.thermalPhaseCoupling && (mCurrentTempC <= 0.2f);
            if ((cfg.keepSnow || freezingRetainsSnow) && !activeRainMelting)
            {
                activeSnowTarget = std::max(activeSnowTarget, mSnowCover);
            }
            const float warmMeltBoost = cfg.thermalPhaseCoupling
                ? (0.45f + 2.60f * smoothstep01(1.0f, 22.0f, mCurrentTempC))
                : 1.0f;
            const float snowMeltDenom = activeRainMelting
                ? std::max(transSec * 5.0f / warmMeltBoost, 5.0f)
                : std::max(transSec * 12.0f / warmMeltBoost, 8.0f);
            const float snowRate = (activeSnowTarget >= mSnowCover)
                ? (dt / std::max(transSec * 2.0f, 3.0f))
                : (dt / snowMeltDenom);
            mSnowCover = approachLinear(mSnowCover, activeSnowTarget, snowRate);
            const bool snowActivelyMelting = (prevSnowCover - mSnowCover) > 1e-5f;

            // Surface wetness: rain/fog builds wetness; melting snow feeds meltwater; warm sun evaporates fast;
            // sub-zero freezing locks wet puddles into ice instead of evaporating them!
            float activeWetTarget = (mPrecipFactor > 0.05f || targetHasFog)
                ? (effWetTarget * std::max(mPrecipFactor, mFogFactor * 0.5f))
                : 0.0f;
            if (snowActivelyMelting && cfg.thermalPhaseCoupling)
            {
                activeWetTarget = std::max(activeWetTarget, std::min(mSnowCover * 0.45f, 0.45f));
            }
            const bool frozenPuddleHold = cfg.thermalSurfaceFxEnabled && (mIceFreeze > 0.55f) && (mCurrentTempC <= -0.5f);
            if (frozenPuddleHold)
            {
                // Fynd 24: Hold frozen puddles steady at mWetness (without a per-frame 0.995 decay factor
                // that caused sub-zero ice puddles to dry up completely within 2 minutes).
                activeWetTarget = std::max(activeWetTarget, mWetness);
            }
            const float sunWarmEvap = smoothstep01(0.05f, 0.65f, sanitizeRange(cfg.sunElevationSin, -1.0f, 1.0f, 0.5f)) *
                                      (1.0f - clamp01(mCurCloudCoverage) * 0.65f);
            const float evapTempMul = (0.40f + 0.60f * smoothstep01(0.0f, 18.0f, mCurrentTempC) +
                                       1.80f * smoothstep01(18.0f, 40.0f, mCurrentTempC)) *
                                      (1.0f + sunWarmEvap * 0.35f);
            const float wetRate = (activeWetTarget >= mWetness)
                ? (dt / std::max(transSec * 1.4f, 2.0f))
                : ((dt * evapTempMul) / std::max(transSec * 3.0f, 6.0f));
            mWetness = approachLinear(mWetness, activeWetTarget, wetRate);

            // Frost & ice freeze thermal hysteresis
            if (cfg.thermalSurfaceFxEnabled)
            {
                const float coldFactor = smoothstep01(1.5f, -6.0f, mCurrentTempC);
                const float moistBoost = 0.65f + 0.35f * clamp01(mWetness + mFogFactor * 0.8f + mSnowCover * 0.5f);
                const float frostTarget = clamp01(coldFactor * moistBoost);
                const float frostRate = (frostTarget >= mFrostCover)
                    ? (dt / std::max(transSec * 1.4f, 3.0f))
                    : ((dt * (1.0f + sunWarmEvap * 1.2f + smoothstep01(2.0f, 16.0f, mCurrentTempC) * 1.5f)) /
                       std::max(transSec * 1.8f, 3.0f));
                mFrostCover = approachLinear(mFrostCover, frostTarget, frostRate);

                const float iceTarget = smoothstep01(0.5f, -3.5f, mCurrentTempC);
                const float iceRate = (iceTarget >= mIceFreeze)
                    ? (dt / std::max(transSec * 1.2f, 2.5f))
                    : ((dt * (1.0f + smoothstep01(1.0f, 14.0f, mCurrentTempC) * 1.6f)) /
                       std::max(transSec * 1.5f, 2.5f));
                mIceFreeze = approachLinear(mIceFreeze, iceTarget, iceRate);
            }
            else
            {
                mFrostCover = approachLinear(mFrostCover, 0.0f, dt * 2.0f);
                mIceFreeze = approachLinear(mIceFreeze, 0.0f, dt * 2.0f);
            }
        }

        WeatherPhase phase = WeatherPhase::Clear;
        float phaseProgress = 0.0f;
        const float activePrecip = std::max({mCurRainRate * mPrecipFactor, mCurSnowRate * mPrecipFactor, mCurHailRate * mPrecipFactor});
        if (activePrecip > 0.05f)
        {
            if ((preset.id == WeatherPresetId::Storm || preset.id == WeatherPresetId::Thunderstorm) && mPrecipFactor > 0.70f)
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
        else if (!targetHasPrecip && (mWetness > 0.03f || (mSnowCover > 0.03f && !cfg.keepSnow)))
        {
            phase = WeatherPhase::Drying;
            phaseProgress = 1.0f - std::max(mWetness, cfg.keepSnow ? 0.0f : mSnowCover);
        }
        else if (targetHasCloudWind)
        {
            phase = WeatherPhase::Gathering;
            phaseProgress = 1.0f;
        }

        // Phase 4: Organic Poisson + storm-cluster lightning trigger & 3D world strike placement.
        // Strictly disabled outside Thunderstorm (only Thunderstorm emits automatic thunder/lightning).
        mLightningFlashAgeSec = std::min(mLightningFlashAgeSec + dt, 10.0f);
        const bool presetAllowsAutoThunder = (preset.thunderRate > 0.05f);
        if (mLastPreset != cfg.targetPreset)
        {
            if (preset.thunderRate >= 0.90f)
            {
                // Entering dedicated Thunderstorm triggers a dramatic opening lightning bolt promptly
                mLightningCooldownSec = std::min(mLightningCooldownSec, 2.0f);
            }
            else if (getWeatherPresetParams(mLastPreset).thunderRate > 0.05f && !presetAllowsAutoThunder)
            {
                // Leaving Thunderstorm immediately flushes queued delayed thunder in the audio engine
                ++mThunderCancelSerial;
                mLightningFlashAgeSec = 10.0f;
            }
        }
        const float effThunderRate = presetAllowsAutoThunder
            ? clamp01(mCurThunderRate * std::max(mPrecipFactor, (preset.thunderRate >= 0.90f) ? (mCloudWindFactor * 0.55f) : 0.0f))
            : 0.0f;
        constexpr float kMinLightningBoltIntervalSec = 1.0f;
        if (mManualLightningPending || (effThunderRate > 0.05f && dt > 0.0f))
        {
            mLightningCooldownSec -= dt;
            if (mManualLightningPending)
            {
                mManualLightningPending = false;
                if (mLightningFlashAgeSec >= kMinLightningBoltIntervalSec)
                {
                    triggerLightningBolt(cfg, preset, true, effThunderRate);
                }
            }
            else if (mLightningCooldownSec <= 0.0f && mLightningFlashAgeSec >= kMinLightningBoltIntervalSec)
            {
                triggerLightningBolt(cfg, preset, false, effThunderRate);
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
            // V9: Freeze 3D volumetric cloud drift & evolution time when Pause EEP Clouds is checked.
            if (!cfg.cloudsPaused)
            {
                mCloudTimeSec += dt;
                mAccumCloudDriftXY[0] = wrapPositive(mAccumCloudDriftXY[0] + wx * dt * 1.65f, 2048.0f);
                mAccumCloudDriftXY[1] = wrapPositive(mAccumCloudDriftXY[1] + wy * dt * 1.65f, 2048.0f);
            }
            // Aerodynamic drag cap keeps rain & snow falling downward at a realistic diagonal slant
            // instead of blowing nearly horizontal in high wind presets (matched in VSWeatherPrecip).
            const float wMag = std::sqrt(wx * wx + wy * wy);
            const float pScale = (wMag > 1e-4f) ? (0.26f / (1.0f + wMag * 0.055f)) : 0.0f;
            mAccumPrecipWindDriftXY[0] = wrapPositive(mAccumPrecipWindDriftXY[0] + (wx * pScale) * dt, 2400.0f);
            mAccumPrecipWindDriftXY[1] = wrapPositive(mAccumPrecipWindDriftXY[1] + (wy * pScale) * dt, 2400.0f);
            // Monotonic spindrift drift wrapped at 2080m (= 80 * 26m tile; exact multiple for 0.75/1.0/1.25 speed tiers).
            const float spinSpd = std::clamp(wMag * 0.52f, 2.2f, 8.8f);
            const float spinDirX = (wMag > 0.1f) ? (wx / wMag) : 1.0f;
            const float spinDirY = (wMag > 0.1f) ? (wy / wMag) : 0.0f;
            mAccumSpindriftDriftXY[0] = wrapPositive(mAccumSpindriftDriftXY[0] + spinDirX * spinSpd * dt, 2080.0f);
            mAccumSpindriftDriftXY[1] = wrapPositive(mAccumSpindriftDriftXY[1] + spinDirY * spinSpd * dt, 2080.0f);
            // Fynd 25: Monotonic diamond-dust drift wrapped at 2000m (= 100 * 20m boxXY) so wind shifts never jump!
            mAccumDiamondDustDriftXY[0] = wrapPositive(mAccumDiamondDustDriftXY[0] + wx * 0.18f * dt, 2000.0f);
            mAccumDiamondDustDriftXY[1] = wrapPositive(mAccumDiamondDustDriftXY[1] + wy * 0.18f * dt, 2000.0f);
            const float rainSpeed = 3.8f + out.rainIntensity * 2.4f;
            const float snowSpeed = 0.55f + out.snowIntensity * 0.55f;
            const float hailSpeed = 8.5f + out.hailIntensity * 4.0f;
            mAccumRainFallOffsetM += rainSpeed * dt;
            mAccumSnowFallOffsetM += snowSpeed * dt;
            mAccumHailFallOffsetM += hailSpeed * dt;
            if (mAccumRainFallOffsetM > 65536.0f) mAccumRainFallOffsetM -= 65536.0f;
            if (mAccumSnowFallOffsetM > 65536.0f) mAccumSnowFallOffsetM -= 65536.0f;
            if (mAccumHailFallOffsetM > 20.0f) mAccumHailFallOffsetM = std::fmod(mAccumHailFallOffsetM, 20.0f);
        }
        advanceWavePhase(cfg, dt);
        out.waterWavePhaseTimeSec = static_cast<float>(mAccumWavePhaseTimeSec);
        turnSea(out, snapInstant, dt);
        out.cloudTimeSec = mCloudTimeSec;
        out.cloudDriftXY = mAccumCloudDriftXY;
        out.precipWindDriftXY = mAccumPrecipWindDriftXY;
        out.spindriftDriftXY = mAccumSpindriftDriftXY;
        out.diamondDustDriftXY = mAccumDiamondDustDriftXY;
        out.precipRainFallOffsetM = mAccumRainFallOffsetM;
        out.precipSnowFallOffsetM = mAccumSnowFallOffsetM;
        out.precipHailFallOffsetM = mAccumHailFallOffsetM;
        return out;
    }

    FiredodoWeatherFrameSnapshot WeatherDirector::evaluate(const WeatherDirectorConfig& cfg, float dtSec) noexcept
    {
        if (cfg.mode == WeatherMode::SharedEnvironment)
        {
            if (resolveEnhancedWaterEnabled(cfg))
            {
                const FiredodoWeatherFrameSnapshot snap = evaluateSharedWaterOnly(cfg, dtSec);
                mLastMode = WeatherMode::SharedEnvironment;
                mLastPreviewLocked = false;
                mLastFogBankEnabled = false;
                mLastCoastalFrontEnabled = false;
                mPublished = snap;
                return snap;
            }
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

        // V3: Reset accumulated region-crossing shift whenever the user repositions a local zone.
        {
            std::lock_guard<std::mutex> lock(mLocalZoneShiftMutex);
            const float rawBx = std::isfinite(cfg.fogBankCenter[0]) ? cfg.fogBankCenter[0] : 128.0f;
            const float rawBy = std::isfinite(cfg.fogBankCenter[1]) ? cfg.fogBankCenter[1] : 128.0f;
            const float rawFx = std::isfinite(cfg.coastalFrontOriginXY[0]) ? cfg.coastalFrontOriginXY[0] : 128.0f;
            const float rawFy = std::isfinite(cfg.coastalFrontOriginXY[1]) ? cfg.coastalFrontOriginXY[1] : 128.0f;
            if (!mHasLastRawZoneOrigins)
            {
                mLastRawFogBankXY = {rawBx, rawBy};
                mLastRawFrontXY = {rawFx, rawFy};
                mHasLastRawZoneOrigins = true;
            }
            else
            {
                if (std::fabs(rawBx - mLastRawFogBankXY[0]) > 1e-3f || std::fabs(rawBy - mLastRawFogBankXY[1]) > 1e-3f)
                {
                    mFogBankRegionShiftXY = {0.0f, 0.0f};
                    mLastRawFogBankXY = {rawBx, rawBy};
                }
                if (std::fabs(rawFx - mLastRawFrontXY[0]) > 1e-3f || std::fabs(rawFy - mLastRawFrontXY[1]) > 1e-3f)
                {
                    mFrontRegionShiftXY = {0.0f, 0.0f};
                    mLastRawFrontXY = {rawFx, rawFy};
                }
            }
        }

        WeatherDirectorConfig evalCfg = cfg;
        bool scheduleActiveNow = false;
        bool scheduleEepFallback = false;
        float scheduleDayMinute = 0.0f;
        std::int32_t activeSlotIdx = -1;
        std::uint16_t activeSlotStartMin = 0u;
        std::uint16_t nextSlotStartMin = 0u;
        bool activeSlotIsRandom = false;
        WeatherRandomPool activeSlotPool = WeatherRandomPool::NordicCoast;
        float randomRemainingSec = 0.0f;
        bool nextSlotIsRandom = false;
        WeatherPresetId nextSlotFixedPreset = WeatherPresetId::Clear;
        WeatherRandomPool nextSlotRandomPool = WeatherRandomPool::NordicCoast;

        if (!cfg.previewLocked && cfg.scheduleEnabled)
        {
            WeatherSchedule schedCopy;
            bool rollNow = false;
            std::uint64_t revNow = 0u;
            {
                std::lock_guard<std::mutex> lock(mScheduleMutex);
                if (!mScheduleInitialized)
                {
                    mActiveSchedule = makeBuiltInWeatherSchedule("Nordic Day");
                    mScheduleInitialized = true;
                    ++mScheduleRevision;
                }
                schedCopy = mActiveSchedule;
                rollNow = mScheduleRollNowPending;
                mScheduleRollNowPending = false;
                revNow = mScheduleRevision;
            }

            if (!schedCopy.entries.empty())
            {
                scheduleActiveNow = true;
                const float dtClamp = sanitizeRange(dtSec, 0.0f, 0.25f, 0.0f);
                auto wrapDayMin = [](float m) noexcept -> float {
                    if (!std::isfinite(m)) return 0.0f;
                    float r = std::fmod(m, 1440.0f);
                    return (r < 0.0f) ? (r + 1440.0f) : r;
                };

                const float fallbackLocalMin = wrapDayMin(cfg.localClockDayMinute);
                const float cycleHours = sanitizeRange(cfg.scheduleCycleHours, 0.25f, 24.0f, 2.0f);

                if (!mLastScheduleEnabled || mLastScheduleClockMode != cfg.scheduleClockMode)
                {
                    if (cfg.scheduleClockMode == WeatherScheduleClockMode::LocalCycle)
                    {
                        std::lock_guard<std::mutex> lock(mScheduleMutex);
                        // V10: Honor an explicit Jump Cycle call made while the schedule was still off.
                        if (!mScheduleCycleExplicitJump)
                        {
                            mScheduleCycleMinute = static_cast<float>(schedCopy.entries.front().startMinute);
                        }
                        mScheduleCycleExplicitJump = false;
                    }
                    mScheduleLastSlotIndex = -1;
                    mScheduleLastSlotIsRandom = false;
                    mScheduleRandomTimerSec = 0.0f;
                }

                if (cfg.scheduleClockMode == WeatherScheduleClockMode::LocalCycle)
                {
                    std::lock_guard<std::mutex> lock(mScheduleMutex);
                    const float minPerRealSec = 1440.0f / (cycleHours * 3600.0f);
                    mScheduleCycleMinute = wrapDayMin(mScheduleCycleMinute + dtClamp * minPerRealSec);
                    scheduleDayMinute = mScheduleCycleMinute;
                }
                else if (cfg.scheduleClockMode == WeatherScheduleClockMode::ActiveEepDayCycle)
                {
                    if (std::isfinite(cfg.eepDayProgress01) &&
                        cfg.eepDayProgress01 >= 0.0f && cfg.eepDayProgress01 <= 1.0f)
                    {
                        scheduleDayMinute = wrapDayMin(cfg.eepDayProgress01 * 1440.0f);
                    }
                    else
                    {
                        scheduleDayMinute = fallbackLocalMin;
                        scheduleEepFallback = true;
                    }
                }
                else
                {
                    scheduleDayMinute = fallbackLocalMin;
                }

                // Resolve active slot with midnight wrap-around
                std::size_t idx = schedCopy.entries.size() - 1u;
                for (std::size_t i = 0u; i < schedCopy.entries.size(); ++i)
                {
                    if (static_cast<float>(schedCopy.entries[i].startMinute) <= scheduleDayMinute + 1e-4f)
                    {
                        idx = i;
                    }
                    else
                    {
                        break;
                    }
                }
                const std::size_t nextIdx = (idx + 1u) % schedCopy.entries.size();
                const WeatherScheduleEntry& activeSlot = schedCopy.entries[idx];
                const WeatherScheduleEntry& nextSlot = schedCopy.entries[nextIdx];

                activeSlotIdx = static_cast<std::int32_t>(idx);
                activeSlotStartMin = activeSlot.startMinute;
                nextSlotStartMin = nextSlot.startMinute;
                activeSlotIsRandom = activeSlot.isRandom;
                activeSlotPool = activeSlot.randomPool;
                nextSlotIsRandom = nextSlot.isRandom;
                nextSlotFixedPreset = nextSlot.fixedPreset;
                nextSlotRandomPool = nextSlot.randomPool;

                // V11: Only re-roll random weather when the active slot's identity or random pool
                // actually changed — never merely because another slot (earlier or later) was added,
                // removed, or edited, or because the UI opened.
                const bool slotChanged =
                    !mLastScheduleEnabled ||
                    (mScheduleLastSlotIndex < 0) ||
                    (mScheduleLastSlotStartMin != activeSlot.startMinute) ||
                    (mScheduleLastSlotIsRandom != activeSlot.isRandom) ||
                    (activeSlot.isRandom &&
                     (mScheduleLastSlotPool != activeSlot.randomPool ||
                      mScheduleLastSlotCustomMask != activeSlot.customPresetMask));
                if (activeSlot.isRandom)
                {
                    const float intervalSec = static_cast<float>(std::clamp<std::uint16_t>(activeSlot.randomIntervalMin, 1u, 180u)) * 60.0f;
                    if (slotChanged || rollNow || mScheduleRandomTimerSec >= intervalSec)
                    {
                        // Client-private PRNG seeded once per session (never synced with region UUID or shared server clock).
                        if (mScheduleRngState == 0u)
                        {
                            std::uint64_t seedMix = 0x9E3779B97F4A7C15ull ^ (static_cast<std::uint64_t>(cfg.localSeed) * 0xBF58476D1CE4E5B9ull);
                            try
                            {
                                std::random_device rd;
                                seedMix ^= (static_cast<std::uint64_t>(rd()) << 32u) | static_cast<std::uint64_t>(rd());
                            }
                            catch (...)
                            {
                                seedMix ^= static_cast<std::uint64_t>(std::time(nullptr)) * 0x94D049BB133111EBull;
                            }
                            mScheduleRngState = (seedMix != 0u) ? seedMix : 0xA0761D6478BD642Full;
                        }
                        auto nextRand64 = [&]() noexcept -> std::uint64_t {
                            std::uint64_t x = mScheduleRngState;
                            x ^= x >> 12u;
                            x ^= x << 25u;
                            x ^= x >> 27u;
                            mScheduleRngState = x;
                            return x * 0x2545F4914F6CDD1Dull;
                        };

                        const std::uint32_t mask = weatherRandomPoolPresetMask(activeSlot.randomPool, activeSlot.customPresetMask);
                        std::array<WeatherPresetId, static_cast<std::size_t>(WeatherPresetId::Count)> candidates{};
                        std::size_t candCount = 0u;
                        for (std::uint32_t pi = 0u; pi < static_cast<std::uint32_t>(WeatherPresetId::Count); ++pi)
                        {
                            if ((mask & (1u << pi)) != 0u)
                            {
                                candidates[candCount++] = static_cast<WeatherPresetId>(pi);
                            }
                        }
                        if (candCount == 0u)
                        {
                            mScheduleRolledPreset = WeatherPresetId::Clear;
                        }
                        else if (candCount == 1u)
                        {
                            mScheduleRolledPreset = candidates[0];
                        }
                        else
                        {
                            // Avoid repeating the exact same preset back-to-back so random weather feels alive.
                            std::size_t pick = static_cast<std::size_t>(nextRand64() % candCount);
                            if (candidates[pick] == mScheduleRolledPreset && !slotChanged)
                            {
                                pick = (pick + 1u + static_cast<std::size_t>(nextRand64() % (candCount - 1u))) % candCount;
                            }
                            else if (candidates[pick] == mLastPreset && rollNow)
                            {
                                pick = (pick + 1u) % candCount;
                            }
                            mScheduleRolledPreset = candidates[pick];
                        }
                        mScheduleRandomTimerSec = 0.0f;
                    }
                    else
                    {
                        mScheduleRandomTimerSec += dtClamp;
                    }
                    randomRemainingSec = std::max(0.0f, intervalSec - mScheduleRandomTimerSec);
                    evalCfg.targetPreset = mScheduleRolledPreset;
                }
                else
                {
                    mScheduleRandomTimerSec = 0.0f;
                    evalCfg.targetPreset = activeSlot.fixedPreset;
                }

                // Let each scheduled preset use its natural visibility & fog height falloff (V12)
                // instead of stale manual slider overrides from a prior preset.
                evalCfg.visibilityOverrideM = 0.0f;
                evalCfg.fogScaleHeightM = getWeatherPresetParams(evalCfg.targetPreset).fogScaleHeightM;
                if (activeSlot.hasTempOverride)
                {
                    evalCfg.temperatureAuto = false;
                    evalCfg.temperatureManualC = sanitizeRange(activeSlot.targetTempC, -25.0f, 45.0f, 16.0f);
                }
                mScheduleLastSlotIndex = activeSlotIdx;
                mScheduleLastSlotStartMin = activeSlot.startMinute;
                mScheduleLastSlotIsRandom = activeSlot.isRandom;
                mScheduleLastSlotPool = activeSlot.randomPool;
                mScheduleLastSlotCustomMask = activeSlot.customPresetMask;
                mScheduleEvaluatedRevision = revNow;
            }
        }
        else
        {
            mScheduleLastSlotIndex = -1;
            mScheduleLastSlotIsRandom = false;
            mScheduleRandomTimerSec = 0.0f;
        }
        mLastScheduleEnabled = scheduleActiveNow;
        mLastScheduleClockMode = cfg.scheduleClockMode;

        FiredodoWeatherFrameSnapshot snap = evalCfg.previewLocked
            ? evaluatePhotoPreview(evalCfg, dtSec)
            : evaluateLive(evalCfg, dtSec);
        snap.scheduleActive = scheduleActiveNow;
        snap.scheduleClockMode = cfg.scheduleClockMode;
        snap.scheduleEepFallback = scheduleEepFallback;
        snap.scheduleDayMinute = scheduleDayMinute;
        snap.scheduleActiveSlotIndex = activeSlotIdx;
        snap.scheduleActiveSlotStartMin = activeSlotStartMin;
        snap.scheduleNextSlotStartMin = nextSlotStartMin;
        snap.scheduleIsRandomSlot = activeSlotIsRandom;
        snap.scheduleRandomPool = activeSlotPool;
        snap.scheduleRandomRemainingSec = randomRemainingSec;
        snap.scheduleNextSlotIsRandom = nextSlotIsRandom;
        snap.scheduleNextSlotFixedPreset = nextSlotFixedPreset;
        snap.scheduleNextSlotRandomPool = nextSlotRandomPool;

        mLastMode = evalCfg.mode;
        mLastPreset = evalCfg.targetPreset;
        mLastPreviewLocked = evalCfg.previewLocked;
        mLastPreviewTimeline01 = clamp01(evalCfg.previewTimeline01);
        mLastFogBaseZ = evalCfg.fogBaseZ;
        mLastFogScaleH = evalCfg.fogScaleHeightM;
        mLastVisibilityOverrideM = evalCfg.visibilityOverrideM;
        mLastFogBankEnabled = evalCfg.fogBankEnabled;
        mLastFogBankCenter = evalCfg.fogBankCenter;
        mLastCoastalFrontEnabled = evalCfg.coastalFrontEnabled;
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
    namespace
    {
        std::string getWeatherSchedulesDirPath()
        {
            if (!gDirUtilp)
            {
                return {};
            }
            const std::string dir = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "weather_schedules");
            if (!dir.empty() && !gDirUtilp->fileExists(dir))
            {
                LLFile::mkdir(dir);
            }
            return dir;
        }

        std::string getWeatherScheduleFilePath(std::string_view name)
        {
            const std::string dir = getWeatherSchedulesDirPath();
            if (dir.empty())
            {
                return {};
            }
            return dir + gDirUtilp->getDirDelimiter() + sanitizeWeatherScheduleFileStem(name) + ".xml";
        }

        LLSD serializeWeatherScheduleToLLSD(const WeatherSchedule& sched)
        {
            WeatherSchedule norm = sched;
            normalizeWeatherSchedule(norm);
            LLSD root = LLSD::emptyMap();
            root["version"] = 1;
            root["name"] = norm.name;
            root["clock_mode"] = weatherScheduleClockModeKey(norm.clockMode);
            root["cycle_hours"] = static_cast<F64>(norm.cycleHours);
            LLSD arr = LLSD::emptyArray();
            for (const auto& e : norm.entries)
            {
                LLSD item = LLSD::emptyMap();
                item["start_minute"] = static_cast<S32>(e.startMinute);
                item["is_random"] = e.isRandom;
                item["fixed_preset"] = weatherPresetKey(e.fixedPreset);
                item["random_pool"] = weatherRandomPoolKey(e.randomPool);
                item["custom_mask"] = static_cast<S32>(e.customPresetMask);
                item["random_interval_min"] = static_cast<S32>(e.randomIntervalMin);
                item["has_temp_override"] = e.hasTempOverride;
                item["target_temp_c"] = static_cast<F64>(e.targetTempC);
                arr.append(item);
            }
            root["entries"] = arr;
            return root;
        }

        bool deserializeWeatherScheduleFromLLSD(const LLSD& root, WeatherSchedule& outSched)
        {
            if (!root.isMap())
            {
                return false;
            }
            WeatherSchedule s{};
            s.name = root.has("name") ? root["name"].asString() : std::string("Custom Schedule");
            s.clockMode = root.has("clock_mode")
                ? parseWeatherScheduleClockModeKey(root["clock_mode"].asString())
                : WeatherScheduleClockMode::LocalRealTime;
            s.cycleHours = root.has("cycle_hours")
                ? static_cast<float>(root["cycle_hours"].asReal())
                : 2.0f;
            if (root.has("entries") && root["entries"].isArray())
            {
                const LLSD& arr = root["entries"];
                for (LLSD::array_const_iterator it = arr.beginArray(); it != arr.endArray(); ++it)
                {
                    if (!it->isMap())
                    {
                        continue;
                    }
                    WeatherScheduleEntry e{};
                    e.startMinute = static_cast<std::uint16_t>(std::clamp<S32>((*it)["start_minute"].asInteger(), 0, 1439));
                    e.isRandom = (*it)["is_random"].asBoolean();
                    e.fixedPreset = parseWeatherPresetKey((*it)["fixed_preset"].asString());
                    e.randomPool = parseWeatherRandomPoolKey((*it)["random_pool"].asString());
                    if (it->has("custom_mask"))
                    {
                        e.customPresetMask = static_cast<std::uint32_t>(std::max<S32>(1, (*it)["custom_mask"].asInteger()));
                    }
                    e.randomIntervalMin = static_cast<std::uint16_t>(std::clamp<S32>((*it)["random_interval_min"].asInteger(), 1, 180));
                    if (it->has("has_temp_override"))
                    {
                        e.hasTempOverride = (*it)["has_temp_override"].asBoolean();
                    }
                    if (it->has("target_temp_c"))
                    {
                        e.targetTempC = sanitizeRange(static_cast<float>((*it)["target_temp_c"].asReal()), -25.0f, 45.0f, 16.0f);
                    }
                    s.entries.push_back(e);
                }
            }
            normalizeWeatherSchedule(s);
            outSched = std::move(s);
            return true;
        }

        float readLocalWallClockDayMinute() noexcept
        {
            const std::time_t now = std::time(nullptr);
            std::tm localTm{};
#if defined(_WIN32)
            if (localtime_s(&localTm, &now) != 0)
            {
                return 720.0f;
            }
#else
            if (!localtime_r(&now, &localTm))
            {
                return 720.0f;
            }
#endif
            return static_cast<float>(localTm.tm_hour) * 60.0f +
                   static_cast<float>(localTm.tm_min) +
                   static_cast<float>(localTm.tm_sec) / 60.0f;
        }
    } // namespace

    std::vector<std::string> listSavedWeatherSchedules()
    {
        std::vector<std::string> names = getBuiltInWeatherScheduleNames();
        const std::string dir = getWeatherSchedulesDirPath();
        if (dir.empty())
        {
            return names;
        }
        LLDirIterator iter(dir, "*.xml");
        std::string filename;
        while (iter.next(filename))
        {
            const std::string fullPath = dir + gDirUtilp->getDirDelimiter() + filename;
            llifstream ifs(fullPath.c_str());
            if (!ifs.is_open())
            {
                continue;
            }
            LLSD data;
            if (LLSDSerialize::fromXML(data, ifs) == LLSDParser::PARSE_FAILURE)
            {
                continue;
            }
            WeatherSchedule parsed;
            if (!deserializeWeatherScheduleFromLLSD(data, parsed) || parsed.name.empty())
            {
                continue;
            }
            if (std::find(names.begin(), names.end(), parsed.name) == names.end())
            {
                names.push_back(parsed.name);
            }
        }
        return names;
    }

    bool saveWeatherScheduleToUserSettings(const WeatherSchedule& schedule, std::string* outError)
    {
        const std::string path = getWeatherScheduleFilePath(schedule.name);
        if (path.empty())
        {
            if (outError) *outError = "User settings directory unavailable";
            return false;
        }
        llofstream ofs(path.c_str());
        if (!ofs.is_open())
        {
            if (outError) *outError = "Could not open schedule file for writing";
            return false;
        }
        const LLSD data = serializeWeatherScheduleToLLSD(schedule);
        LLSDSerialize::toPrettyXML(data, ofs);
        ofs.flush();
        if (!ofs.good())
        {
            if (outError) *outError = "Failed while writing schedule XML";
            return false;
        }
        return true;
    }

    bool isSavedUserWeatherSchedule(std::string_view name)
    {
        const std::string path = getWeatherScheduleFilePath(name);
        return !path.empty() && gDirUtilp && gDirUtilp->fileExists(path);
    }

    bool loadWeatherScheduleByName(std::string_view name, WeatherSchedule& outSchedule)
    {
        const std::string path = getWeatherScheduleFilePath(name);
        if (!path.empty() && gDirUtilp && gDirUtilp->fileExists(path))
        {
            llifstream ifs(path.c_str());
            if (ifs.is_open())
            {
                LLSD data;
                if (LLSDSerialize::fromXML(data, ifs) != LLSDParser::PARSE_FAILURE &&
                    deserializeWeatherScheduleFromLLSD(data, outSchedule))
                {
                    return true;
                }
            }
        }
        for (const auto& builtIn : getBuiltInWeatherScheduleNames())
        {
            if (builtIn == name)
            {
                outSchedule = makeBuiltInWeatherSchedule(builtIn);
                return true;
            }
        }
        return false;
    }

    bool deleteSavedWeatherSchedule(std::string_view name)
    {
        const std::string path = getWeatherScheduleFilePath(name);
        if (path.empty() || !gDirUtilp || !gDirUtilp->fileExists(path))
        {
            return false;
        }
        return (LLFile::remove(path) == 0);
    }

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
        static LLCachedControl<bool> waterEnhCtrl(gSavedSettings, "WildfireWaterEnhanced", false);
        static LLCachedControl<bool> waterWakesCtrl(gSavedSettings, "WildfireWaterWakesEnabled", true);
        static LLCachedControl<bool> waterEnhMigratedCtrl(gSavedSettings, "WildfireWaterEnhancedMigrated", false);
        static LLCachedControl<F32> waterSeaCtrl(gSavedSettings, "WildfireWaterSeaState", -1.0f);
        static LLCachedControl<F32> waterWaveCtrl(gSavedSettings, "WildfireWaterWaveStrength", 0.50f);
        static LLCachedControl<F32> waterGeoWaveCtrl(gSavedSettings, "WildfireWaterGeoWaveScale", 0.75f);
        static LLCachedControl<F32> waterFoamCtrl(gSavedSettings, "WildfireWaterShoreFoamStrength", 0.85f);
        static LLCachedControl<F32> waterWhitecapCtrl(gSavedSettings, "WildfireWaterWhitecapStrength", 1.0f);
        static LLCachedControl<F32> waterLenCtrl(gSavedSettings, "WildfireWaterWaveLengthScale", 1.0f);
        static LLCachedControl<F32> waterSpdCtrl(gSavedSettings, "WildfireWaterWaveSpeedScale", 1.0f);
        static LLCachedControl<F32> waterSteepCtrl(gSavedSettings, "WildfireWaterWaveSteepnessScale", 1.0f);
        static LLCachedControl<F32> waterCrossCtrl(gSavedSettings, "WildfireWaterWaveCrossSwell", -1.0f);
        static LLCachedControl<bool> volCloudsCtrl(gSavedSettings, "WildfireWeatherVolumetricClouds", true);
        static LLCachedControl<bool> weatherAudioCtrl(gSavedSettings, "WildfireWeatherAudioEnabled", true);
        static LLCachedControl<F32> weatherAudioVolCtrl(gSavedSettings, "WildfireWeatherAudioVolume", 0.75f);
        static LLCachedControl<bool> visAutoCtrl(gSavedSettings, "WildfireWeatherVisibilityAuto", true);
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
        static LLCachedControl<bool> avatarSurfCtrl(gSavedSettings, "WildfireWeatherAvatarSurface", true);
        static LLCachedControl<bool> flowRainCtrl(gSavedSettings, "WildfireWeatherFlowingRain", true);
        static LLCachedControl<F32> flowRainStrCtrl(gSavedSettings, "WildfireWeatherFlowingRainStrength", 1.0f);
        static LLCachedControl<bool> winRainDropsCtrl(gSavedSettings, "WildfireWeatherWindowRainDrops", true);
        static LLCachedControl<bool> snowTrailsCtrl(gSavedSettings, "WildfireWeatherSnowTrails", true);
        static LLCachedControl<F32> snowDepthCmCtrl(gSavedSettings, "WildfireWeatherSnowDepthCm", 6.0f);
        static LLCachedControl<U32> snowTrailQualCtrl(gSavedSettings, "WildfireWeatherSnowTrailQuality", 0u);
        static LLCachedControl<bool> terrainLiftCtrl(gSavedSettings, "WildfireWeatherTerrainSnowLift", true);
        static LLCachedControl<bool> vehAnimeshCtrl(gSavedSettings, "WildfireWeatherVehicleAnimeshTracks", true);
        static LLCachedControl<bool> rainSplashDripCtrl(gSavedSettings, "WildfireWeatherRainSplashesAndDrips", true);
        static LLCachedControl<bool> snowSpindriftBreathCtrl(gSavedSettings, "WildfireWeatherSnowSpindriftAndBreath", true);
        static LLCachedControl<bool> snowFootAudioCtrl(gSavedSettings, "WildfireWeatherSnowFootstepAudio", true);
        static LLCachedControl<bool> keepSnowCtrl(gSavedSettings, "WildfireWeatherKeepSnow", false);
        static LLCachedControl<bool> tempAutoCtrl(gSavedSettings, "WildfireWeatherTempAuto", true);
        static LLCachedControl<F32> tempManualCtrl(gSavedSettings, "WildfireWeatherTempC", 16.0f);
        static LLCachedControl<bool> tempPhaseCtrl(gSavedSettings, "WildfireWeatherTempPhaseCoupling", true);
        static LLCachedControl<bool> thermalSurfCtrl(gSavedSettings, "WildfireWeatherThermalSurfaceFx", true);
        static LLCachedControl<bool> heatHazeCtrl(gSavedSettings, "WildfireWeatherHeatHaze", true);
        static LLCachedControl<F32> heatHazeStrCtrl(gSavedSettings, "WildfireWeatherHeatHazeStrength", 1.0f);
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
        static LLCachedControl<bool> schedEnabledCtrl(gSavedSettings, "WildfireWeatherScheduleEnabled", false);
        static LLCachedControl<std::string> schedNameCtrl(gSavedSettings, "WildfireWeatherScheduleName", "Nordic Day");
        static LLCachedControl<S32> schedClockCtrl(gSavedSettings, "WildfireWeatherScheduleClockMode", 0);
        static LLCachedControl<F32> schedCycleHoursCtrl(gSavedSettings, "WildfireWeatherScheduleCycleHours", 2.0f);

        // Lazily load persisted schedule on startup when Personal Weather Schedule is enabled.
        // V22: Do not overwrite an unsaved schedule that the user already pushed from the UI.
        static bool sLoadedInitialSchedule = false;
        if (!sLoadedInitialSchedule && static_cast<bool>(schedEnabledCtrl))
        {
            sLoadedInitialSchedule = true;
            if (!globalWeatherDirector().hasActiveSchedule())
            {
                const std::string savedName = static_cast<std::string>(schedNameCtrl);
                WeatherSchedule loaded;
                if (loadWeatherScheduleByName(savedName, loaded))
                {
                    globalWeatherDirector().setActiveSchedule(std::move(loaded));
                }
                else
                {
                    globalWeatherDirector().setActiveSchedule(makeBuiltInWeatherSchedule("Nordic Day"));
                }
            }
        }

        const S32 rawMode = static_cast<S32>(modeCtrl);
        bool waterEnhEnabled = static_cast<bool>(waterEnhCtrl);
        if (!static_cast<bool>(waterEnhMigratedCtrl))
        {
            gSavedSettings.setBOOL("WildfireWaterEnhancedMigrated", TRUE);
            if (rawMode > 0 && !waterEnhEnabled)
            {
                gSavedSettings.setBOOL("WildfireWaterEnhanced", TRUE);
                waterEnhEnabled = true;
            }
        }
        if (rawMode <= 0 && !waterEnhEnabled)
        {
            // Fast zero-cost path when Use Shared Environment is active and Enhanced Water is off.
            WeatherDirector& dir = globalWeatherDirector();
            const FiredodoWeatherFrameSnapshot cur = dir.currentSnapshot();
            if (!cur.active && !cur.enhancedEepActive && !cur.enhancedWaterActive && cur.mode == WeatherMode::SharedEnvironment)
            {
                return cur;
            }
            dir.resetToSharedEnvironment();
            const FiredodoWeatherFrameSnapshot cleared = dir.currentSnapshot();
            publishGlobalWeatherSnapshot(cleared);
            return cleared;
        }

        WeatherDirectorConfig cfg{};
        cfg.mode = (rawMode <= 0) ? WeatherMode::SharedEnvironment
            : ((rawMode == 1) ? WeatherMode::EnhancedEep : WeatherMode::PersonalWeather);
        cfg.enhancedWater = waterEnhEnabled ? EnhancedWaterChoice::On : EnhancedWaterChoice::Off;
        cfg.waterWakesEnabled = static_cast<bool>(waterWakesCtrl);
        cfg.targetPreset = parseWeatherPresetKey(static_cast<std::string>(presetCtrl));
        cfg.climateProfile = parseWeatherClimateProfileKey(static_cast<std::string>(profileCtrl));
        cfg.localSeed = static_cast<std::uint32_t>(std::max<S32>(0, static_cast<S32>(seedCtrl)));
        cfg.enhancedEepStrength = static_cast<float>(enhStrCtrl);
        cfg.waterSeaState = static_cast<float>(waterSeaCtrl);
        cfg.waterWaveStrength = static_cast<float>(waterWaveCtrl);
        cfg.waterGeoWaveScale = static_cast<float>(waterGeoWaveCtrl);
        cfg.waterShoreFoamStrength = static_cast<float>(waterFoamCtrl);
        cfg.waterWhitecapStrength = static_cast<float>(waterWhitecapCtrl);
        cfg.waterWaveLengthScale = static_cast<float>(waterLenCtrl);
        cfg.waterWaveSpeedScale = static_cast<float>(waterSpdCtrl);
        cfg.waterWaveSteepnessScale = static_cast<float>(waterSteepCtrl);
        cfg.waterWaveCrossSwell = static_cast<float>(waterCrossCtrl);
        if (LLEnvironment::instanceExists())
        {
            if (LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater())
            {
                const LLVector3 ns = pwater->getNormalScale();
                const LLVector2 w1 = pwater->getWave1Dir();
                cfg.eepWaveletScale = std::isfinite(ns.mV[VX]) ? ns.mV[VX] : 2.0f;
                cfg.eepWaveDirXY = {w1.mV[VX], w1.mV[VY]};
            }
        }
        cfg.volumetricCloudsEnabled = static_cast<bool>(volCloudsCtrl);
        cfg.weatherAudioEnabled = static_cast<bool>(weatherAudioCtrl);
        cfg.weatherAudioVolume = static_cast<float>(weatherAudioVolCtrl);
        cfg.visibilityOverrideM = static_cast<bool>(visAutoCtrl) ? 0.0f : static_cast<float>(visCtrl);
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
        cfg.avatarWeatherEnabled = static_cast<bool>(avatarSurfCtrl);
        cfg.flowingRainEnabled = static_cast<bool>(flowRainCtrl);
        cfg.flowingRainStrength = static_cast<float>(flowRainStrCtrl);
        cfg.windowRainDropsEnabled = static_cast<bool>(winRainDropsCtrl);
        cfg.snowTrailsEnabled = static_cast<bool>(snowTrailsCtrl);
        cfg.snowDepthCm = static_cast<float>(snowDepthCmCtrl);
        cfg.snowTrailQuality = static_cast<std::uint32_t>(snowTrailQualCtrl);
        cfg.terrainSnowLiftEnabled = static_cast<bool>(terrainLiftCtrl);
        cfg.vehicleAnimeshTracksEnabled = static_cast<bool>(vehAnimeshCtrl);
        cfg.rainSplashesAndDripsEnabled = static_cast<bool>(rainSplashDripCtrl);
        cfg.snowSpindriftAndBreathEnabled = static_cast<bool>(snowSpindriftBreathCtrl);
        cfg.snowFootstepAudioEnabled = static_cast<bool>(snowFootAudioCtrl);
        cfg.keepSnow = static_cast<bool>(keepSnowCtrl);
        cfg.temperatureAuto = static_cast<bool>(tempAutoCtrl);
        cfg.temperatureManualC = static_cast<float>(tempManualCtrl);
        cfg.thermalPhaseCoupling = static_cast<bool>(tempPhaseCtrl);
        cfg.thermalSurfaceFxEnabled = static_cast<bool>(thermalSurfCtrl);
        cfg.heatHazeEnabled = static_cast<bool>(heatHazeCtrl);
        cfg.heatHazeStrength = static_cast<float>(heatHazeStrCtrl);
        if (LLEnvironment::instanceExists())
        {
            LLVector3 sunDir = LLEnvironment::instance().getSunDirection();
            if (LLSettingsSky::ptr_t psky = LLEnvironment::instance().getCurrentSky())
            {
                const LLVector3 sd = psky->getSunDirection();
                if (sd.isFinite() && sd.magVecSquared() > 1e-6f)
                {
                    sunDir = sd;
                }
            }
            if (sunDir.isFinite() && sunDir.magVecSquared() > 1e-6f)
            {
                sunDir.normalize();
                cfg.sunElevationSin = std::clamp(sunDir.mV[VZ], -1.0f, 1.0f);
            }
        }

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
        cfg.cloudsPaused = LLEnvironment::instanceExists() && LLEnvironment::instance().isCloudScrollPaused();
        cfg.regionWindXY = {regionWindX, regionWindY};
        cfg.waterHeightZ = std::isfinite(waterHeightZ) ? waterHeightZ : 20.0f;
        {
            LLViewerCamera* cam = LLViewerCamera::getInstance();
            const LLVector3 camPos = (cam && cam->getOrigin().isFinite())
                ? cam->getOrigin()
                : gAgentCamera.getCameraPositionAgent();
            if (camPos.isFinite())
            {
                cfg.camWorldPos = {camPos.mV[VX], camPos.mV[VY], camPos.mV[VZ]};
            }
            if (cam)
            {
                const LLVector3 camAt = cam->getAtAxis();
                if (camAt.isFinite() && (camAt.mV[VX] * camAt.mV[VX] + camAt.mV[VY] * camAt.mV[VY]) > 1e-4f)
                {
                    cfg.camForwardXY = {camAt.mV[VX], camAt.mV[VY]};
                }
            }
        }

        cfg.scheduleEnabled = static_cast<bool>(schedEnabledCtrl);
        const S32 rawClockMode = std::clamp<S32>(static_cast<S32>(schedClockCtrl), 0, 2);
        cfg.scheduleClockMode = static_cast<WeatherScheduleClockMode>(rawClockMode);
        cfg.scheduleCycleHours = static_cast<float>(schedCycleHoursCtrl);
        if (cfg.scheduleEnabled && cfg.mode == WeatherMode::PersonalWeather && !cfg.previewLocked)
        {
            cfg.localClockDayMinute = readLocalWallClockDayMinute();
            cfg.eepDayProgress01 = -1.0f;
            if (cfg.scheduleClockMode == WeatherScheduleClockMode::ActiveEepDayCycle &&
                LLEnvironment::instanceExists())
            {
                if (auto envInst = LLEnvironment::instance().getCurrentEnvironmentInstance())
                {
                    const F32 prog = static_cast<F32>(envInst->getProgress());
                    if (std::isfinite(prog) && prog >= 0.0f && prog <= 1.0f)
                    {
                        cfg.eepDayProgress01 = prog;
                    }
                }
            }
        }

        const FiredodoWeatherFrameSnapshot snap = globalWeatherDirector().evaluate(cfg, dtSec);
        publishGlobalWeatherSnapshot(snap);
        return snap;
    }
#endif
} // namespace firedodo_weather
