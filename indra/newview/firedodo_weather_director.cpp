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

        // Datadriven weather preset table matching doc/firedodo_vadersystem_plan_2026-12-12.md (Section 2 & 9B+).
        // Trailing 8 fields per preset:
        //   waveLengthScale, waveSpeedScale, waveSteepness, waveCrossSwell,
        //   waveGroupStrength, waveSpreadExp, waveSwellTarget, waveEnergyFloor
        constexpr std::array<WeatherPresetParams, static_cast<std::size_t>(WeatherPresetId::Count)> kWeatherPresets = {{
            // Clear — calm, gentle rolling swell with clean spacing
            {WeatherPresetId::Clear, "clear", "Clear",
             0.10f, 0.00f, 1.0f, 0.05f, 0.00f, 0.75f, 0.00f, 0.00f, 0.0f, 24.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.00f, 0.00f,
             1.30f, 0.80f, 0.45f, 0.08f, 0.30f, 10.5f, 0.35f, 0.00f},
            // Partly Cloudy
            {WeatherPresetId::PartlyCloudy, "partly_cloudy", "Partly Cloudy",
             0.45f, 0.10f, 2.5f, 0.15f, 0.00f, 0.75f, 0.00f, 0.00f, 1200.0f, 40.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.15f, 0.06f,
             1.15f, 0.90f, 0.58f, 0.14f, 0.38f, 9.5f, 0.48f, 0.00f},
            // Overcast
            {WeatherPresetId::Overcast, "overcast", "Overcast",
             0.90f, 0.38f, 3.5f, 0.20f, 0.00f, 0.75f, 0.00f, 0.00f, 420.0f, 48.0f, 2.0f, 0.00f, 0.00f, 0.00f, 0.52f, 0.18f,
             1.05f, 0.95f, 0.72f, 0.25f, 0.45f, 7.5f, 0.65f, 0.00f},
            // Morning Fog — near-glassy slow long swell with wide calm intervals
            {WeatherPresetId::Fog, "fog", "Morning Fog",
             0.65f, 0.22f, 0.5f, 0.05f, 0.00f, 0.75f, 0.00f, 0.00f, 75.0f, 14.0f, 2.0f, 0.25f, 0.00f, 0.00f, 0.34f, 0.14f,
             1.55f, 0.52f, 0.30f, 0.04f, 0.18f, 11.5f, 0.18f, 0.00f},
            // Drizzle
            {WeatherPresetId::Drizzle, "drizzle", "Drizzle",
             0.80f, 0.42f, 2.0f, 0.15f, 0.25f, 0.65f, 0.00f, 0.00f, 260.0f, 44.0f, 2.0f, 0.45f, 0.00f, 0.00f, 0.48f, 0.16f,
             0.88f, 0.92f, 0.60f, 0.20f, 0.28f, 8.0f, 0.42f, 0.00f},
            // Rain — shorter, tighter wind-chop intervals
            {WeatherPresetId::Rain, "rain", "Rain",
             0.95f, 0.58f, 5.0f, 0.35f, 0.65f, 1.00f, 0.00f, 0.00f, 165.0f, 56.0f, 2.0f, 0.85f, 0.00f, 0.00f, 0.68f, 0.20f,
             0.80f, 1.10f, 0.88f, 0.38f, 0.45f, 6.0f, 0.72f, 0.00f},
            // Storm — heavy rolling seas with strong crossing swell & wave sets
            {WeatherPresetId::Storm, "storm", "Storm",
             1.00f, 0.78f, 14.0f, 0.80f, 1.00f, 1.35f, 0.00f, 0.00f, 95.0f, 68.0f, 2.0f, 1.00f, 0.00f, 0.85f, 0.82f, 0.16f,
             1.18f, 1.25f, 1.18f, 0.72f, 0.78f, 4.2f, 1.18f, 0.85f},
            // Sleet
            {WeatherPresetId::Sleet, "sleet", "Sleet",
             0.95f, 0.55f, 7.0f, 0.45f, 0.40f, 0.90f, 0.35f, 0.45f, 140.0f, 50.0f, 2.0f, 0.75f, 0.25f, 0.00f, 0.65f, 0.18f,
             0.82f, 0.96f, 0.78f, 0.34f, 0.42f, 6.5f, 0.62f, 0.00f},
            // Light Snow
            {WeatherPresetId::LightSnow, "light_snow", "Light Snow",
             0.80f, 0.25f, 1.5f, 0.15f, 0.00f, 0.75f, 0.28f, 0.80f, 360.0f, 45.0f, 2.0f, 0.00f, 0.25f, 0.00f, 0.40f, 0.22f,
             1.08f, 0.75f, 0.48f, 0.12f, 0.26f, 9.0f, 0.35f, 0.00f},
            // Heavy Snow
            {WeatherPresetId::HeavySnow, "heavy_snow", "Heavy Snow",
             0.98f, 0.38f, 4.5f, 0.35f, 0.00f, 0.75f, 0.75f, 0.65f, 125.0f, 52.0f, 2.0f, 0.00f, 0.85f, 0.00f, 0.62f, 0.25f,
             0.84f, 0.98f, 0.82f, 0.38f, 0.50f, 5.8f, 0.72f, 0.00f},
            // Blizzard (intense snowstorm & whiteout gusts — whipping short chop, no thunder/lightning in snow!)
            {WeatherPresetId::Blizzard, "blizzard", "Blizzard",
             1.00f, 0.52f, 16.0f, 0.90f, 0.00f, 0.75f, 1.00f, 0.95f, 55.0f, 40.0f, 2.0f, 0.00f, 1.00f, 0.00f, 0.76f, 0.20f,
             0.72f, 1.32f, 1.16f, 0.78f, 0.72f, 3.8f, 1.08f, 0.90f},
            // Thunderstorm (chaotic steep crossing sea, rapid intervals, strong wave sets)
            {WeatherPresetId::Thunderstorm, "thunderstorm", "Thunderstorm",
             1.00f, 0.86f, 15.0f, 0.85f, 1.00f, 1.45f, 0.00f, 0.00f, 85.0f, 72.0f, 2.0f, 1.00f, 0.00f, 1.00f, 0.88f, 0.14f,
             0.96f, 1.36f, 1.28f, 0.88f, 0.85f, 3.6f, 1.30f, 1.10f},
        }};

        inline void computeWaveBandWeights(
            float effLengthScale,
            float swellEnergy,
            float windEnergy,
            float& outLongW,
            float& outMidW,
            float& outChopW) noexcept
        {
            const float lenClamped = sanitizeRange(effLengthScale, 0.40f, 2.50f, 1.0f);
            const float logLen = std::log2(lenClamped);
            const float t = clamp01((logLen + 1.0f) * 0.5f);
            const float swellBoost = std::clamp(0.60f + 0.65f * clamp01(swellEnergy * 0.85f), 0.55f, 1.35f);
            const float chopWindBoost = std::clamp(0.65f + 0.70f * clamp01(windEnergy), 0.60f, 1.45f);
            const float longBase = 0.12f + (1.60f - 0.12f) * (t * t * 0.65f + t * 0.35f);
            const float midBase = std::clamp(1.10f - 0.36f * std::fabs(logLen), 0.45f, 1.15f);
            const float chopBase = 1.55f + (0.24f - 1.55f) * t;
            outLongW = std::clamp(longBase * swellBoost, 0.0f, 2.0f);
            outMidW = std::clamp(midBase * (0.85f + 0.30f * clamp01(swellEnergy * 0.7f)), 0.0f, 2.0f);
            outChopW = std::clamp(chopBase * chopWindBoost, 0.0f, 2.0f);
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
               finiteRange(waterWaveLongWeight, 0.0f, 2.5f) &&
               finiteRange(waterWaveMidWeight, 0.0f, 2.5f) &&
               finiteRange(waterWaveChopWeight, 0.0f, 2.5f) &&
               finiteRange(waterWaveSteepness, 0.05f, 2.0f) &&
               std::isfinite(waterWavePhaseTimeSec) &&
               finiteRange(waterWaveGroupStrength, 0.0f, 1.0f) &&
               finiteRange(waterWaveCrossSwell, 0.0f, 1.0f) &&
               finiteRange(waterWaveSpreadExp, 1.0f, 20.0f) &&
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
                   bit(WeatherPresetId::Thunderstorm);
        case WeatherRandomPool::RainAndStorm:
            return bit(WeatherPresetId::Overcast) |
                   bit(WeatherPresetId::Drizzle) |
                   bit(WeatherPresetId::Rain) |
                   bit(WeatherPresetId::Storm) |
                   bit(WeatherPresetId::Thunderstorm);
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
                {360u,  false, WeatherPresetId::Clear, WeatherRandomPool::FairMild,     0x0FFFu, 15u}, // 06:00 Clear
                {660u,  true,  WeatherPresetId::Clear, WeatherRandomPool::FairMild,     0x0FFFu, 20u}, // 11:00 Random Fair/Mild
                {840u,  true,  WeatherPresetId::Rain,  WeatherRandomPool::RainAndStorm, 0x0FFFu, 12u}, // 14:00 Random Rain & Storm
                {1110u, false, WeatherPresetId::Clear, WeatherRandomPool::FairMild,     0x0FFFu, 15u}, // 18:30 Clear
            };
        }
        else if (templateName == "Winter Cycle")
        {
            s.name = "Winter Cycle";
            s.clockMode = WeatherScheduleClockMode::LocalRealTime;
            s.cycleHours = 2.0f;
            s.entries = {
                {300u,  false, WeatherPresetId::Fog,          WeatherRandomPool::Winter, 0x0FFFu, 15u}, // 05:00 Morning Fog
                {480u,  true,  WeatherPresetId::LightSnow,    WeatherRandomPool::Winter, 0x0FFFu, 15u}, // 08:00 Random Winter
                {1140u, false, WeatherPresetId::LightSnow,    WeatherRandomPool::Winter, 0x0FFFu, 15u}, // 19:00 Light Snow
                {1380u, false, WeatherPresetId::PartlyCloudy, WeatherRandomPool::Winter, 0x0FFFu, 15u}, // 23:00 Partly Cloudy
            };
        }
        else
        {
            s.name = "Nordic Day";
            s.clockMode = WeatherScheduleClockMode::LocalRealTime;
            s.cycleHours = 2.0f;
            s.entries = {
                {330u,  false, WeatherPresetId::Fog,          WeatherRandomPool::NordicCoast, 0x0FFFu, 15u}, // 05:30 Morning Fog
                {510u,  true,  WeatherPresetId::PartlyCloudy, WeatherRandomPool::NordicCoast, 0x0FFFu, 15u}, // 08:30 Random Nordic Coast
                {1050u, false, WeatherPresetId::Clear,        WeatherRandomPool::NordicCoast, 0x0FFFu, 15u}, // 17:30 Evening Sun
                {1320u, false, WeatherPresetId::PartlyCloudy, WeatherRandomPool::NordicCoast, 0x0FFFu, 15u}, // 22:00 Partly Cloudy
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
        mSwellEnergy = 0.35f;
        mAccumWavePhaseTimeSec = 0.0;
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
        mCurWaveLengthScale = 1.30f;
        mCurWaveSpeedScale = 0.80f;
        mCurWaveSteepness = 0.45f;
        mCurWaveCrossSwell = 0.08f;
        mCurWaveGroupStrength = 0.30f;
        mCurWaveSpreadExp = 10.5f;
        mCurWaveEnergyFloor = 0.0f;
        mLightningCooldownSec = 6.0f;
        mLightningFlashAgeSec = 10.0f;
        mManualLightningPending = false;
        mAccumCloudDriftXY = {0.0f, 0.0f};
        mAccumPrecipWindDriftXY = {0.0f, 0.0f};
        mAccumRainFallOffsetM = 0.0f;
        mAccumSnowFallOffsetM = 0.0f;
        mLastScheduleEnabled = false;
        mScheduleLastSlotIndex = -1;
        mScheduleRandomTimerSec = 0.0f;
        mScheduleRollNowPending = false;

        mPublished = FiredodoWeatherFrameSnapshot{};
        mPublished.historyResetSerial = mHistoryResetSerial;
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
        float geoWaveScale,
        const RegionWaterWaveParams* waveParams) noexcept
    {
        const float effStrength = sanitizeRange(waveStrength, 0.0f, 1.5f, 0.0f);
        const float effGeo = sanitizeRange(geoWaveScale, 0.0f, 1.5f, 0.0f);
        if (effStrength <= 1e-3f || effGeo <= 1e-3f ||
            !std::isfinite(worldX) || !std::isfinite(worldY) || !std::isfinite(timeSec))
        {
            return 0.0f;
        }

        const RegionWaterWaveParams defP{};
        const RegionWaterWaveParams& wp = waveParams ? *waveParams : defP;
        const float longW = sanitizeRange(wp.longWeight, 0.0f, 2.0f, 0.55f);
        const float midW = sanitizeRange(wp.midWeight, 0.0f, 2.0f, 1.05f);
        const float chopW = sanitizeRange(wp.chopWeight, 0.0f, 2.0f, 0.90f);
        const float steepMul = sanitizeRange(wp.steepness, 0.1f, 1.4f, 0.65f);
        const float groupStr = clamp01(wp.groupStrength);
        const float crossSwell = clamp01(wp.crossSwell);
        const float spreadExp = sanitizeRange(wp.spreadExp, 2.0f, 14.0f, 8.0f);
        (void)steepMul; // vertical height matches Gerstner sin(phase); steepness shapes horizontal pinch & slope

        const float w1x = sanitizeRange(wave1DirX, -20.0f, 20.0f, 1.05f);
        const float w1y = sanitizeRange(wave1DirY, -20.0f, 20.0f, -0.42f);
        const float w2x = sanitizeRange(wave2DirX, -20.0f, 20.0f, 1.11f);
        const float w2y = sanitizeRange(wave2DirY, -20.0f, 20.0f, -1.16f);
        const float wx = sanitizeRange(windX, -30.0f, 30.0f, 0.0f);
        const float wy = sanitizeRange(windY, -30.0f, 30.0f, 0.0f);

        const float pRawX = w1x + wx * 0.45f;
        const float pRawY = w1y + wy * 0.45f;
        const float pLen = std::sqrt(pRawX * pRawX + pRawY * pRawY);
        const float primaryEnergy = std::clamp(pLen, 0.15f, 7.0f);
        const float domDir1X = (pLen > 1e-4f) ? (pRawX / pLen) : 0.85f;
        const float domDir1Y = (pLen > 1e-4f) ? (pRawY / pLen) : -0.52f;

        // Secondary cross-swell direction from EEP w2Dir (biases smoothly to ~52 deg if nearly parallel).
        float domDir2X = w2x;
        float domDir2Y = w2y;
        const float d2Len = std::sqrt(domDir2X * domDir2X + domDir2Y * domDir2Y);
        if (d2Len > 1e-4f)
        {
            domDir2X /= d2Len;
            domDir2Y /= d2Len;
        }
        else
        {
            domDir2X = domDir1X * 0.5736f - domDir1Y * 0.8192f;
            domDir2Y = domDir1X * 0.8192f + domDir1Y * 0.5736f;
        }
        const float d12Abs = std::fabs(domDir2X * domDir1X + domDir2Y * domDir1Y);
        if (d12Abs > 0.86f)
        {
            const float rotX = domDir1X * 0.6157f - domDir1Y * 0.7880f;
            const float rotY = domDir1X * 0.7880f + domDir1Y * 0.6157f;
            const float blend = smoothstep01(0.86f, 0.99f, d12Abs);
            domDir2X = domDir2X + (rotX - domDir2X) * blend;
            domDir2Y = domDir2Y + (rotY - domDir2Y) * blend;
            const float rLen = std::sqrt(domDir2X * domDir2X + domDir2Y * domDir2Y);
            if (rLen > 1e-4f)
            {
                domDir2X /= rLen;
                domDir2Y /= rLen;
            }
        }

        const float scaleMod = std::clamp(2.0f / std::max(waveletScale, 0.25f), 0.72f, 1.35f);
        const float windEnergy = clamp01(std::sqrt(wx * wx + wy * wy) * 0.065f);
        const float swellBoost = 0.84f + (1.16f - 0.84f) * clamp01(primaryEnergy * 0.25f);
        const float chopBoost = 0.82f + (1.42f - 0.82f) * windEnergy;
        constexpr float kBase = 6.28318530718f / 256.0f;

        // C1-continuous 256m-periodic travelling wave-set envelope (matches GPU firedodoEvalRegionWaterGerstner).
        float groupEnv = 1.0f;
        if (groupStr > 1e-3f)
        {
            constexpr float kInvSqrt5 = 0.4472135955f;
            constexpr float kG0x = 2.0f * kBase;
            constexpr float kG0y = 1.0f * kBase;
            constexpr float kG1x = -1.0f * kBase;
            constexpr float kG1y = 2.0f * kBase;
            const float kGMag = 2.2360679775f * kBase;
            const float omegaG = 0.5f * std::sqrt(9.81f * kGMag);
            const float align0 = domDir1X * (2.0f * kInvSqrt5) + domDir1Y * (1.0f * kInvSqrt5);
            const float align1 = domDir1X * (-1.0f * kInvSqrt5) + domDir1Y * (2.0f * kInvSqrt5);
            const float s0 = (align0 >= 0.0f) ? 1.0f : -1.0f;
            const float s1 = (align1 >= 0.0f) ? 1.0f : -1.0f;
            const float gBeat0 = std::sin(s0 * (kG0x * worldX + kG0y * worldY) - omegaG * timeSec + 0.37f);
            const float gBeat1 = std::sin(s1 * (kG1x * worldX + kG1y * worldY) - omegaG * timeSec + 1.91f);
            const float groupWave = (align0 * align0) * gBeat0 + (align1 * align1) * gBeat1;
            const float rawEnv = std::clamp(0.55f + 0.65f * groupWave, 0.28f, 1.32f);
            groupEnv = 1.0f + (rawEnv - 1.0f) * groupStr;
        }

        // Exact mirror of GPU 3-band (8 + 8 + 8 = 24) 256m-periodic integer wave vectors.
        constexpr float kIntX[24] = {
            // Band 0: Long Swell (~32.8..62.1 m)
              4.0f,   5.0f,   1.0f,  -5.0f,  -6.0f,  -5.0f,  -1.0f,   5.0f,
            // Band 1: Mid Wind-Waves (~12.5..23.3 m)
             11.0f,  12.0f,   2.0f, -14.0f, -13.0f, -11.0f,   1.0f,  10.0f,
            // Band 2: Short Chop (~6.0..9.3 m)
             27.0f,  24.0f,  -3.0f, -22.0f, -37.0f, -19.0f,   5.0f,  31.0f
        };
        constexpr float kIntY[24] = {
            // Band 0: Long Swell
              1.0f,   4.0f,   5.0f,   6.0f,   1.0f,  -3.0f,  -7.0f,  -6.0f,
            // Band 1: Mid Wind-Waves
              0.0f,  11.0f,  13.0f,  15.0f,  -2.0f, -13.0f, -19.0f, -10.0f,
            // Band 2: Short Chop
              5.0f,  23.0f,  41.0f,  21.0f,  -6.0f, -20.0f, -33.0f, -29.0f
        };

        const float bandWeights[3] = {longW, midW, chopW};
        const float crossExp = std::max(spreadExp * 0.85f, 2.5f);
        float totalH = 0.0f;
        for (int i = 0; i < 24; ++i)
        {
            const int band = i >> 3;
            const float bandW = bandWeights[band];
            if (bandW <= 1e-3f)
            {
                continue;
            }
            const float kx = kIntX[i] * kBase;
            const float ky = kIntY[i] * kBase;
            const float kMag = std::sqrt(kx * kx + ky * ky);
            const float invK = 1.0f / std::max(kMag, 1e-5f);
            const float kDirX = kx * invK;
            const float kDirY = ky * invK;

            const float cosHalf1 = clamp01((kDirX * domDir1X + kDirY * domDir1Y) * 0.5f + 0.5f);
            float spread = std::max(0.0f, std::pow(cosHalf1, spreadExp) - 0.025f) * (1.0f / 0.975f);
            if (crossSwell > 1e-3f)
            {
                const float cosHalf2 = clamp01((kDirX * domDir2X + kDirY * domDir2Y) * 0.5f + 0.5f);
                const float spread2 = std::max(0.0f, std::pow(cosHalf2, crossExp) - 0.025f) * (1.0f / 0.975f);
                spread = std::max(spread, spread2 * crossSwell * 0.85f);
            }
            if (spread <= 1e-4f)
            {
                continue;
            }

            const bool isChop = (band == 2);
            const float omega = std::sqrt(9.81f * kMag);
            const float baseA = 0.068f / std::pow(std::max(kMag, 0.11f), 0.90f);
            const float envW = isChop ? (0.85f + 0.15f * groupEnv) : groupEnv;
            const float amp = baseA * bandW * spread * effStrength * scaleMod * envW * (isChop ? chopBoost : swellBoost);
            const float phase = (kx * worldX + ky * worldY) - omega * timeSec + static_cast<float>(i) * 1.618f;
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

        // Enhanced EEP drives wave length, pace, and cross-swell from active LLSettingsWater + region wind + user controls.
        const float eepWavelet = sanitizeRange(cfg.eepWaveletScale, 0.25f, 8.0f, 2.0f);
        const float eepW1Spd = sanitizeRange(cfg.eepWave1Speed, 0.0f, 20.0f, 1.13f);
        const float eepW2Spd = sanitizeRange(cfg.eepWave2Speed, 0.0f, 20.0f, 1.61f);
        const float enhWindMag = std::sqrt(effEnhWindXY[0] * effEnhWindXY[0] + effEnhWindXY[1] * effEnhWindXY[1]);
        const float enhWindEnergy = clamp01(enhWindMag * 0.065f);
        const float userLenMul = sanitizeRange(cfg.waterWaveLengthScale, 0.40f, 2.50f, 1.0f);
        const float userSpdMul = sanitizeRange(cfg.waterWaveSpeedScale, 0.25f, 2.50f, 1.0f);
        const float userSteepMul = sanitizeRange(cfg.waterWaveSteepnessScale, 0.20f, 2.00f, 1.0f);
        const float eepLenAuto = std::clamp(eepWavelet * 0.5f, 0.60f, 1.65f);
        const float eepSpdAuto = std::clamp(0.75f + 0.22f * eepW1Spd, 0.65f, 1.45f);
        const float eepCrossAuto = std::clamp((eepW2Spd / std::max(eepW1Spd + 0.45f, 0.50f)) * 0.52f, 0.08f, 0.85f);
        const float effLen = std::clamp(eepLenAuto * userLenMul, 0.40f, 2.50f);
        const float effSpd = std::clamp(eepSpdAuto * userSpdMul, 0.20f, 3.00f);
        const float effSteep = std::clamp((0.48f + 0.62f * enhWindEnergy) * userSteepMul, 0.15f, 1.40f);
        const float effCross = (std::isfinite(cfg.waterWaveCrossSwell) && cfg.waterWaveCrossSwell >= 0.0f)
            ? clamp01(cfg.waterWaveCrossSwell)
            : eepCrossAuto;
        const float effGroups = (std::isfinite(cfg.waterWaveGroupStrength) && cfg.waterWaveGroupStrength >= 0.0f)
            ? clamp01(cfg.waterWaveGroupStrength)
            : std::clamp(0.28f + 0.42f * enhWindEnergy, 0.15f, 0.80f);
        const float effSpread = std::clamp(10.0f - 5.0f * enhWindEnergy, 3.5f, 12.0f);
        if (dt > 0.0f)
        {
            const float swellTarget = std::clamp(0.28f + 0.85f * enhWindEnergy, 0.20f, 1.25f);
            const float swellRate = (swellTarget >= mSwellEnergy) ? (dt / 12.0f) : (dt / 45.0f);
            mSwellEnergy = approachLinear(mSwellEnergy, swellTarget, swellRate);
            mAccumWavePhaseTimeSec += static_cast<double>(dt) * static_cast<double>(effSpd);
        }
        float longW = 0.55f, midW = 1.05f, chopW = 0.90f;
        computeWaveBandWeights(effLen, mSwellEnergy, enhWindEnergy, longW, midW, chopW);
        out.waterWaveLongWeight = longW;
        out.waterWaveMidWeight = midW;
        out.waterWaveChopWeight = chopW;
        out.waterWaveSteepness = effSteep;
        out.waterWavePhaseTimeSec = static_cast<float>(mAccumWavePhaseTimeSec);
        out.waterWaveGroupStrength = effGroups;
        out.waterWaveCrossSwell = effCross;
        out.waterWaveSpreadExp = effSpread;
        out.waterWaveSwellEnergy = mSwellEnergy;
        out.waterWaveEffLengthScale = effLen;
        out.waterWaveEffSpeedScale = effSpd;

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
        ioSnap.avatarWeatherEnabled = cfg.avatarWeatherEnabled;
        float effWaveStr = sanitizeRange(cfg.waterWaveStrength, 0.0f, 1.5f, 0.0f);
        if (effWaveStr > 0.01f && mCurWaveEnergyFloor > 0.01f)
        {
            effWaveStr = std::max(effWaveStr, mCurWaveEnergyFloor * std::clamp(ioSnap.cloudBlendWeight, 0.35f, 1.0f));
        }
        ioSnap.waterWaveStrength = effWaveStr;
        ioSnap.waterGeoWaveScale = sanitizeRange(cfg.waterGeoWaveScale, 0.0f, 1.5f, 0.75f);
        ioSnap.waterShoreFoamStrength = sanitizeRange(cfg.waterShoreFoamStrength, 0.0f, 1.5f, 0.85f);
        ioSnap.volumetricCloudsEnabled = cfg.volumetricCloudsEnabled;
        ioSnap.weatherAudioEnabled = cfg.weatherAudioEnabled;
        ioSnap.weatherAudioVolume = sanitizeRange(cfg.weatherAudioVolume, 0.0f, 1.5f, 0.75f);

        // Local climate profiles modulate cloud/wind/fog variation AND coastal vs lake wave character.
        // Per plan Section 2, they NEVER auto-start rain or snow; precipitation stays manually chosen.
        float profileLenMul = 1.0f;
        float profileSpdMul = 1.0f;
        float profileSteepMul = 1.0f;
        float profileCrossAdd = 0.0f;
        float profileGroupAdd = 0.0f;
        float profileSwellMul = 1.0f;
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
                profileLenMul = 1.22f;
                profileCrossAdd = 0.14f;
                profileGroupAdd = 0.12f;
                profileSwellMul = 1.15f;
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
                profileLenMul = 0.88f;
                profileSteepMul = 0.92f;
            }
            else if (cfg.climateProfile == WeatherClimateProfile::AlpineWinter)
            {
                ioSnap.cloudCoverage = clamp01(std::max(ioSnap.cloudCoverage, 0.45f + 0.40f * slowWave));
                ioSnap.cloudBlendWeight = std::max(ioSnap.cloudBlendWeight, 0.50f + 0.35f * slowWave);
                ioSnap.windXY[0] *= (1.25f + 0.45f * medWave);
                ioSnap.windXY[1] *= (1.25f + 0.45f * medWave);
                profileLenMul = 0.74f;
                profileSpdMul = 1.06f;
                profileSteepMul = 1.08f;
            }
        }

        // Compute final spectral wave parameters from preset + slow swell memory + climate profile + user controls.
        const float windMag = std::sqrt(ioSnap.windXY[0] * ioSnap.windXY[0] + ioSnap.windXY[1] * ioSnap.windXY[1]);
        const float windEnergy = clamp01(windMag * 0.065f);
        const float userLenMul = sanitizeRange(cfg.waterWaveLengthScale, 0.40f, 2.50f, 1.0f);
        const float userSpdMul = sanitizeRange(cfg.waterWaveSpeedScale, 0.25f, 2.50f, 1.0f);
        const float userSteepMul = sanitizeRange(cfg.waterWaveSteepnessScale, 0.20f, 2.00f, 1.0f);
        const float effLen = std::clamp(mCurWaveLengthScale * profileLenMul * userLenMul, 0.40f, 2.50f);
        const float effSpd = std::clamp(mCurWaveSpeedScale * profileSpdMul * userSpdMul, 0.20f, 3.00f);
        const float effSteep = std::clamp(mCurWaveSteepness * profileSteepMul * userSteepMul, 0.15f, 1.40f);
        const float effCross = (std::isfinite(cfg.waterWaveCrossSwell) && cfg.waterWaveCrossSwell >= 0.0f)
            ? clamp01(cfg.waterWaveCrossSwell)
            : clamp01(mCurWaveCrossSwell + profileCrossAdd);
        const float effGroups = (std::isfinite(cfg.waterWaveGroupStrength) && cfg.waterWaveGroupStrength >= 0.0f)
            ? clamp01(cfg.waterWaveGroupStrength)
            : clamp01(mCurWaveGroupStrength + profileGroupAdd);
        const float effSwell = std::clamp(mSwellEnergy * profileSwellMul, 0.0f, 1.50f);
        float longW = 0.55f, midW = 1.05f, chopW = 0.90f;
        computeWaveBandWeights(effLen, effSwell, windEnergy, longW, midW, chopW);
        ioSnap.waterWaveLongWeight = longW;
        ioSnap.waterWaveMidWeight = midW;
        ioSnap.waterWaveChopWeight = chopW;
        ioSnap.waterWaveSteepness = effSteep;
        ioSnap.waterWaveGroupStrength = effGroups;
        ioSnap.waterWaveCrossSwell = effCross;
        ioSnap.waterWaveSpreadExp = sanitizeRange(mCurWaveSpreadExp, 2.0f, 14.0f, 8.5f);
        ioSnap.waterWaveSwellEnergy = effSwell;
        ioSnap.waterWaveEffLengthScale = effLen;
        ioSnap.waterWaveEffSpeedScale = effSpd;
        // Photo Preview deterministically uses evalTimeSec * effSpd; live mode overwrites with mAccumWavePhaseTimeSec.
        ioSnap.waterWavePhaseTimeSec = evalTimeSec * effSpd;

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
        out.lightningStartWorld = mLightningStartWorld;
        out.lightningEndWorld = mLightningEndWorld;
        out.lightningIsCloudToGround = mLightningIsCloudToGround;
        out.lightningAgeSec = mLightningFlashAgeSec;
        out.lightningBoltId = mLightningBoltId;
        if (mLightningFlashAgeSec >= 0.0f && mLightningFlashAgeSec < 0.72f)
        {
            // Synced with 3D bolt 3-phase animation:
            //   0.000..0.055s: Stepped Leader cloud-break flash ramping toward contact
            //   0.055..0.195s: Explosive Return Stroke peak
            //   0.220..0.380s: Restrike #1 along ionized channel
            //   0.420..0.600s: Soft Restrike #2 / cloud afterglow
            const float a = mLightningFlashAgeSec;
            const float leaderGlow = (a < 0.055f) ? (0.38f + 0.28f * (a / 0.055f)) : 0.0f;
            const float returnStroke = (a >= 0.050f)
                ? std::exp(-std::max(a - 0.055f, 0.0f) * 14.5f) * std::min((a - 0.050f) / 0.010f, 1.0f)
                : 0.0f;
            const float restrike1 = (a >= 0.220f)
                ? (0.68f * std::exp(-(a - 0.220f) * 18.0f) * std::min((a - 0.220f) / 0.012f, 1.0f))
                : 0.0f;
            const float restrike2 = (a >= 0.420f)
                ? (0.38f * std::exp(-(a - 0.420f) * 14.0f) * std::min((a - 0.420f) / 0.015f, 1.0f))
                : 0.0f;
            const float distAtten = std::clamp(1.22f - (mLightningBoltDistM / 3000.0f), 0.45f, 1.0f);
            out.lightningFlashIntensity = clamp01((leaderGlow + returnStroke + restrike1 + restrike2) * distAtten);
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
        mCurWaveLengthScale = preset.waveLengthScale;
        mCurWaveSpeedScale = preset.waveSpeedScale;
        mCurWaveSteepness = preset.waveSteepness;
        mCurWaveCrossSwell = preset.waveCrossSwell;
        mCurWaveGroupStrength = preset.waveGroupStrength;
        mCurWaveSpreadExp = preset.waveSpreadExp;
        mCurWaveEnergyFloor = preset.waveEnergyFloor;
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
            mSwellEnergy = preset.waveSwellTarget;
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

        // Swell energy lags behind the wind peak and persists into Clearing / Drying.
        const float swellRise = smoothstep01(0.18f, 0.48f, t);
        const float swellFall = 1.0f - smoothstep01(0.76f, 1.00f, t);
        mSwellEnergy = 0.25f + (preset.waveSwellTarget - 0.25f) * swellRise * swellFall;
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
            mCurWaveLengthScale = preset.waveLengthScale;
            mCurWaveSpeedScale = preset.waveSpeedScale;
            mCurWaveSteepness = preset.waveSteepness;
            mCurWaveCrossSwell = preset.waveCrossSwell;
            mCurWaveGroupStrength = preset.waveGroupStrength;
            mCurWaveSpreadExp = preset.waveSpreadExp;
            mCurWaveEnergyFloor = preset.waveEnergyFloor;
            mSwellEnergy = preset.waveSwellTarget;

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
            mCurWaveLengthScale = approachLinear(mCurWaveLengthScale, preset.waveLengthScale, paramRate * 1.4f);
            mCurWaveSpeedScale = approachLinear(mCurWaveSpeedScale, preset.waveSpeedScale, paramRate * 1.2f);
            mCurWaveSteepness = approachLinear(mCurWaveSteepness, preset.waveSteepness, paramRate * 1.2f);
            mCurWaveCrossSwell = approachLinear(mCurWaveCrossSwell, preset.waveCrossSwell, paramRate);
            mCurWaveGroupStrength = approachLinear(mCurWaveGroupStrength, preset.waveGroupStrength, paramRate);
            mCurWaveSpreadExp = approachLinear(mCurWaveSpreadExp, preset.waveSpreadExp, paramRate * 10.0f);
            mCurWaveEnergyFloor = approachLinear(mCurWaveEnergyFloor, preset.waveEnergyFloor, paramRate * 1.4f);

            // Real ocean swell builds moderately during storms and decays much more slowly after skies clear.
            const float swellTarget = preset.waveSwellTarget;
            const float swellRate = (swellTarget >= mSwellEnergy)
                ? (dt / std::max(transSec * 1.15f, 3.0f))
                : (dt / std::max(transSec * 4.50f, 20.0f));
            mSwellEnergy = approachLinear(mSwellEnergy, swellTarget, swellRate * 1.35f);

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

        // Phase 4: Organic Poisson + storm-cluster lightning trigger & 3D world strike placement.
        // Strictly disabled on snow/non-thunder presets (only Storm & Thunderstorm emit automatic lightning).
        mLightningFlashAgeSec = std::min(mLightningFlashAgeSec + dt, 10.0f);
        const bool presetAllowsAutoThunder = (preset.thunderRate > 0.05f);
        if (mLastPreset != cfg.targetPreset && preset.thunderRate >= 0.90f)
        {
            // Entering dedicated Thunderstorm triggers a dramatic opening lightning bolt promptly
            mLightningCooldownSec = std::min(mLightningCooldownSec, 2.0f);
        }
        const float effThunderRate = presetAllowsAutoThunder
            ? clamp01(mCurThunderRate * std::max(mPrecipFactor, (preset.thunderRate >= 0.90f) ? (mCloudWindFactor * 0.55f) : 0.0f))
            : 0.0f;
        if (mManualLightningPending || (effThunderRate > 0.05f && dt > 0.0f))
        {
            mLightningCooldownSec -= dt;
            if (mManualLightningPending || mLightningCooldownSec <= 0.0f)
            {
                const bool wasManual = mManualLightningPending;
                mManualLightningPending = false;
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

                // Normalize camera horizontal forward vector for smart visual-cone placement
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
                    // Manual Test Lightning strikes vividly right inside the user's viewport (140..220m, +/-12 deg)!
                    angleRad = fwdAngle + (uAngle * 2.0f - 1.0f) * 0.21f;
                    visualBoltDistM = 140.0f + uDist * 80.0f;
                    mLightningBoltDistM = visualBoltDistM;
                    mLightningIsCloudToGround = true;
                }
                else
                {
                    // 84% inside forward 16:9 viewport cone (+/-38 deg), 16% peripheral/side for natural 360 storm feel
                    if (uFront < 0.84f)
                    {
                        angleRad = fwdAngle + (uAngle * 2.0f - 1.0f) * 0.66f;
                    }
                    else
                    {
                        const float sideSign = (uAngle < 0.5f) ? -1.0f : 1.0f;
                        angleRad = fwdAngle + sideSign * (0.72f + nextU01() * 1.55f);
                    }
                    // 72% vivid close-to-mid strikes (125..380m), 28% distant horizon bolts (380..780m)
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
                        // Distant storm bolts rumble further away acoustically while staying clearly visible on horizon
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
                // Scale visible cloud-exit height to bolt distance (~23..35 deg elevation) so BOTH cloud burst
                // and forked descent into horizon/water stay cleanly inside standard eye-level FOV!
                const float idealTopAboveCam = std::clamp(visualBoltDistM * 0.42f, 82.0f, 220.0f) + uTopZ * 38.0f;
                const float cloudBaseZ = camZ + idealTopAboveCam;
                const float targetX = camX + mLightningDirXY[0] * visualBoltDistM;
                const float targetY = camY + mLightningDirXY[1] * visualBoltDistM;
                const float sideX = -mLightningDirXY[1];
                const float sideY =  mLightningDirXY[0];

                if (mLightningIsCloudToGround)
                {
                    // Natural tilted entry from cloud base down to water/terrain plane
                    const float topShift = (nextU01() * 2.0f - 1.0f) * std::clamp(visualBoltDistM * 0.16f, 18.0f, 52.0f);
                    mLightningStartWorld = {targetX + sideX * topShift, targetY + sideY * topShift, cloudBaseZ};
                    mLightningEndWorld   = {targetX, targetY, baseZ - 4.0f};
                }
                else
                {
                    // Dramatic diagonal cloud-to-cloud fork across the visible storm deck (~14..32 deg elevation)
                    const float span = std::clamp(visualBoltDistM * 0.45f, 65.0f, 210.0f);
                    const float dirSign = (nextU01() < 0.5f) ? -1.0f : 1.0f;
                    const float zMid = camZ + std::clamp(visualBoltDistM * 0.30f, 58.0f, 155.0f);
                    const float zDrop = 24.0f + nextU01() * 48.0f;
                    mLightningStartWorld = {targetX - sideX * (span * 0.5f * dirSign), targetY - sideY * (span * 0.5f * dirSign), zMid + zDrop * 0.55f};
                    mLightningEndWorld   = {targetX + sideX * (span * 0.5f * dirSign), targetY + sideY * (span * 0.5f * dirSign), zMid - zDrop * 0.45f};
                }

                mLightningFlashAgeSec = 0.0f;

                // Natural non-metronomic Poisson + storm-cluster timing:
                //   ~25% quick double/cluster follow-up (0.85..3.2s)
                //   ~55% exponential Poisson interval (3.0..24.0s)
                //   ~20% tense quiet lull (16.0..38.0s)
                if (isHeavyThunderstorm)
                {
                    if (uCluster < 0.28f)
                    {
                        mLightningCooldownSec = 0.85f + uLull * 1.75f;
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
                        mLightningCooldownSec = 1.15f + uLull * 2.05f;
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
            // Integrate monotonic wave phase clock using effective pace/interval scale so slider changes never jump!
            mAccumWavePhaseTimeSec += static_cast<double>(dt) * static_cast<double>(out.waterWaveEffSpeedScale);
        }
        out.waterWavePhaseTimeSec = static_cast<float>(mAccumWavePhaseTimeSec);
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
                        mScheduleCycleMinute = static_cast<float>(schedCopy.entries.front().startMinute);
                    }
                    mScheduleLastSlotIndex = -1;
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

                const bool slotChanged = (mScheduleLastSlotIndex != activeSlotIdx) ||
                                         (mScheduleEvaluatedRevision != revNow) ||
                                         !mLastScheduleEnabled;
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

                // Let each scheduled preset use its natural visibility instead of a stale manual visibility slider override.
                evalCfg.visibilityOverrideM = 0.0f;
                mScheduleLastSlotIndex = activeSlotIdx;
                mScheduleEvaluatedRevision = revNow;
            }
        }
        else
        {
            mScheduleLastSlotIndex = -1;
            mScheduleRandomTimerSec = 0.0f;
        }
        mLastScheduleEnabled = scheduleActiveNow;
        mLastScheduleClockMode = cfg.scheduleClockMode;

        FiredodoWeatherFrameSnapshot snap = evalCfg.previewLocked
            ? evaluatePhotoPreview(evalCfg)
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
        static LLCachedControl<F32> waterWaveCtrl(gSavedSettings, "WildfireWaterWaveStrength", 0.50f);
        static LLCachedControl<F32> waterGeoWaveCtrl(gSavedSettings, "WildfireWaterGeoWaveScale", 0.75f);
        static LLCachedControl<F32> waterFoamCtrl(gSavedSettings, "WildfireWaterShoreFoamStrength", 0.85f);
        static LLCachedControl<F32> waterLenCtrl(gSavedSettings, "WildfireWaterWaveLengthScale", 1.0f);
        static LLCachedControl<F32> waterSpdCtrl(gSavedSettings, "WildfireWaterWaveSpeedScale", 1.0f);
        static LLCachedControl<F32> waterSteepCtrl(gSavedSettings, "WildfireWaterWaveSteepnessScale", 1.0f);
        static LLCachedControl<F32> waterCrossCtrl(gSavedSettings, "WildfireWaterWaveCrossSwell", -1.0f);
        static LLCachedControl<F32> waterGroupCtrl(gSavedSettings, "WildfireWaterWaveGroupStrength", -1.0f);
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
        static LLCachedControl<bool> avatarSurfCtrl(gSavedSettings, "WildfireWeatherAvatarSurface", true);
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
        static bool sLoadedInitialSchedule = false;
        if (!sLoadedInitialSchedule && static_cast<bool>(schedEnabledCtrl))
        {
            sLoadedInitialSchedule = true;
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
        cfg.waterWaveLengthScale = static_cast<float>(waterLenCtrl);
        cfg.waterWaveSpeedScale = static_cast<float>(waterSpdCtrl);
        cfg.waterWaveSteepnessScale = static_cast<float>(waterSteepCtrl);
        cfg.waterWaveCrossSwell = static_cast<float>(waterCrossCtrl);
        cfg.waterWaveGroupStrength = static_cast<float>(waterGroupCtrl);
        if (LLEnvironment::instanceExists())
        {
            if (LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater())
            {
                const LLVector2 w1 = pwater->getWave1Dir();
                const LLVector2 w2 = pwater->getWave2Dir();
                const LLVector3 ns = pwater->getNormalScale();
                cfg.eepWaveletScale = std::isfinite(ns.mV[VX]) ? ns.mV[VX] : 2.0f;
                const float w1Len = static_cast<float>(w1.length());
                const float w2Len = static_cast<float>(w2.length());
                cfg.eepWave1Speed = std::isfinite(w1Len) ? w1Len : 1.13f;
                cfg.eepWave2Speed = std::isfinite(w2Len) ? w2Len : 1.61f;
            }
        }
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
        cfg.avatarWeatherEnabled = static_cast<bool>(avatarSurfCtrl);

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
