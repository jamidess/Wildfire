// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_weather_director.h
 * @brief Local client-side Weather Director, Enhanced EEP mode, parametric weather presets,
 *        phase state machine, local climate profiles, OBB fog banks, coastal squall front,
 *        reproducible photo-preview timeline, and POD snapshot for native D3D12 rendering.
 *
 * Strictly client-local (TPV 2.k compliant): driven solely by viewer UI/settings, local time,
 * active EEP lighting, and region wind. Never reads prim tags, parcel descriptions, or scripts,
 * and never performs weather-related network calls. Enhanced EEP refines existing EEP cloud
 * shadows, haze, and water waves and NEVER automatically triggers rain or snow.
 */

#pragma once

#include "firedodo_weather_daylight.h"
#include "firedodo_weather_sea_state.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace firedodo_weather
{
    enum class WeatherMode : std::uint8_t
    {
        SharedEnvironment = 0u,
        EnhancedEep = 1u,
        PersonalWeather = 2u
    };

    enum class EnhancedWaterChoice : std::uint8_t
    {
        FollowWeather = 0u, // Default for headless configs/tests: off in SharedEnvironment, on otherwise.
        Off = 1u,
        On = 2u
    };

    enum class WeatherPresetId : std::uint8_t
    {
        Clear = 0u,
        PartlyCloudy = 1u,
        Overcast = 2u,
        Fog = 3u,
        Drizzle = 4u,
        Rain = 5u,
        Storm = 6u,
        Sleet = 7u,
        LightSnow = 8u,
        HeavySnow = 9u,
        Blizzard = 10u,
        Thunderstorm = 11u,
        Hail = 12u,
        Count = 13u
    };

    enum class WeatherClimateProfile : std::uint8_t
    {
        Manual = 0u,
        NordicCoast = 1u,
        Temperate = 2u,
        AlpineWinter = 3u,
        AridHeat = 4u,
        Count = 5u
    };

    enum class WeatherPhase : std::uint8_t
    {
        Clear = 0u,
        Gathering = 1u,
        Precipitation = 2u,
        Storm = 3u,
        Clearing = 4u,
        Drying = 5u
    };

    enum class WeatherScheduleClockMode : std::uint8_t
    {
        LocalRealTime = 0u,     // Computer's local 24h wall clock
        LocalCycle = 1u,        // Compressed local repeating cycle (e.g. 2h = 24h weather day)
        ActiveEepDayCycle = 2u, // Follows active EEP Day Cycle progress (falls back to LocalRealTime on fixed sky)
        Count = 3u
    };

    enum class WeatherRandomPool : std::uint8_t
    {
        All = 0u,
        FairMild = 1u,
        NordicCoast = 2u,
        RainAndStorm = 3u,
        Winter = 4u,
        CustomMask = 5u,
        Count = 6u
    };

    struct WeatherScheduleEntry
    {
        std::uint16_t startMinute = 0u; // [0..1439] (HH*60 + MM)
        bool isRandom = false;
        WeatherPresetId fixedPreset = WeatherPresetId::Clear;
        WeatherRandomPool randomPool = WeatherRandomPool::NordicCoast;
        std::uint32_t customPresetMask = 0x1FFFu; // bits [0..12] = WeatherPresetId
        std::uint16_t randomIntervalMin = 15u;    // real minutes between random rolls [1..180]
        bool hasTempOverride = false;             // optional per-slot target temperature override
        float targetTempC = 16.0f;                // [-25..+45] C when hasTempOverride is true
    };

    struct WeatherSchedule
    {
        std::string name = "Nordic Day";
        WeatherScheduleClockMode clockMode = WeatherScheduleClockMode::LocalRealTime;
        float cycleHours = 2.0f; // [0.25..24.0] real hours per full 24h weather day when LocalCycle
        std::vector<WeatherScheduleEntry> entries;
    };

    struct WeatherPresetParams
    {
        WeatherPresetId id = WeatherPresetId::Clear;
        const char* key = "clear";
        const char* displayName = "Clear";
        float cloudCoverage = 0.10f;     // [0..1]
        float cloudDarkness = 0.00f;     // [0..1]
        float windSpeedMs = 1.0f;        // m/s
        float windGustiness = 0.05f;     // [0..1]
        float rainRate = 0.0f;           // [0..1]
        float rainDropSize = 0.75f;      // [0.3..1.8]
        float snowRate = 0.0f;           // [0..1]
        float snowSwirl = 0.0f;          // [0..1]
        float fogVisibilityM = 0.0f;     // meters at fogBaseZ (<= 0 means no extra weather fog)
        float fogScaleHeightM = 24.0f;   // meters, strictly positive
        float fogBaseOffsetZ = 2.0f;     // default offset above water height in meters
        float wetnessTarget = 0.0f;      // [0..1]
        float snowCoverTarget = 0.0f;    // [0..1]
        float thunderRate = 0.0f;        // [0..1]
        float sunlightDim = 0.0f;        // [0..1] what the clouds take of the sun's colour (firedodo_weather_daylight.h)
        // The wind that has built the sea in this weather. It has blown over open water for hours, so it is
        // stronger than the wind on land. It decides the waves and the foam (firedodo_weather_sea_state.h).
        float seaWindMs = 1.5f;          // [0..24] m/s
        float baseTempC = 16.0f;         // [-25..+45] typical air temperature (C) for Auto mode
        float hailRate = 0.0f;           // [0..1] hard ice hailstone intensity (Hail preset)
    };

    struct WeatherDirectorConfig
    {
        WeatherMode mode = WeatherMode::SharedEnvironment;
        WeatherPresetId targetPreset = WeatherPresetId::Clear;
        WeatherClimateProfile climateProfile = WeatherClimateProfile::Manual;
        std::uint32_t localSeed = 4815u;

        // Enhanced EEP & Region Water waves (Section 5B & 9B/9C/9E)
        EnhancedWaterChoice enhancedWater = EnhancedWaterChoice::FollowWeather;
        bool waterWakesEnabled = true;          // client-local boat, watercraft, and swimmer wake foam
        float enhancedEepStrength = 0.75f;      // [0..1.5]
        float waterSeaState = -1.0f;            // < 0 = follows the weather, 0..5 = Calm .. Violent storm
        float waterWaveStrength = 0.0f;         // [0..1.5], 0 = exact flat water, 0.5 = as the weather has it
        float waterGeoWaveScale = 0.75f;        // 0 = waves are only drawn on flat water, more = the water itself moves
        float waterShoreFoamStrength = 0.85f;   // [0..1.5], depth-driven shoreline foam
        float waterWhitecapStrength = 1.0f;     // [0..2.0], foam of breaking waves, 1 = as much as in nature
        float waterWaveLengthScale = 1.0f;      // [0.5..2.0], how far it is between the crests, 1 = as the weather has it
        float waterWaveSpeedScale = 1.0f;       // [0.25..2.5], multiplier on the pace of the waves, 1 = real time
        float waterWaveSteepnessScale = 1.0f;   // [0.2..2.0], how sharp the crests are, 1 = as the weather has it
        float waterWaveCrossSwell = -1.0f;      // < 0 = auto, [0..0.75] = share of old swell from another direction
        float eepWaveletScale = 2.0f;           // EEP LLSettingsWater normalScale.x hint
        std::array<float, 2> eepWaveDirXY{0.0f, 0.0f}; // EEP LLSettingsWater wave1Dir hint

        // Phase 4: Volumetric 3D Clouds & LGPL Hybrid Weather Audio
        bool volumetricCloudsEnabled = true;   // quarter-res 3D Perlin-Worley clouds + 2D cloud map
        bool weatherAudioEnabled = true;       // local OpenAL Soft hybrid weather audio + shelter occlusion
        float weatherAudioVolume = 0.75f;      // [0..1.5] local weather audio gain multiplier

        // Height fog & precipitation controls
        float visibilityOverrideM = 0.0f;      // <= 0 uses preset default; > 0 overrides target visibility (m)
        float fogBaseZ = 22.0f;                // world Z altitude for fog base (m)
        float fogScaleHeightM = 18.0f;         // height falloff scale in meters (> 0.5)
        float transitionSec = 20.0f;           // transition duration for live phase changes
        float rainIntensityScale = 1.0f;       // [0..2] user multiplier for precipitation visibility
        float wetnessScale = 1.0f;             // [0..1.5] Phase 3 PBR surface wetness & puddle multiplier
        float snowCoverScale = 1.0f;           // [0..1.5] Phase 3 PBR surface snow cover multiplier
        float windScale = 1.0f;                // [0..2] user wind strength multiplier (0 = calm vertical fall)
        float windDirectionDeg = -1.0f;        // < 0 uses Region Wind; [0..360] sets explicit wind heading
        bool shelterOcclusionEnabled = true;   // top-down roof shelter map occlusion
        bool avatarWeatherEnabled = true;      // rain wetness & snow dusting on own + other avatars outdoors

        // Phase 5: 3-Zone Flowing Rain (walls/windows/slopes/flat) & RDR2-Style Deep Snow + Footprints
        bool flowingRainEnabled = true;        // animated rain rivulets, slope streams & wind-driven sheet flow
        float flowingRainStrength = 1.0f;      // [0..1.5] flowing rain strength multiplier
        bool windowRainDropsEnabled = true;    // stick-slip raindrop streaks on exterior glass/windows
        bool snowTrailsEnabled = true;         // persistent GPU snow trail map + POM snow depth & footprints
        float snowDepthCm = 8.0f;              // [0..30] cm target deep snow cover thickness
        std::uint32_t snowTrailQuality = 0u;   // 0 = Standard (512 / 24m), 1 = Ultra (1024 / 36m)
        bool terrainSnowLiftEnabled = true;    // Stage 2C: synced 3D terrain snow silhouette lift
        bool vehicleAnimeshTracksEnabled = true; // Stage 2C: physical vehicle wheel tracks & Animesh animal tracks
        // Phase 5+: AAA Weather Atmosphere FX & Snow Footstep Audio
        bool rainSplashesAndDripsEnabled = true;    // B2 rain impact splashes + B3 roof eave drips
        bool snowSpindriftAndBreathEnabled = true;  // B4 blizzard ground spindrift + B5 cold breath vapor
        bool snowFootstepAudioEnabled = true;       // B1 synthesized snow crunch footsteps outdoors
        bool keepSnow = false;                      // preserve accumulated snow cover when switching to Clear/Fog

        // Phase 6: Physical Temperature Axis (-25..+45 C), Frost/Ice, Phase Coupling & Heat Haze
        bool temperatureAuto = true;                // true = profile + preset + EEP sun elevation diurnal curve
        float temperatureManualC = 16.0f;           // [-25..+45] C when temperatureAuto == false
        bool thermalPhaseCoupling = true;           // temp drives Rain <-> Sleet <-> Snow phase & melt/freeze
        bool thermalSurfaceFxEnabled = true;        // hoarfrost, window frost, frozen puddles, shore rim ice, heat steam
        bool heatHazeEnabled = true;                // daytime sunlit thermal shimmer (> 28 C)
        float heatHazeStrength = 1.0f;              // [0..1.5] heat haze intensity multiplier
        float sunElevationSin = 0.50f;              // [-1..1] Z component of unit EEP sun direction (diurnal & haze gate)

        // Local OBB Fog Bank (Section 3 & 5C)
        bool fogBankEnabled = false;
        std::array<float, 3> fogBankCenter{128.0f, 128.0f, 22.0f};
        std::array<float, 3> fogBankHalfExtents{35.0f, 35.0f, 12.0f};
        float fogBankFadeM = 10.0f;
        float fogBankVisibilityM = 45.0f;
        float fogBankScaleHeightM = 10.0f;

        // Local Coastal Squall Front (Section 2)
        bool coastalFrontEnabled = false;
        std::array<float, 2> coastalFrontOriginXY{128.0f, 128.0f};
        float coastalFrontHeadingDeg = 45.0f;
        float coastalFrontSpeedMs = 6.0f;
        float coastalFrontHalfWidthM = 45.0f;

        // Photo preview reproducible timeline
        bool previewLocked = false;            // photo-preview reproducible timeline lock
        float previewTimeline01 = 0.5f;        // [0..1] scrub position across full weather arc
        bool cloudsPaused = false;             // V9: pauses 3D volumetric clouds & cloud map drift alongside EEP clouds
        std::array<float, 2> regionWindXY{1.0f, 0.25f}; // region wind hint (m/s)
        std::array<float, 3> camWorldPos{128.0f, 128.0f, 22.0f}; // camera world pos for 3D bolt placement
        std::array<float, 2> camForwardXY{0.0f, 1.0f};           // camera horizontal look dir for FOV bolt placement
        float waterHeightZ = 20.0f;                              // region water plane Z for bolt ground/water strike

        // Personal Weather Schedule (strictly client-local opt-in under PersonalWeather)
        bool scheduleEnabled = false;
        WeatherScheduleClockMode scheduleClockMode = WeatherScheduleClockMode::LocalRealTime;
        float scheduleCycleHours = 2.0f;       // [0.25..24.0] hours per full cycle when LocalCycle
        float localClockDayMinute = 720.0f;    // [0..1440) current local wall-clock minutes since midnight
        float eepDayProgress01 = -1.0f;        // [0..1) active EEP day progress (< 0 if fixed sky)
    };

    // Data-oriented POD frame snapshot passed from viewer thread to D3D12 renderer.
    // Contains zero LLViewerObject*, UI, or heap-owned state.
    struct FiredodoWeatherFrameSnapshot
    {
        bool active = false;                   // true only in PersonalWeather mode
        bool enhancedEepActive = false;        // true in EnhancedEep mode (never starts rain/snow!)
        bool enhancedWaterActive = false;      // true whenever Enhanced Water (3D waves/foam/wakes) is enabled
        bool waterWakesEnabled = false;        // true when boat/swimmer wakes run under Enhanced Water
        WeatherMode mode = WeatherMode::SharedEnvironment;
        WeatherPresetId targetPreset = WeatherPresetId::Clear;
        WeatherClimateProfile climateProfile = WeatherClimateProfile::Manual;
        WeatherPhase phase = WeatherPhase::Clear;
        float phaseProgress = 0.0f;            // [0..1]
        float weatherTimeSec = 0.0f;           // monotonic (live) or deterministic (photo preview)
        float cloudTimeSec = 0.0f;             // V9: monotonic cloud evolution time frozen when Pause EEP Clouds is on
        float enhancedEepStrength = 0.0f;      // [0..1.5]
        float waterWaveStrength = 0.0f;        // [0..1.5], 0 = exact flat water
        float waterGeoWaveScale = 0.0f;        // 0 = waves are only drawn on flat water, more = the water itself moves
        float waterShoreFoamStrength = 0.0f;   // [0..1.5], depth-driven shoreline foam
        float waterWavePhaseTimeSec = 0.0f;    // monotonically integrated phase clock (frozen in Photo Preview)
        float seaWindMs = 0.0f;                // [0..24] m/s, the wind that has built this sea
        std::array<float, 2> seaDirXY{1.0f, 0.0f}; // unit vector, where the waves go
        RegionSeaState sea{};                  // how high, long, steep and white, after the user's sliders
        bool volumetricCloudsEnabled = false;  // Phase 4 quarter-res volumetric 3D clouds
        bool weatherAudioEnabled = false;      // Phase 4 local hybrid weather audio
        float weatherAudioVolume = 0.75f;      // [0..1.5] weather audio gain multiplier
        float thunderRate = 0.0f;              // [0..1] active storm/blizzard thunder probability
        float lightningFlashIntensity = 0.0f;  // [0..1] instantaneous sheet-lightning glow in sky/clouds
        float lightningAgeSec = 10.0f;         // seconds since current bolt initiated (0..0.72s = active 3D bolt)
        std::array<float, 2> lightningDirXY{0.7071f, 0.7071f}; // unit world XY bearing of current lightning bolt
        float lightningDistanceM = 1200.0f;    // bolt distance in meters (drives distance/343s thunder delay)
        std::array<float, 3> lightningStartWorld{128.0f, 380.0f, 340.0f}; // 3D world cloud-base origin of bolt
        std::array<float, 3> lightningEndWorld{128.0f, 380.0f, 20.0f};    // 3D world strike endpoint (water/ground/cloud)
        bool lightningIsCloudToGround = true;  // true = vertical CG/CW strike, false = high cloud-to-cloud fork
        std::uint64_t lightningBoltId = 0u;    // monotonic bolt serial incremented on each new strike
        std::uint64_t thunderCancelSerial = 0u; // incremented when leaving a thunder preset to flush audio queue
        float sunlightScale = 1.0f;            // [0.1..1.0] what the clouds leave of the colour of the sun or the moon
        float cloudCoverage = 0.0f;            // [0..1] minimum/target cloud coverage blend
        float cloudDarkness = 0.0f;            // [0..1] cloud darkening factor
        float cloudBlendWeight = 0.0f;         // [0..1] overall atmosphere modulation strength
        float fogExtinction = 0.0f;            // m^-1 at fogBaseZ (0 = disabled)
        float fogBaseZ = 22.0f;                // world Z in meters
        float fogScaleHeight = 18.0f;          // meters (> 0.5)
        float fogFarMaxDist = 512.0f;          // upper distance clamp for analytical far fog (m)
        float rainIntensity = 0.0f;            // [0..1]
        float rainDropSize = 1.0f;             // [0.3..1.8]
        float snowIntensity = 0.0f;            // [0..1]
        float snowSwirl = 0.0f;                // [0..1]
        float hailIntensity = 0.0f;            // [0..1] hard falling ice pellets
        float precipDensityScale = 1.0f;       // [0..2.0] user Precip Strength boost above 1.0 in heavy weather
        float wetness = 0.0f;                  // [0..1]
        float snowCover = 0.0f;                // [0..1]
        std::array<float, 2> windXY{0.0f, 0.0f}; // horizontal wind in m/s (Z-up)
        float windGustiness = 0.0f;            // [0..1]
        // Monotonically integrated cumulative advection offsets (m) so wind gusts & preset ramps
        // never reverse cloud or precipitation drift direction.
        std::array<float, 2> cloudDriftXY{0.0f, 0.0f};      // exact 2048m periodic cloud advection (m)
        std::array<float, 2> precipWindDriftXY{0.0f, 0.0f}; // cumulative horizontal wind advection (m)
        std::array<float, 2> spindriftDriftXY{0.0f, 0.0f};  // cumulative 2080m-periodic spindrift advection (m)
        std::array<float, 2> diamondDustDriftXY{0.0f, 0.0f}; // cumulative 2000m-periodic diamond-dust advection (m)
        float precipRainFallOffsetM = 0.0f;                 // cumulative rain fall distance (m)
        float precipSnowFallOffsetM = 0.0f;                 // cumulative snow fall distance (m)
        float precipHailFallOffsetM = 0.0f;                 // cumulative hail fall distance (m)
        bool keepSnowActive = false;                        // Fynd 26: true while Keep Snow is holding snow cold on ground
        bool shelterOcclusionEnabled = true;
        bool avatarWeatherEnabled = true;

        // Phase 5: Flowing Rain & Deep Snow Footprints
        bool flowingRainEnabled = true;
        float flowingRainStrength = 1.0f;      // [0..1.5]
        bool windowRainDropsEnabled = true;
        bool snowTrailsEnabled = true;
        float snowDepthCm = 8.0f;              // [0..30] cm
        std::uint32_t snowTrailQuality = 0u;   // 0 = Standard (512 / 24m), 1 = Ultra (1024 / 36m)
        bool terrainSnowLiftEnabled = true;
        bool vehicleAnimeshTracksEnabled = true;
        bool rainSplashesAndDripsEnabled = true;
        bool snowSpindriftAndBreathEnabled = true;
        bool snowFootstepAudioEnabled = true;

        // Phase 6: Physical Temperature & Thermal FX telemetry / GPU state
        float temperatureC = 16.0f;            // [-25..+45] C smoothed air temperature
        float feelsLikeC = 16.0f;              // wind chill (<= 10 C) or apparent heat (>= 26 C)
        float frostCover = 0.0f;               // [0..1] hoarfrost & window frost accumulation
        float iceFreeze = 0.0f;                // [0..1] frozen puddles & calm shore rim ice freeze factor
        float heatHazeIntensity = 0.0f;        // [0..1.5] daytime sunlit thermal shimmer intensity
        float heatSteamIntensity = 0.0f;       // [0..1] rising evaporation steam from warm wet surfaces
        float diamondDustIntensity = 0.0f;     // [0..1] sunlit floating ice crystals in deep cold (<= -10 C)
        float snowPowderFactor = 0.5f;         // [0..1] 1 = dry crisp powder (-10 C), 0 = wet slush (+2 C)
        float sunElevationSin = 0.5f;          // [-1..1] active EEP sun elevation sin
        bool thermalSurfaceFxEnabled = true;
        bool thermalPhaseCoupling = true;
        bool heatHazeEnabled = true;

        // Local OBB Fog Bank
        bool fogBankActive = false;
        std::array<float, 3> fogBankCenter{0.0f, 0.0f, 0.0f};
        std::array<float, 3> fogBankHalfExtents{35.0f, 35.0f, 12.0f};
        float fogBankFadeM = 10.0f;
        float fogBankExtinction = 0.0f;
        float fogBankBaseZ = 22.0f;
        float fogBankScaleHeight = 10.0f;

        // Local Coastal Squall Front
        bool coastalFrontActive = false;
        std::array<float, 2> coastalFrontOriginXY{0.0f, 0.0f};
        std::array<float, 2> coastalFrontDirXY{1.0f, 0.0f};
        float coastalFrontPosAlongDir = 0.0f;
        float coastalFrontHalfWidth = 45.0f;

        // Personal Weather Schedule telemetry (POD)
        bool scheduleActive = false;
        WeatherScheduleClockMode scheduleClockMode = WeatherScheduleClockMode::LocalRealTime;
        bool scheduleEepFallback = false;
        float scheduleDayMinute = 0.0f;            // [0..1440) evaluated schedule clock time
        std::int32_t scheduleActiveSlotIndex = -1;
        std::uint16_t scheduleActiveSlotStartMin = 0u;
        std::uint16_t scheduleNextSlotStartMin = 0u;
        bool scheduleIsRandomSlot = false;
        WeatherRandomPool scheduleRandomPool = WeatherRandomPool::NordicCoast;
        float scheduleRandomRemainingSec = 0.0f;
        bool scheduleNextSlotIsRandom = false;
        WeatherPresetId scheduleNextSlotFixedPreset = WeatherPresetId::Clear;
        WeatherRandomPool scheduleNextSlotRandomPool = WeatherRandomPool::NordicCoast;

        std::uint64_t historyResetSerial = 0u; // incremented on scrub/jump to reset temporal froxel

        bool valid() const noexcept;
        bool hasEnhancedWater() const noexcept { return enhancedWaterActive; }
        bool hasWaterWakes() const noexcept { return enhancedWaterActive && waterWakesEnabled; }
        bool hasWeatherFog() const noexcept { return active && (fogExtinction > 1e-5f || fogBankActive); }
        bool hasAnyVolFogFeature() const noexcept { return hasWeatherFog() || (enhancedEepActive && enhancedEepStrength > 1e-3f); }
        bool hasPrecipitation() const noexcept { return active && (rainIntensity > 1e-3f || snowIntensity > 1e-3f || hailIntensity > 1e-3f); }
        bool hasActiveLightningBolt() const noexcept
        {
            return active && lightningBoltId > 0u && lightningAgeSec >= 0.0f && lightningAgeSec < 0.72f;
        }
        // The first bolt may strike while the clouds gather, before any rain.
        bool lightningComing() const noexcept { return active && targetPreset == WeatherPresetId::Thunderstorm; }
        bool hasSurfaceWeather() const noexcept
        {
            return active && (wetness > 1e-3f || snowCover > 1e-3f ||
                (thermalSurfaceFxEnabled && (frostCover > 1e-3f || iceFreeze > 1e-3f)));
        }
        // Clouds or fog are so thick that they change the light (closed in firedodo_weather_daylight.h)
        bool hasOvercastLight() const noexcept
        {
            return active && (cloudCoverage * cloudBlendWeight > 0.55f || fogExtinction * fogScaleHeight > 0.0975f);
        }
        bool hasSnowTrails() const noexcept { return active && snowTrailsEnabled && snowCover > 0.01f && snowDepthCm > 0.1f; }
        bool hasFlowingRain() const noexcept { return active && flowingRainEnabled && flowingRainStrength > 1e-3f && (wetness > 0.05f || rainIntensity > 0.02f); }
        bool hasRainSplashesOrDrips() const noexcept { return active && rainSplashesAndDripsEnabled && (rainIntensity > 0.08f || wetness > 0.35f); }
        bool hasSnowSpindrift() const noexcept
        {
            const float wSq = windXY[0] * windXY[0] + windXY[1] * windXY[1];
            return active && snowSpindriftAndBreathEnabled &&
                ((snowIntensity > 0.38f && wSq > 9.0f) || (snowCover > 0.40f && wSq > 30.0f));
        }
        bool hasColdBreath() const noexcept
        {
            return active && snowSpindriftAndBreathEnabled &&
                (temperatureC <= 5.0f || snowIntensity > 0.04f || snowCover > 0.16f);
        }
        bool hasHeatSteam() const noexcept
        {
            return active && thermalSurfaceFxEnabled && heatSteamIntensity > 0.02f;
        }
        bool hasDiamondDust() const noexcept
        {
            return active && thermalSurfaceFxEnabled && diamondDustIntensity > 0.02f;
        }
        bool hasAtmoFx() const noexcept
        {
            return hasRainSplashesOrDrips() || hasSnowSpindrift() || hasColdBreath() || hasHeatSteam() || hasDiamondDust();
        }
        bool hasHeatHaze() const noexcept
        {
            return active && heatHazeEnabled && heatHazeIntensity > 0.01f;
        }
        bool hasSnowFootstepAudio() const noexcept { return hasWeatherAudio() && snowFootstepAudioEnabled && snowCover > 0.14f; }
        bool hasCloudMap() const noexcept { return active || (enhancedEepActive && enhancedEepStrength > 1e-3f); }
        bool hasVolumetricClouds() const noexcept
        {
            return volumetricCloudsEnabled && (active || (enhancedEepActive && enhancedEepStrength > 1e-3f));
        }
        bool hasWeatherAudio() const noexcept { return active && weatherAudioEnabled && weatherAudioVolume > 1e-3f; }
        float evalCoastalFrontWeightAtXY(float worldX, float worldY) const noexcept;
        // Phase 3: Coastal front surface accumulation weight (builds as squall arrives, dries gradually in trailing wake).
        float evalCoastalFrontSurfaceWakeAtXY(float worldX, float worldY) const noexcept;
    };

    const WeatherPresetParams& getWeatherPresetParams(WeatherPresetId id) noexcept;
    WeatherPresetId parseWeatherPresetKey(std::string_view key) noexcept;
    const char* weatherPresetKey(WeatherPresetId id) noexcept;
    WeatherClimateProfile parseWeatherClimateProfileKey(std::string_view key) noexcept;
    const char* weatherClimateProfileKey(WeatherClimateProfile id) noexcept;
    bool isWeatherPresetCompatibleWithClimate(WeatherPresetId preset, WeatherClimateProfile profile) noexcept;
    WeatherClimateProfile recommendedClimateForPreset(WeatherPresetId preset) noexcept;
    WeatherPresetId recommendedPresetForClimate(WeatherClimateProfile profile, WeatherPresetId currentPreset) noexcept;
    const char* weatherPhaseDisplayName(WeatherPhase phase) noexcept;

    // Personal Weather Schedule helpers (pure C++20, client-local)
    const char* weatherScheduleClockModeKey(WeatherScheduleClockMode mode) noexcept;
    const char* weatherScheduleClockModeDisplayName(WeatherScheduleClockMode mode) noexcept;
    WeatherScheduleClockMode parseWeatherScheduleClockModeKey(std::string_view key) noexcept;
    const char* weatherRandomPoolKey(WeatherRandomPool pool) noexcept;
    const char* weatherRandomPoolDisplayName(WeatherRandomPool pool) noexcept;
    WeatherRandomPool parseWeatherRandomPoolKey(std::string_view key) noexcept;
    std::uint32_t weatherRandomPoolPresetMask(WeatherRandomPool pool, std::uint32_t customMask = 0x1FFFu) noexcept;
    void normalizeWeatherSchedule(WeatherSchedule& ioSchedule) noexcept;
    WeatherSchedule makeBuiltInWeatherSchedule(std::string_view templateName);
    std::vector<std::string> getBuiltInWeatherScheduleNames();
    std::string sanitizeWeatherScheduleFileStem(std::string_view name);
    std::string formatScheduleDayMinuteHHMM(float dayMinute);

    // Converts visibility distance (m, Koschmieder 2% contrast threshold) to extinction (m^-1).
    float visibilityMetersToExtinction(float visibilityM) noexcept;

    // Pure EEP lighting blend helper: strictly a no-op when !snap.active.
    struct EepLightingBlendValues
    {
        std::array<float, 3> sunRgb{1.0f, 1.0f, 1.0f};
        std::array<float, 3> moonRgb{0.35f, 0.40f, 0.50f};
        std::array<float, 3> ambientRgb{0.25f, 0.25f, 0.25f};
        std::array<float, 3> cloudRawRgb{0.41f, 0.41f, 0.41f};
        float cloudShadow = 0.0f;
        float cloudScale = 0.42f;
        float cloudDensity1 = 1.0f;
    };

    void applyWeatherToEepLighting(
        const FiredodoWeatherFrameSnapshot& snap,
        EepLightingBlendValues& ioLighting) noexcept;

    class WeatherDirector
    {
    public:
        WeatherDirector() noexcept = default;

        void resetToSharedEnvironment() noexcept;
        void requestTemporalHistoryReset() noexcept;
        void restartCoastalFront() noexcept;
        void requestManualLightning() noexcept;
        void shiftLocalZonesForRegionCrossing(float shiftX, float shiftY) noexcept;
        void clearLocalZoneShifts() noexcept;

        // Personal Weather Schedule management (thread-safe against evaluate())
        void setActiveSchedule(WeatherSchedule schedule);
        WeatherSchedule getActiveSchedule() const;
        bool hasActiveSchedule() const noexcept;
        void requestScheduleRandomRollNow() noexcept;
        void jumpLocalCycleToMinute(float dayMinute) noexcept;

        // Advances live state machine or evaluates deterministic photo-preview timeline.
        FiredodoWeatherFrameSnapshot evaluate(const WeatherDirectorConfig& cfg, float dtSec) noexcept;

        FiredodoWeatherFrameSnapshot currentSnapshot() const noexcept;

    private:
        FiredodoWeatherFrameSnapshot evaluateSharedWaterOnly(const WeatherDirectorConfig& cfg, float dtSec) noexcept;
        FiredodoWeatherFrameSnapshot evaluateEnhancedEep(const WeatherDirectorConfig& cfg, float dtSec) noexcept;
        void populateRegionSeaFromEep(
            const WeatherDirectorConfig& cfg,
            const std::array<float, 2>& effWindXY,
            float windScale,
            float dt,
            bool snapAtOnce,
            FiredodoWeatherFrameSnapshot& ioSnap) noexcept;
        FiredodoWeatherFrameSnapshot evaluatePhotoPreview(const WeatherDirectorConfig& cfg, float dtSec) noexcept;
        FiredodoWeatherFrameSnapshot evaluateLive(const WeatherDirectorConfig& cfg, float dtSec) noexcept;
        void triggerLightningBolt(
            const WeatherDirectorConfig& cfg,
            const WeatherPresetParams& preset,
            bool wasManual,
            float effThunderRate) noexcept;
        void advanceWavePhase(const WeatherDirectorConfig& cfg, float dt) noexcept;
        void turnSea(FiredodoWeatherFrameSnapshot& ioSnap, bool atOnce, float dt) noexcept;
        void applyLocalProfileAndZones(
            const WeatherDirectorConfig& cfg,
            float evalTimeSec,
            FiredodoWeatherFrameSnapshot& ioSnap) const noexcept;
        FiredodoWeatherFrameSnapshot buildSnapshotFromFactors(
            const WeatherDirectorConfig& cfg,
            const WeatherPresetParams& preset,
            float cloudWindFactor,
            float fogFactor,
            float precipFactor,
            float wetnessValue,
            float snowValue,
            WeatherPhase phase,
            float phaseProgress,
            float evalTimeSec) const noexcept;

        WeatherMode mLastMode = WeatherMode::SharedEnvironment;
        WeatherPresetId mLastPreset = WeatherPresetId::Clear;
        bool mLastPreviewLocked = false;
        float mLastPreviewTimeline01 = 0.5f;
        float mLastFogBaseZ = 22.0f;
        float mLastFogScaleH = 18.0f;
        float mLastVisibilityOverrideM = 0.0f;
        bool mLastFogBankEnabled = false;
        std::array<float, 3> mLastFogBankCenter{128.0f, 128.0f, 22.0f};
        bool mLastCoastalFrontEnabled = false;

        // Smoothed region wind (10-30 s low-pass per Section 9B)
        std::array<float, 2> mSmoothedRegionWindXY{1.0f, 0.25f};
        bool mHasSmoothedWind = false;

        // Continuous physical factors with realistic hysteresis (0..1)
        float mCloudWindFactor = 0.0f;
        float mFogFactor = 0.0f;
        float mPrecipFactor = 0.0f;
        float mWetness = 0.0f;
        float mSnowCover = 0.0f;
        float mCurrentTempC = 16.0f;
        bool  mTempInitialized = false;
        float mFrostCover = 0.0f;
        float mIceFreeze = 0.0f;
        float mLiveTimeSec = 0.0f;
        float mCloudTimeSec = 0.0f;
        double mAccumWavePhaseTimeSec = 0.0; // monotonic phase clock preventing jumps on speed/interval changes
        float mCoastalFrontElapsedSec = 0.0f;
        mutable std::mutex mLocalZoneShiftMutex;
        std::array<float, 2> mFogBankRegionShiftXY{0.0f, 0.0f};
        std::array<float, 2> mFrontRegionShiftXY{0.0f, 0.0f};
        std::array<float, 2> mLastRawFogBankXY{128.0f, 128.0f};
        std::array<float, 2> mLastRawFrontXY{128.0f, 128.0f};
        bool mHasLastRawZoneOrigins = false;

        // Monotonically integrated advection accumulators (m)
        std::array<float, 2> mAccumCloudDriftXY{0.0f, 0.0f};
        std::array<float, 2> mAccumPrecipWindDriftXY{0.0f, 0.0f};
        std::array<float, 2> mAccumSpindriftDriftXY{0.0f, 0.0f};
        std::array<float, 2> mAccumDiamondDustDriftXY{0.0f, 0.0f};
        float mAccumRainFallOffsetM = 0.0f;
        float mAccumSnowFallOffsetM = 0.0f;
        float mAccumHailFallOffsetM = 0.0f;

        // Tracked smoothed target parameters for smooth preset-to-preset morphing
        float mCurCloudCoverage = 0.10f;
        float mCurCloudDarkness = 0.0f;
        float mCurSunlightDim = 0.0f;
        float mCurWindSpeed = 1.0f;
        float mCurWindGust = 0.05f;
        float mCurFogExtinction = 0.0f;
        float mCurRainRate = 0.0f;
        float mCurRainDropSize = 0.75f;
        float mCurSnowRate = 0.0f;
        float mCurSnowSwirl = 0.0f;
        float mCurHailRate = 0.0f;
        float mCurThunderRate = 0.0f;
        float mCurSeaWind = 1.5f;       // m/s, rises with the weather and falls slower, as a real sea does
        float mSeaAngle = 0.4636f;      // where the waves go (rad), turns slowly after the wind
        bool mHasSeaAngle = false;

        // Phase 4: Client-private Poisson/cluster lightning trigger, 3D world strike coords & flash decay
        float mLightningCooldownSec = 6.0f;
        float mLightningFlashAgeSec = 10.0f;
        float mLightningBoltDistM = 1200.0f;
        std::array<float, 2> mLightningDirXY{0.7071f, 0.7071f};
        std::array<float, 3> mLightningStartWorld{128.0f, 380.0f, 340.0f};
        std::array<float, 3> mLightningEndWorld{128.0f, 380.0f, 20.0f};
        bool mLightningIsCloudToGround = true;
        std::uint64_t mLightningBoltId = 0u;
        std::uint64_t mThunderCancelSerial = 0u;
        std::uint64_t mLightningRngState = 0u;
        bool mManualLightningPending = false;

        // Personal Weather Schedule state (strictly client-private RNG & local cycle timer)
        mutable std::mutex mScheduleMutex;
        WeatherSchedule mActiveSchedule;
        bool mScheduleInitialized = false;
        bool mLastScheduleEnabled = false;
        WeatherScheduleClockMode mLastScheduleClockMode = WeatherScheduleClockMode::LocalRealTime;
        float mScheduleCycleMinute = 330.0f; // starts at first slot when LocalCycle is enabled
        bool mScheduleCycleExplicitJump = false; // V10: preserve user's Jump Cycle target on first enable
        std::int32_t mScheduleLastSlotIndex = -1;
        std::uint16_t mScheduleLastSlotStartMin = 0u;
        bool mScheduleLastSlotIsRandom = false;
        WeatherRandomPool mScheduleLastSlotPool = WeatherRandomPool::NordicCoast;
        std::uint32_t mScheduleLastSlotCustomMask = 0u;
        WeatherPresetId mScheduleRolledPreset = WeatherPresetId::Clear;
        float mScheduleRandomTimerSec = 0.0f;
        bool mScheduleRollNowPending = false;
        std::uint64_t mScheduleRngState = 0u;
        std::uint64_t mScheduleRevision = 0u;
        std::uint64_t mScheduleEvaluatedRevision = 0u;

        std::uint64_t mHistoryResetSerial = 0u;
        FiredodoWeatherFrameSnapshot mPublished{};
    };

    // Thread-safe global bridge between Viewer thread (settings/UI) and D3D12 render thread.
    void publishGlobalWeatherSnapshot(const FiredodoWeatherFrameSnapshot& snap) noexcept;
    FiredodoWeatherFrameSnapshot readGlobalWeatherSnapshot() noexcept;
    WeatherDirector& globalWeatherDirector() noexcept;

#ifndef FIREDODO_WEATHER_STANDALONE
    // Local LLSD XML persistence in user_settings/weather_schedules/ (100% client-local).
    std::vector<std::string> listSavedWeatherSchedules();
    bool saveWeatherScheduleToUserSettings(const WeatherSchedule& schedule, std::string* outError = nullptr);
    bool loadWeatherScheduleByName(std::string_view name, WeatherSchedule& outSchedule);
    bool deleteSavedWeatherSchedule(std::string_view name);
    bool isSavedUserWeatherSchedule(std::string_view name);

    // Reads gSavedSettings (WildfireWeather*), advances globalWeatherDirector(), and publishes snapshot.
    FiredodoWeatherFrameSnapshot updateWeatherDirectorFromViewerSettings(
        float dtSec,
        float regionWindX,
        float regionWindY,
        float waterHeightZ) noexcept;
#endif
} // namespace firedodo_weather
