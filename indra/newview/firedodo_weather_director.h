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
#include <string_view>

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
    };

    struct WeatherDirectorConfig
    {
        WeatherMode mode = WeatherMode::SharedEnvironment;
        WeatherPresetId targetPreset = WeatherPresetId::Clear;
        WeatherClimateProfile climateProfile = WeatherClimateProfile::Manual;
        std::uint32_t localSeed = 4815u;

        // Enhanced EEP & Region Water waves (Section 5B & 9B/9C/9E)
        float enhancedEepStrength = 0.75f;     // [0..1.5]
        float waterWaveStrength = 0.0f;        // [0..1.5], 0 = exact flat water (normal slope)
        float waterGeoWaveScale = 0.75f;       // [0..1.5], 0 = exact flat water (geometric displacement)
        float waterShoreFoamStrength = 0.85f;  // [0..1.5], depth-driven shoreline foam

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
        bool volumetricCloudsEnabled = false;  // Phase 4 quarter-res volumetric 3D clouds
        bool weatherAudioEnabled = false;      // Phase 4 local hybrid weather audio
        float weatherAudioVolume = 0.75f;      // [0..1.5] weather audio gain multiplier
        float thunderRate = 0.0f;              // [0..1] active storm/blizzard thunder probability
        float lightningFlashIntensity = 0.0f;  // [0..1] instantaneous sheet-lightning glow in sky/clouds
        std::array<float, 2> lightningDirXY{0.7071f, 0.7071f}; // unit world XY bearing of current lightning bolt
        float lightningDistanceM = 1200.0f;    // bolt distance in meters (drives distance/343s thunder delay)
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

        std::uint64_t historyResetSerial = 0u; // incremented on scrub/jump to reset temporal froxel

        bool valid() const noexcept;
        bool hasWeatherFog() const noexcept { return active && (fogExtinction > 1e-5f || fogBankActive); }
        bool hasAnyVolFogFeature() const noexcept { return hasWeatherFog() || (enhancedEepActive && enhancedEepStrength > 1e-3f); }
        bool hasPrecipitation() const noexcept { return active && (rainIntensity > 1e-3f || snowIntensity > 1e-3f); }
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

    // Section 9B/9E: Exact CPU mirror of the 256m-periodic deep-water 4-wave function
    // (omega = sqrt(g * |k|)) used by VSWaterMain / PSWaterMain and the Section 9E waterline audio/view transition.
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
        float geoWaveScale) noexcept;

    const WeatherPresetParams& getWeatherPresetParams(WeatherPresetId id) noexcept;
    WeatherPresetId parseWeatherPresetKey(std::string_view key) noexcept;
    const char* weatherPresetKey(WeatherPresetId id) noexcept;
    WeatherClimateProfile parseWeatherClimateProfileKey(std::string_view key) noexcept;
    const char* weatherClimateProfileKey(WeatherClimateProfile id) noexcept;
    const char* weatherPhaseDisplayName(WeatherPhase phase) noexcept;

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
        float mLiveTimeSec = 0.0f;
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

        // Phase 4: Deterministic storm lightning flash & thunder trigger state
        float mLightningCooldownSec = 6.0f;
        float mLightningFlashAgeSec = 10.0f;
        float mLightningBoltDistM = 1200.0f;
        std::array<float, 2> mLightningDirXY{0.7071f, 0.7071f};
        std::uint64_t mLightningBoltId = 0u;
        bool mManualLightningPending = false;

        std::uint64_t mHistoryResetSerial = 0u;
        FiredodoWeatherFrameSnapshot mPublished{};
    };

    // Thread-safe global bridge between Viewer thread (settings/UI) and D3D12 render thread.
    void publishGlobalWeatherSnapshot(const FiredodoWeatherFrameSnapshot& snap) noexcept;
    FiredodoWeatherFrameSnapshot readGlobalWeatherSnapshot() noexcept;
    WeatherDirector& globalWeatherDirector() noexcept;

#ifndef FIREDODO_WEATHER_STANDALONE
    // Reads gSavedSettings (WildfireWeather*), advances globalWeatherDirector(), and publishes snapshot.
    FiredodoWeatherFrameSnapshot updateWeatherDirectorFromViewerSettings(
        float dtSec,
        float regionWindX,
        float regionWindY,
        float waterHeightZ) noexcept;
#endif
} // namespace firedodo_weather
