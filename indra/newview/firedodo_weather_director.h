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
        Count = 12u
    };

    enum class WeatherClimateProfile : std::uint8_t
    {
        Manual = 0u,
        NordicCoast = 1u,
        Temperate = 2u,
        AlpineWinter = 3u,
        Count = 4u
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
        std::uint32_t customPresetMask = 0x0FFFu; // bits [0..11] = WeatherPresetId
        std::uint16_t randomIntervalMin = 15u;    // real minutes between random rolls [1..180]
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
        float sunlightDim = 0.0f;        // [0..1] fraction of direct sunlight attenuated
        float ambientBoost = 0.0f;       // [0..1] fraction of ambient boost under overcast sky
        // Per-weather wave profile (Section 9B+ spectral bands, intervals, steepness & swell memory)
        float waveLengthScale = 1.0f;    // [0.4..2.5] shifts energy across long swell / mid / chop bands
        float waveSpeedScale = 1.0f;     // [0.25..2.5] pace/interval multiplier on deep-water omega
        float waveSteepness = 0.60f;     // [0.2..1.4] Gerstner crest pinch / choppiness
        float waveCrossSwell = 0.12f;    // [0..1] secondary cross-swell train weight (uses EEP w2Dir)
        float waveGroupStrength = 0.32f; // [0..1] slow wave-set / calm-interval envelope strength
        float waveSpreadExp = 8.5f;      // [2..14] directional cone sharpness (lower = wider storm sea)
        float waveSwellTarget = 0.35f;   // [0..1.5] slow-decaying swell memory target
        float waveEnergyFloor = 0.0f;    // [0..1.5] min effective wave strength in severe storms
    };

    struct WeatherDirectorConfig
    {
        WeatherMode mode = WeatherMode::SharedEnvironment;
        WeatherPresetId targetPreset = WeatherPresetId::Clear;
        WeatherClimateProfile climateProfile = WeatherClimateProfile::Manual;
        std::uint32_t localSeed = 4815u;

        // Enhanced EEP & Region Water waves (Section 5B & 9B/9C/9E)
        float enhancedEepStrength = 0.75f;      // [0..1.5]
        float waterWaveStrength = 0.0f;         // [0..1.5], 0 = exact flat water (normal slope)
        float waterGeoWaveScale = 0.75f;        // [0..1.5], 0 = exact flat water (geometric displacement)
        float waterShoreFoamStrength = 0.85f;   // [0..1.5], depth-driven shoreline foam
        float waterWaveLengthScale = 1.0f;      // [0.4..2.5], multiplier around weather/EEP wavelength
        float waterWaveSpeedScale = 1.0f;       // [0.25..2.5], multiplier on wave pace/interval
        float waterWaveSteepnessScale = 1.0f;   // [0.2..2.0], multiplier on crest sharpness/choppiness
        float waterWaveCrossSwell = -1.0f;      // < 0 = auto (weather/EEP w2Dir), [0..1] = manual override
        float waterWaveGroupStrength = -1.0f;   // < 0 = auto (weather preset), [0..1] = manual wave-set override
        float eepWaveletScale = 2.0f;           // EEP LLSettingsWater normalScale.x hint
        float eepWave1Speed = 1.13f;            // EEP |wave1_dir| speed/energy hint
        float eepWave2Speed = 1.61f;            // EEP |wave2_dir| cross-swell hint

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
        WeatherMode mode = WeatherMode::SharedEnvironment;
        WeatherPresetId targetPreset = WeatherPresetId::Clear;
        WeatherClimateProfile climateProfile = WeatherClimateProfile::Manual;
        WeatherPhase phase = WeatherPhase::Clear;
        float phaseProgress = 0.0f;            // [0..1]
        float weatherTimeSec = 0.0f;           // monotonic (live) or deterministic (photo preview)
        float enhancedEepStrength = 0.0f;      // [0..1.5]
        float waterWaveStrength = 0.0f;        // [0..1.5], 0 = exact flat water (normal slope)
        float waterGeoWaveScale = 0.0f;        // [0..1.5], 0 = exact flat water (vertex displacement)
        float waterShoreFoamStrength = 0.0f;   // [0..1.5], depth-driven shoreline foam
        float waterWaveLongWeight = 0.55f;     // [0..2.0], ~32-62m long swell band weight
        float waterWaveMidWeight = 1.05f;      // [0..2.0], ~12-23m mid wind-wave band weight
        float waterWaveChopWeight = 0.90f;     // [0..2.0], ~6-9.5m short chop band weight
        float waterWaveSteepness = 0.65f;      // [0.1..1.4], Gerstner crest sharpness
        float waterWavePhaseTimeSec = 0.0f;    // monotonically integrated phase clock (frozen in Photo Preview)
        float waterWaveGroupStrength = 0.32f;  // [0..1.0], travelling wave-set / calm-interval envelope
        float waterWaveCrossSwell = 0.12f;     // [0..1.0], secondary crossing swell weight (EEP w2Dir)
        float waterWaveSpreadExp = 8.5f;       // [2.0..14.0], directional cone sharpness
        float waterWaveSwellEnergy = 0.35f;    // [0..1.5], lagged post-storm swell memory (telemetry)
        float waterWaveEffLengthScale = 1.0f;  // effective wavelength scale after preset/EEP/profile/user
        float waterWaveEffSpeedScale = 1.0f;   // effective pace/interval scale after preset/EEP/profile/user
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
        float sunlightScale = 1.0f;            // [0.1..1.0] multiplier on direct sun/moon light
        float ambientScale = 1.0f;             // [0.5..1.5] multiplier on ambient sky light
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
        float wetness = 0.0f;                  // [0..1]
        float snowCover = 0.0f;                // [0..1]
        std::array<float, 2> windXY{0.0f, 0.0f}; // horizontal wind in m/s (Z-up)
        float windGustiness = 0.0f;            // [0..1]
        // Monotonically integrated cumulative advection offsets (m) so wind gusts & preset ramps
        // never reverse cloud or precipitation drift direction.
        std::array<float, 2> cloudDriftXY{0.0f, 0.0f};      // exact 2048m periodic cloud advection (m)
        std::array<float, 2> precipWindDriftXY{0.0f, 0.0f}; // cumulative horizontal wind advection (m)
        float precipRainFallOffsetM = 0.0f;                 // cumulative rain fall distance (m)
        float precipSnowFallOffsetM = 0.0f;                 // cumulative snow fall distance (m)
        bool shelterOcclusionEnabled = true;
        bool avatarWeatherEnabled = true;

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
        bool hasWeatherFog() const noexcept { return active && (fogExtinction > 1e-5f || fogBankActive); }
        bool hasAnyVolFogFeature() const noexcept { return hasWeatherFog() || (enhancedEepActive && enhancedEepStrength > 1e-3f); }
        bool hasPrecipitation() const noexcept { return active && (rainIntensity > 1e-3f || snowIntensity > 1e-3f); }
        bool hasActiveLightningBolt() const noexcept
        {
            return active && lightningBoltId > 0u && lightningAgeSec >= 0.0f && lightningAgeSec < 0.72f;
        }
        bool hasSurfaceWeather() const noexcept { return active && (wetness > 1e-3f || snowCover > 1e-3f); }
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

    // Section 9B/9E: Exact CPU mirror of the 256m-periodic 3-band 24-wave Gerstner ocean solver
    // (omega = sqrt(g * |k|)) used by VSWaterMain / PSWaterMain and Section 9E waterline audio/view transition.
    struct RegionWaterWaveParams
    {
        float longWeight = 0.55f;
        float midWeight = 1.05f;
        float chopWeight = 0.90f;
        float steepness = 0.65f;
        float groupStrength = 0.0f;
        float crossSwell = 0.0f;
        float spreadExp = 8.0f;
    };

    inline RegionWaterWaveParams makeRegionWaterWaveParams(const FiredodoWeatherFrameSnapshot& snap) noexcept
    {
        RegionWaterWaveParams p{};
        p.longWeight = snap.waterWaveLongWeight;
        p.midWeight = snap.waterWaveMidWeight;
        p.chopWeight = snap.waterWaveChopWeight;
        p.steepness = snap.waterWaveSteepness;
        p.groupStrength = snap.waterWaveGroupStrength;
        p.crossSwell = snap.waterWaveCrossSwell;
        p.spreadExp = snap.waterWaveSpreadExp;
        return p;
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
        const RegionWaterWaveParams* waveParams = nullptr) noexcept;

    const WeatherPresetParams& getWeatherPresetParams(WeatherPresetId id) noexcept;
    WeatherPresetId parseWeatherPresetKey(std::string_view key) noexcept;
    const char* weatherPresetKey(WeatherPresetId id) noexcept;
    WeatherClimateProfile parseWeatherClimateProfileKey(std::string_view key) noexcept;
    const char* weatherClimateProfileKey(WeatherClimateProfile id) noexcept;
    const char* weatherPhaseDisplayName(WeatherPhase phase) noexcept;

    // Personal Weather Schedule helpers (pure C++20, client-local)
    const char* weatherScheduleClockModeKey(WeatherScheduleClockMode mode) noexcept;
    const char* weatherScheduleClockModeDisplayName(WeatherScheduleClockMode mode) noexcept;
    WeatherScheduleClockMode parseWeatherScheduleClockModeKey(std::string_view key) noexcept;
    const char* weatherRandomPoolKey(WeatherRandomPool pool) noexcept;
    const char* weatherRandomPoolDisplayName(WeatherRandomPool pool) noexcept;
    WeatherRandomPool parseWeatherRandomPoolKey(std::string_view key) noexcept;
    std::uint32_t weatherRandomPoolPresetMask(WeatherRandomPool pool, std::uint32_t customMask = 0x0FFFu) noexcept;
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

        // Personal Weather Schedule management (thread-safe against evaluate())
        void setActiveSchedule(WeatherSchedule schedule);
        WeatherSchedule getActiveSchedule() const;
        void requestScheduleRandomRollNow() noexcept;
        void jumpLocalCycleToMinute(float dayMinute) noexcept;

        // Advances live state machine or evaluates deterministic photo-preview timeline.
        FiredodoWeatherFrameSnapshot evaluate(const WeatherDirectorConfig& cfg, float dtSec) noexcept;

        FiredodoWeatherFrameSnapshot currentSnapshot() const noexcept;

    private:
        FiredodoWeatherFrameSnapshot evaluateEnhancedEep(const WeatherDirectorConfig& cfg, float dtSec) noexcept;
        FiredodoWeatherFrameSnapshot evaluatePhotoPreview(const WeatherDirectorConfig& cfg) noexcept;
        FiredodoWeatherFrameSnapshot evaluateLive(const WeatherDirectorConfig& cfg, float dtSec) noexcept;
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
        float mSwellEnergy = 0.35f; // slow-decaying ocean swell memory after storms
        float mLiveTimeSec = 0.0f;
        double mAccumWavePhaseTimeSec = 0.0; // monotonic phase clock preventing jumps on speed/interval changes
        float mCoastalFrontElapsedSec = 0.0f;

        // Monotonically integrated advection accumulators (m)
        std::array<float, 2> mAccumCloudDriftXY{0.0f, 0.0f};
        std::array<float, 2> mAccumPrecipWindDriftXY{0.0f, 0.0f};
        float mAccumRainFallOffsetM = 0.0f;
        float mAccumSnowFallOffsetM = 0.0f;

        // Tracked smoothed target parameters for smooth preset-to-preset morphing
        float mCurCloudCoverage = 0.10f;
        float mCurCloudDarkness = 0.0f;
        float mCurSunlightDim = 0.0f;
        float mCurAmbientBoost = 0.0f;
        float mCurWindSpeed = 1.0f;
        float mCurWindGust = 0.05f;
        float mCurFogExtinction = 0.0f;
        float mCurRainRate = 0.0f;
        float mCurRainDropSize = 0.75f;
        float mCurSnowRate = 0.0f;
        float mCurSnowSwirl = 0.0f;
        float mCurThunderRate = 0.0f;
        float mCurWaveLengthScale = 1.30f;
        float mCurWaveSpeedScale = 0.80f;
        float mCurWaveSteepness = 0.45f;
        float mCurWaveCrossSwell = 0.08f;
        float mCurWaveGroupStrength = 0.30f;
        float mCurWaveSpreadExp = 10.5f;
        float mCurWaveEnergyFloor = 0.0f;

        // Phase 4: Client-private Poisson/cluster lightning trigger, 3D world strike coords & flash decay
        float mLightningCooldownSec = 6.0f;
        float mLightningFlashAgeSec = 10.0f;
        float mLightningBoltDistM = 1200.0f;
        std::array<float, 2> mLightningDirXY{0.7071f, 0.7071f};
        std::array<float, 3> mLightningStartWorld{128.0f, 380.0f, 340.0f};
        std::array<float, 3> mLightningEndWorld{128.0f, 380.0f, 20.0f};
        bool mLightningIsCloudToGround = true;
        std::uint64_t mLightningBoltId = 0u;
        std::uint64_t mLightningRngState = 0u;
        bool mManualLightningPending = false;

        // Personal Weather Schedule state (strictly client-private RNG & local cycle timer)
        mutable std::mutex mScheduleMutex;
        WeatherSchedule mActiveSchedule;
        bool mScheduleInitialized = false;
        bool mLastScheduleEnabled = false;
        WeatherScheduleClockMode mLastScheduleClockMode = WeatherScheduleClockMode::LocalRealTime;
        float mScheduleCycleMinute = 330.0f; // starts at first slot when LocalCycle is enabled
        std::int32_t mScheduleLastSlotIndex = -1;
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
