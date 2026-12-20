// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_weather_audio.h
 * @brief LGPL v2.1 Hybrid Local Weather Audio Engine for Firedodo / Wildfire.
 *
 * Strictly client-local (TPV 2.k compliant) and 100% LGPL v2.1 clean:
 *  - Ships ZERO third-party audio files in the repository.
 *  - Synthesizes rain, indoor roof-patter, gusting wind, blizzard swirl, and
 *    distance-delayed stereo thunder in real-time C++ DSP above OpenAL Soft.
 *  - Supports optional user-supplied drop-in .ogg / .wav overrides placed locally in
 *    <user_settings>/weather_sounds/ or app_settings/sounds/weather/.
 *  - Smooth indoor low-pass occlusion driven by zero-stall Shelter Map readback.
 */

#pragma once

#include "firedodo_weather_director.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace firedodo_weather
{
    struct WeatherAudioControlState
    {
        bool active = false;                 // true only when Personal Weather audio is enabled & unmuted
        float masterVolume = 0.0f;           // effective gain (SL Master * Ambient * WeatherAudioVolume)
        float rainIntensity = 0.0f;          // [0..1]
        float snowIntensity = 0.0f;          // [0..1]
        float windSpeedMs = 0.0f;            // m/s
        float windGustiness = 0.0f;          // [0..1]
        std::array<float, 2> windDirXY{1.0f, 0.0f};
        std::array<float, 2> listenerRightXY{1.0f, 0.0f}; // camera right vector XY for stereo panning
        std::array<float, 2> listenerForwardXY{0.0f, 1.0f};

        // Indoor / Shelter Map & underwater occlusion [0..1]
        float underRoof = 0.0f;              // [0..1] roof directly overhead
        float enclosure = 0.0f;              // [0..1] 8x8m room enclosure fraction
        float roofDistM = 32.0f;             // ceiling height above listener (m)
        float underwaterFactor = 0.0f;       // [0..1] smooth submergence across waterline (Section 9E)

        // Synced Storm/Blizzard lightning bolt info (schedules distance/343s thunder delay)
        std::uint64_t lightningBoltId = 0u;
        float lightningDistanceM = 1200.0f;
        std::array<float, 2> lightningDirXY{0.7071f, 0.7071f};
    };

    // Lock-free GPU->Audio shelter occlusion bridge (written by D3D12 Shelter Map readback, read by llvieweraudio).
    void publishWeatherAudioShelterMetrics(
        float underRoof,
        float enclosure,
        float roofDistM) noexcept;

    void readWeatherAudioShelterMetrics(
        float& outUnderRoof,
        float& outEnclosure,
        float& outRoofDistM) noexcept;

    // Pure real-time stereo DSP synthesizer + optional local .ogg/.wav override mixer.
    // Fully unit-testable standalone without OpenAL initialization.
    class WeatherAudioSynth
    {
    public:
        static constexpr std::uint32_t kSampleRate = 44100u;

        enum class LayerId : std::uint8_t
        {
            RainLight = 0u,
            RainHeavy = 1u,
            RainRoof = 2u,
            Wind = 3u,
            SnowWind = 4u,
            ThunderClose = 5u,
            ThunderDistant = 6u,
            Count = 7u
        };

        WeatherAudioSynth() noexcept;

        void reset() noexcept;
        void setSampleRate(std::uint32_t sampleRate) noexcept;
        std::uint32_t sampleRate() const noexcept { return mSampleRate; }

        // Optionally scans a local directory for user drop-in .ogg / .wav layers.
        // Missing files transparently fall back to real-time procedural DSP.
        void loadOptionalUserLayers(const std::string& directoryPath) noexcept;
        bool hasUserLayer(LayerId id) const noexcept;

        // Schedules any newly observed lightning bolt and synthesizes stereo float32 frames [-1..1].
        void renderStereoBlock(
            float* outInterleavedLR,
            std::size_t frameCount,
            const WeatherAudioControlState& ctrl) noexcept;

        std::size_t pendingThunderCount() const noexcept { return mPendingThunders.size(); }
        float currentOutdoorCutoffHz() const noexcept { return mCurOutdoorCutoffHz; }

    private:
        struct LoadedClip
        {
            std::vector<float> stereoPcm; // interleaved L/R float32 at mSampleRate
            std::size_t cursorFrame = 0u;
            bool valid() const noexcept { return stereoPcm.size() >= 2u; }
        };

        struct PendingThunder
        {
            float countdownSec = 0.0f;
            float distanceM = 1000.0f;
            std::array<float, 2> dirXY{0.7071f, 0.7071f};
        };

        struct ThunderTap
        {
            float delaySec = 0.0f;
            float attackSec = 0.02f;
            float decayRate = 1.2f;
            float gain = 0.5f;
            float brightness = 0.5f; // 0 = deep sub rumble, 1 = sharp tearing mid-crack
            float panOffset = 0.0f;  // stereo roll drift across the sky
        };

        struct ActiveThunderVoice
        {
            float ageSec = 0.0f;
            float durationSec = 7.0f;
            float distanceM = 1000.0f;
            float panR = 0.5f;
            bool useUserClip = false;
            bool isClose = false;
            std::size_t clipVariantIdx = 0u;
            std::size_t clipCursor = 0u;
            float subPhase = 0.0f;
            float subStartHz = 96.0f;
            float subEndHz = 30.0f;
            float crackBurstTimes[4]{0.0f, 0.025f, 0.065f, 0.115f};
            float crackBurstAmps[4]{1.0f, 0.65f, 0.45f, 0.30f};
            std::array<ThunderTap, 8> taps{};
            float lpStateL = 0.0f;
            float lpStateR = 0.0f;
            float lp2StateL = 0.0f;
            float lp2StateR = 0.0f;
            float midBpL_ic1 = 0.0f;
            float midBpL_ic2 = 0.0f;
            float midBpR_ic1 = 0.0f;
            float midBpR_ic2 = 0.0f;
            float crackBpL_ic1 = 0.0f;
            float crackBpL_ic2 = 0.0f;
            float crackBpR_ic1 = 0.0f;
            float crackBpR_ic2 = 0.0f;
        };

        struct PinkState
        {
            float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f, b3 = 0.0f, b4 = 0.0f, b5 = 0.0f, b6 = 0.0f;
            float process(float white) noexcept;
        };

        struct SvfFilter
        {
            float ic1eq = 0.0f;
            float ic2eq = 0.0f;
            void process(float input, float cutoffHz, float q, float sampleRate,
                         float& outLp, float& outBp, float& outHp) noexcept;
        };

        struct DropVoice
        {
            float env = 0.0f;
            float decay = 0.992f;
            float phase = 0.0f;
            float phaseInc = 0.25f;
            float panR = 0.5f;
            float amp = 0.0f;
            bool isRoof = false;
        };

        float nextWhite() noexcept;
        void sampleLoopClip(LayerId id, float& outL, float& outR) noexcept;
        void spawnDrop(bool isRoof, float intensity, float roofDistM) noexcept;
        void triggerThunderVoice(const PendingThunder& pt, const WeatherAudioControlState& ctrl) noexcept;

        std::uint32_t mSampleRate = kSampleRate;
        std::uint32_t mRngState = 0x243F6A88u;
        std::uint64_t mLastBoltId = 0u;

        // Smoothed per-sample control targets (zipper-free transitions)
        float mCurMaster = 0.0f;
        float mCurRain = 0.0f;
        float mCurSnow = 0.0f;
        float mCurWind = 0.0f;
        float mCurGust = 0.0f;
        float mCurUnderRoof = 0.0f;
        float mCurEnclosure = 0.0f;
        float mCurUnderwater = 0.0f;
        float mCurOutdoorCutoffHz = 17500.0f;
        float mCurWindPanR = 0.5f;

        float mLfoPhaseA = 0.0f;
        float mLfoPhaseB = 1.73f;

        PinkState mPinkRainL{};
        PinkState mPinkRainR{};
        PinkState mPinkWindL{};
        PinkState mPinkWindR{};
        PinkState mPinkRoofL{};
        PinkState mPinkRoofR{};

        SvfFilter mRainToneL{};
        SvfFilter mRainToneR{};
        SvfFilter mWindBpLowL{};
        SvfFilter mWindBpLowR{};
        SvfFilter mWindBpHighL{};
        SvfFilter mWindBpHighR{};
        SvfFilter mRoofToneL{};
        SvfFilter mRoofToneR{};
        SvfFilter mOutdoorOccLpL{};
        SvfFilter mOutdoorOccLpR{};

        std::array<DropVoice, 16> mDrops{};
        std::size_t mNextDropSlot = 0u;

        float mThunderDuckEnv = 0.0f;
        std::vector<PendingThunder> mPendingThunders;
        std::vector<ActiveThunderVoice> mActiveThunders;
        std::array<LoadedClip, static_cast<std::size_t>(LayerId::Count)> mUserClips{};
        std::vector<LoadedClip> mUserThunderCloseVariants;
        std::vector<LoadedClip> mUserThunderDistantVariants;
    };

#ifndef FIREDODO_WEATHER_AUDIO_STANDALONE
    class WeatherAudioEngine
    {
    public:
        static WeatherAudioEngine& instance() noexcept;

        void initialize(const std::string& userSoundDir, const std::string& appSoundDir) noexcept;
        void update(const WeatherAudioControlState& ctrl) noexcept;
        void shutdown() noexcept;

    private:
        WeatherAudioEngine() noexcept = default;
        ~WeatherAudioEngine() noexcept;

        void stopAndDrainOpenAL() noexcept;

        WeatherAudioSynth mSynth{};
        bool mInitialized = false;
        bool mOpenAlReady = false;
        std::uint32_t mAlSource = 0u;
        std::array<std::uint32_t, 4> mAlBuffers{};
        std::vector<float> mScratchStereo;
    };
#endif
} // namespace firedodo_weather
