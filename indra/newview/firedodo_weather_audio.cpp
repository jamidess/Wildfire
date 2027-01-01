// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_weather_audio.cpp
 * @brief LGPL v2.1 Hybrid Local Weather Audio Engine implementation (OpenAL Soft + real-time DSP
 *        + optional user drop-in .ogg / .wav local layer overrides).
 */

#ifndef FIREDODO_WEATHER_AUDIO_STANDALONE
#include "llviewerprecompiledheaders.h"
#endif

#include "firedodo_weather_audio.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>

#ifndef FIREDODO_WEATHER_AUDIO_STANDALONE
#include "llerror.h"
#if defined(LL_OPENAL)
#include "al.h"
#include "alext.h"
#ifndef AL_FORMAT_STEREO_FLOAT32
#define AL_FORMAT_STEREO_FLOAT32 0x10011
#endif
#endif
#include "vorbis/vorbisfile.h"
#endif

namespace firedodo_weather
{
    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kTwoPi = 6.28318530717958647692f;
        constexpr std::size_t kChunkFrames = 1024u; // ~23.2 ms at 44.1 kHz (cuts footstep latency in half)

        inline float clamp01(float v) noexcept
        {
            if (!std::isfinite(v)) return 0.0f;
            return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
        }

        inline float sanitizeF(float v, float lo, float hi, float defVal) noexcept
        {
            if (!std::isfinite(v)) return defVal;
            return std::clamp(v, lo, hi);
        }

        // Minimal 16-bit PCM WAV loader (mono or stereo -> interleaved stereo float32)
        bool loadSimpleWavStereoFloat(const std::string& path, std::vector<float>& outStereo) noexcept
        {
            std::ifstream f(path, std::ios::binary);
            if (!f.is_open()) return false;
            std::uint8_t header[12] = {};
            if (!f.read(reinterpret_cast<char*>(header), 12) ||
                std::memcmp(header, "RIFF", 4) != 0 ||
                std::memcmp(header + 8, "WAVE", 4) != 0)
            {
                return false;
            }
            std::uint16_t audioFmt = 0u, channels = 0u, bitsPerSample = 0u;
            std::uint32_t dataBytes = 0u;
            bool foundFmt = false, foundData = false;
            while (!foundData)
            {
                std::uint8_t chunkHdr[8] = {};
                if (!f.read(reinterpret_cast<char*>(chunkHdr), 8)) break;
                const std::uint32_t chunkSize =
                    static_cast<std::uint32_t>(chunkHdr[4]) |
                    (static_cast<std::uint32_t>(chunkHdr[5]) << 8u) |
                    (static_cast<std::uint32_t>(chunkHdr[6]) << 16u) |
                    (static_cast<std::uint32_t>(chunkHdr[7]) << 24u);
                if (std::memcmp(chunkHdr, "fmt ", 4) == 0 && chunkSize >= 16u)
                {
                    std::uint8_t fmt[16] = {};
                    if (!f.read(reinterpret_cast<char*>(fmt), 16)) break;
                    audioFmt = static_cast<std::uint16_t>(fmt[0] | (fmt[1] << 8u));
                    channels = static_cast<std::uint16_t>(fmt[2] | (fmt[3] << 8u));
                    bitsPerSample = static_cast<std::uint16_t>(fmt[14] | (fmt[15] << 8u));
                    foundFmt = true;
                    if (chunkSize > 16u) f.seekg(static_cast<std::streamoff>(chunkSize - 16u), std::ios::cur);
                }
                else if (std::memcmp(chunkHdr, "data", 4) == 0)
                {
                    dataBytes = chunkSize;
                    foundData = true;
                }
                else
                {
                    f.seekg(static_cast<std::streamoff>(chunkSize + (chunkSize & 1u)), std::ios::cur);
                }
            }
            if (!foundFmt || !foundData || audioFmt != 1u || bitsPerSample != 16u ||
                (channels != 1u && channels != 2u) || dataBytes == 0u || dataBytes > 32u * 1024u * 1024u)
            {
                return false;
            }
            const std::size_t sampleCount = dataBytes / sizeof(std::int16_t);
            std::vector<std::int16_t> raw(sampleCount);
            f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(sampleCount * sizeof(std::int16_t)));
            const std::size_t readCount = static_cast<std::size_t>(f.gcount()) / sizeof(std::int16_t);
            if (readCount < channels) return false;

            const std::size_t frames = readCount / channels;
            outStereo.resize(frames * 2u);
            constexpr float kScale = 1.0f / 32768.0f;
            if (channels == 2u)
            {
                for (std::size_t i = 0u; i < frames * 2u; ++i)
                {
                    outStereo[i] = static_cast<float>(raw[i]) * kScale;
                }
            }
            else
            {
                for (std::size_t i = 0u; i < frames; ++i)
                {
                    const float s = static_cast<float>(raw[i]) * kScale;
                    outStereo[i * 2u + 0u] = s;
                    outStereo[i * 2u + 1u] = s;
                }
            }
            return !outStereo.empty();
        }

#ifndef FIREDODO_WEATHER_AUDIO_STANDALONE
        bool loadOggVorbisStereoFloat(const std::string& path, std::vector<float>& outStereo) noexcept
        {
            OggVorbis_File vf{};
            if (ov_fopen(path.c_str(), &vf) != 0)
            {
                return false;
            }
            const vorbis_info* vi = ov_info(&vf, -1);
            if (!vi || (vi->channels != 1 && vi->channels != 2))
            {
                ov_clear(&vf);
                return false;
            }
            const int channels = vi->channels;
            outStereo.clear();
            constexpr std::size_t kMaxFrames = 44100u * 60u; // cap at 60s per local layer
            int bitstream = 0;
            float** pcmChannels = nullptr;
            while (outStereo.size() < kMaxFrames * 2u)
            {
                const long n = ov_read_float(&vf, &pcmChannels, 4096, &bitstream);
                if (n <= 0) break;
                const std::size_t oldSz = outStereo.size();
                outStereo.resize(oldSz + static_cast<std::size_t>(n) * 2u);
                for (long i = 0; i < n; ++i)
                {
                    const float l = pcmChannels[0][i];
                    const float r = (channels >= 2) ? pcmChannels[1][i] : l;
                    outStereo[oldSz + static_cast<std::size_t>(i) * 2u + 0u] = l;
                    outStereo[oldSz + static_cast<std::size_t>(i) * 2u + 1u] = r;
                }
            }
            ov_clear(&vf);
            return outStereo.size() >= 2u;
        }
#endif
    } // namespace

    namespace
    {
        std::atomic<float> gWeatherAudioUnderRoof{0.0f};
        std::atomic<float> gWeatherAudioEnclosure{0.0f};
        std::atomic<float> gWeatherAudioRoofDistM{32.0f};
        std::atomic<std::uint64_t> gWeatherSnowStepSerial{0u};
        std::atomic<float> gWeatherSnowStepIntensity{0.0f};
        std::atomic<float> gWeatherSnowStepPanR{0.5f};
        std::atomic<bool> gWeatherSnowStepIsSlush{false};
    } // namespace

    void publishWeatherAudioShelterMetrics(
        float underRoof,
        float enclosure,
        float roofDistM) noexcept
    {
        gWeatherAudioUnderRoof.store(clamp01(underRoof), std::memory_order_relaxed);
        gWeatherAudioEnclosure.store(clamp01(enclosure), std::memory_order_relaxed);
        gWeatherAudioRoofDistM.store(sanitizeF(roofDistM, 0.5f, 32.0f, 32.0f), std::memory_order_relaxed);
    }

    void readWeatherAudioShelterMetrics(
        float& outUnderRoof,
        float& outEnclosure,
        float& outRoofDistM) noexcept
    {
        outUnderRoof = gWeatherAudioUnderRoof.load(std::memory_order_relaxed);
        outEnclosure = gWeatherAudioEnclosure.load(std::memory_order_relaxed);
        outRoofDistM = gWeatherAudioRoofDistM.load(std::memory_order_relaxed);
    }

    void publishWeatherSnowFootstepEvent(
        float intensity,
        float panR,
        bool isSlush) noexcept
    {
        gWeatherSnowStepIntensity.store(clamp01(intensity), std::memory_order_relaxed);
        gWeatherSnowStepPanR.store(sanitizeF(panR, 0.10f, 0.90f, 0.5f), std::memory_order_relaxed);
        gWeatherSnowStepIsSlush.store(isSlush, std::memory_order_relaxed);
        gWeatherSnowStepSerial.fetch_add(1u, std::memory_order_release);
    }

    void readWeatherSnowFootstepEvent(
        std::uint64_t& outSerial,
        float& outIntensity,
        float& outPanR,
        bool& outIsSlush) noexcept
    {
        outSerial = gWeatherSnowStepSerial.load(std::memory_order_acquire);
        outIntensity = gWeatherSnowStepIntensity.load(std::memory_order_relaxed);
        outPanR = gWeatherSnowStepPanR.load(std::memory_order_relaxed);
        outIsSlush = gWeatherSnowStepIsSlush.load(std::memory_order_relaxed);
    }

    float WeatherAudioSynth::PinkState::process(float white) noexcept
    {
        // Paul Kellet refined -3 dB/octave pinking filter
        b0 = 0.99886f * b0 + white * 0.0555179f;
        b1 = 0.99332f * b1 + white * 0.0750759f;
        b2 = 0.96900f * b2 + white * 0.1538520f;
        b3 = 0.86650f * b3 + white * 0.3104856f;
        b4 = 0.55000f * b4 + white * 0.5329522f;
        b5 = -0.7616f * b5 - white * 0.0168980f;
        const float pink = b0 + b1 + b2 + b3 + b4 + b5 + b6 + white * 0.5362f;
        b6 = white * 0.115926f;
        return pink * 0.11f;
    }

    void WeatherAudioSynth::SvfFilter::process(
        float input,
        float cutoffHz,
        float q,
        float sampleRate,
        float& outLp,
        float& outBp,
        float& outHp) noexcept
    {
        // Andrew Simper (Cytomic) trapezoidal State-Variable Filter (unconditionally stable!)
        const float safeFc = std::clamp(cutoffHz, 20.0f, sampleRate * 0.45f);
        const float g = std::tan(kPi * safeFc / sampleRate);
        const float k = 1.0f / std::max(q, 0.25f);
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;
        const float v3 = input - ic2eq;
        const float v1 = a1 * ic1eq + a2 * v3;
        const float v2 = ic2eq + a2 * ic1eq + a3 * v3;
        ic1eq = 2.0f * v1 - ic1eq;
        ic2eq = 2.0f * v2 - ic2eq;
        outLp = v2;
        outBp = v1;
        outHp = input - k * v1 - v2;
    }

    WeatherAudioSynth::WeatherAudioSynth() noexcept
    {
        reset();
    }

    void WeatherAudioSynth::reset() noexcept
    {
        mRngState = 0x243F6A88u;
        mCurMaster = 0.0f;
        mCurRain = 0.0f;
        mCurSnow = 0.0f;
        mCurWind = 0.0f;
        mCurGust = 0.0f;
        mCurUnderRoof = 0.0f;
        mCurEnclosure = 0.0f;
        mCurUnderwater = 0.0f;
        mCurOutdoorCutoffHz = 17500.0f;
        mCurWindPanR = 0.5f;
        mCurWetness = 0.0f;
        mCurSleet = 0.0f;
        mCurHail = 0.0f;
        mCurWaterProx = 0.0f;
        mCurOceanEnergy = 0.0f;
        mGustCooldownSec = 6.0f;
        mLfoPhaseA = 0.0f;
        mLfoPhaseB = 1.73f;
        mOceanWavePhaseA = 0.0f;
        mOceanWavePhaseB = 2.15f;
        mPinkRainL = {};
        mPinkRainR = {};
        mPinkWindL = {};
        mPinkWindR = {};
        mPinkRoofL = {};
        mPinkRoofR = {};
        mPinkOceanL = {};
        mPinkOceanR = {};
        mPinkUnderwL = {};
        mPinkUnderwR = {};
        mRainToneL = {};
        mRainToneR = {};
        mWindBpLowL = {};
        mWindBpLowR = {};
        mWindBpHighL = {};
        mWindBpHighR = {};
        mRoofToneL = {};
        mRoofToneR = {};
        mOceanLpL = {};
        mOceanLpR = {};
        mOceanFoamBpL = {};
        mOceanFoamBpR = {};
        mUnderwLpL = {};
        mUnderwLpR = {};
        mOutdoorOccLpL = {};
        mOutdoorOccLpR = {};
        for (auto& d : mDrops) d = {};
        for (auto& s : mSnowSteps) s = {};
        mNextSnowStepSlot = 0u;
        mLastSnowStepSerial = 0u;
        mLastThunderCancelSerial = 0u;
        mThunderDuckEnv = 0.0f;
        mPendingThunders.clear();
        mActiveThunders.clear();
        mActiveGusts.clear();
    }

    void WeatherAudioSynth::setSampleRate(std::uint32_t sampleRate) noexcept
    {
        mSampleRate = std::clamp(sampleRate, 22050u, 96000u);
    }

    bool WeatherAudioSynth::hasUserLayer(LayerId id) const noexcept
    {
        const std::size_t idx = static_cast<std::size_t>(id);
        return (idx < mUserClips.size()) && mUserClips[idx].valid();
    }

    void WeatherAudioSynth::loadOptionalUserLayers(const std::string& directoryPath) noexcept
    {
        if (directoryPath.empty()) return;
        static constexpr const char* kLayerBaseNames[static_cast<std::size_t>(LayerId::Count)] = {
            "rain_light",
            "rain_heavy",
            "rain_roof",
            "wind",
            "snow_wind",
            "thunder_close",
            "thunder_distant",
            "snow_step",
            "rain_roof_light",
            "rain_drip",
            "sleet_roof",
            "wind_indoor",
            "wind_gust",
            "ocean_calm",
            "ocean_storm",
            "underwater",
            "snow_step_slush",
            "hail_outdoor",
            "hail_roof"
        };
        const std::string sep = (!directoryPath.empty() && (directoryPath.back() == '/' || directoryPath.back() == '\\'))
            ? ""
            : "/";
        for (std::size_t i = 0u; i < static_cast<std::size_t>(LayerId::Count); ++i)
        {
            if (mUserClips[i].valid()) continue;
            const std::string base = directoryPath + sep + kLayerBaseNames[i];
            std::vector<float> pcm;
#ifndef FIREDODO_WEATHER_AUDIO_STANDALONE
            if (loadOggVorbisStereoFloat(base + ".ogg", pcm))
            {
                mUserClips[i].stereoPcm = std::move(pcm);
                mUserClips[i].cursorFrame = 0u;
                continue;
            }
#endif
            if (loadSimpleWavStereoFloat(base + ".wav", pcm))
            {
                mUserClips[i].stereoPcm = std::move(pcm);
                mUserClips[i].cursorFrame = 0u;
            }
        }

        // Also scan optional numbered thunder drop-in variants (thunder_close_1..4, thunder_distant_1..4)
        auto scanVariants = [&](const char* prefix, std::vector<LoadedClip>& outList) {
            for (int n = 1; n <= 4; ++n)
            {
                const std::string base = directoryPath + sep + prefix + "_" + std::to_string(n);
                std::vector<float> pcm;
                bool loaded = false;
#ifndef FIREDODO_WEATHER_AUDIO_STANDALONE
                loaded = loadOggVorbisStereoFloat(base + ".ogg", pcm);
#endif
                if (!loaded)
                {
                    loaded = loadSimpleWavStereoFloat(base + ".wav", pcm);
                }
                if (loaded && pcm.size() >= 2u)
                {
                    LoadedClip clip{};
                    clip.stereoPcm = std::move(pcm);
                    clip.cursorFrame = 0u;
                    outList.push_back(std::move(clip));
                }
            }
        };
        if (mUserThunderCloseVariants.empty())
        {
            scanVariants("thunder_close", mUserThunderCloseVariants);
        }
        if (mUserThunderDistantVariants.empty())
        {
            scanVariants("thunder_distant", mUserThunderDistantVariants);
        }
        if (mUserSnowStepVariants.empty())
        {
            scanVariants("snow_step", mUserSnowStepVariants);
        }
        if (mUserSnowStepSlushVariants.empty())
        {
            scanVariants("snow_step_slush", mUserSnowStepSlushVariants);
        }
        if (mUserWindGustVariants.empty())
        {
            scanVariants("wind_gust", mUserWindGustVariants);
        }
    }

    float WeatherAudioSynth::nextWhite() noexcept
    {
        std::uint32_t x = mRngState;
        x ^= (x << 13u);
        x ^= (x >> 17u);
        x ^= (x << 5u);
        mRngState = x;
        return (static_cast<float>(x & 0x00FFFFFFu) * (1.0f / 8388608.0f)) - 1.0f;
    }

    void WeatherAudioSynth::sampleLoopClip(LayerId id, float& outL, float& outR) noexcept
    {
        auto& clip = mUserClips[static_cast<std::size_t>(id)];
        const std::size_t totalFrames = clip.stereoPcm.size() / 2u;
        if (totalFrames == 0u)
        {
            outL = 0.0f;
            outR = 0.0f;
            return;
        }
        const std::size_t idx = clip.cursorFrame % totalFrames;
        outL = clip.stereoPcm[idx * 2u + 0u];
        outR = clip.stereoPcm[idx * 2u + 1u];
        clip.cursorFrame = (idx + 1u) % totalFrames;
    }

    void WeatherAudioSynth::spawnDrop(bool isRoof, float intensity, float roofDistM) noexcept
    {
        DropVoice& dv = mDrops[mNextDropSlot];
        mNextDropSlot = (mNextDropSlot + 1u) % mDrops.size();
        const float u0 = nextWhite() * 0.5f + 0.5f;
        const float u1 = nextWhite() * 0.5f + 0.5f;
        const float u2 = nextWhite() * 0.5f + 0.5f;
        dv.isRoof = isRoof;
        dv.env = 1.0f;
        dv.phase = 0.0f;
        dv.panR = 0.12f + 0.76f * u1;
        if (isRoof)
        {
            // Warm wooden/tin roof drum resonance (260..780 Hz) scaled by ceiling proximity
            const float freq = 260.0f + u0 * 520.0f;
            dv.phaseInc = kTwoPi * freq / static_cast<float>(mSampleRate);
            dv.decay = std::exp(-1.0f / (static_cast<float>(mSampleRate) * (0.014f + 0.022f * u2)));
            const float prox = std::clamp(5.0f / std::max(roofDistM, 1.5f), 0.30f, 1.15f);
            dv.amp = (0.05f + 0.11f * intensity) * prox * (0.55f + 0.45f * u2);
        }
        else
        {
            // Crisp outdoor droplet splash (1400..4400 Hz, short 4..10 ms ping)
            const float freq = 1400.0f + u0 * 3000.0f;
            dv.phaseInc = kTwoPi * freq / static_cast<float>(mSampleRate);
            dv.decay = std::exp(-1.0f / (static_cast<float>(mSampleRate) * (0.0035f + 0.0065f * u2)));
            dv.amp = (0.025f + 0.065f * intensity) * (0.5f + 0.5f * u2);
        }
    }

    void WeatherAudioSynth::triggerSnowStepVoice(
        float intensity,
        float panR,
        bool isSlush,
        float temperatureC) noexcept
    {
        const float effInt = clamp01(intensity);
        if (effInt <= 0.02f) return;

        auto rand01 = [this]() noexcept -> float {
            return clamp01(nextWhite() * 0.5f + 0.5f);
        };
        SnowStepVoice& sv = mSnowSteps[mNextSnowStepSlot];
        mNextSnowStepSlot = (mNextSnowStepSlot + 1u) % mSnowSteps.size();
        sv = {};
        sv.active = true;
        sv.isSlush = isSlush;
        sv.ageSec = 0.0f;
        sv.intensity = effInt;
        sv.panR = sanitizeF(panR, 0.15f, 0.85f, 0.5f);

        if (isSlush && (!mUserSnowStepSlushVariants.empty() || hasUserLayer(LayerId::SnowStepSlush)))
        {
            sv.useUserClip = true;
            if (!mUserSnowStepSlushVariants.empty())
            {
                sv.clipVariantIdx = (static_cast<std::size_t>(rand01() * static_cast<float>(mUserSnowStepSlushVariants.size()))
                    % mUserSnowStepSlushVariants.size()) + 1u;
            }
            else
            {
                sv.clipVariantIdx = 0u;
            }
            sv.durationSec = 1.10f;
        }
        else if (!mUserSnowStepVariants.empty())
        {
            sv.useUserClip = true;
            sv.clipVariantIdx = (static_cast<std::size_t>(rand01() * static_cast<float>(mUserSnowStepVariants.size()))
                % mUserSnowStepVariants.size()) + 1u;
            sv.durationSec = 1.10f;
        }
        else if (hasUserLayer(LayerId::SnowStep))
        {
            sv.useUserClip = true;
            sv.clipVariantIdx = 0u;
            sv.durationSec = 1.10f;
        }
        else
        {
            // Phase 6: Deep sub-zero snow (-8..-20 C) produces a crisper, higher-pitched brittle crystal squeak;
            // near-freezing snow (-1..+1 C) softens; wet slush (>= 0.5 C) squishes low.
            const float coldPowder01 = clamp01((-2.0f - sanitizeF(temperatureC, -25.0f, 45.0f, -4.0f)) / 14.0f);
            sv.useUserClip = false;
            sv.durationSec = isSlush ? (0.165f + rand01() * 0.055f) : (0.145f + rand01() * 0.055f);
            sv.toeDelaySec = 0.052f + rand01() * 0.026f;
            sv.crunchFreqHz = isSlush
                ? (1150.0f + rand01() * 950.0f)
                : ((2450.0f + coldPowder01 * 1450.0f) + rand01() * (2100.0f + coldPowder01 * 650.0f));
            sv.thumpFreqHz = isSlush
                ? (140.0f + rand01() * 75.0f)
                : (170.0f + coldPowder01 * 40.0f + rand01() * 95.0f);
            sv.grainRateHz = isSlush
                ? (130.0f + rand01() * 90.0f)
                : ((215.0f + coldPowder01 * 95.0f) + rand01() * (185.0f + coldPowder01 * 55.0f));
            sv.grainEnv = 0.85f;
        }
    }

    void WeatherAudioSynth::triggerGustVoice(float windEnergy, float gustiness, float panR) noexcept
    {
        if (mActiveGusts.size() >= 2u) return;
        const bool hasVariants = !mUserWindGustVariants.empty();
        const bool hasBase = hasUserLayer(LayerId::WindGust);
        auto rand01 = [this]() noexcept -> float {
            return clamp01(nextWhite() * 0.5f + 0.5f);
        };
        ActiveGustVoice gv{};
        gv.useVariant = hasVariants;
        // V17: Synthesize a procedural stereo band-passed wind whoosh when no external gust clips exist.
        gv.useProcedural = (!hasVariants && !hasBase);
        gv.variantIdx = hasVariants
            ? (static_cast<std::size_t>(rand01() * static_cast<float>(mUserWindGustVariants.size())) % mUserWindGustVariants.size())
            : 0u;
        gv.cursorFrame = 0u;
        gv.ageSec = 0.0f;
        gv.durationSec = 1.9f + rand01() * 1.4f;
        gv.baseFreqHz = 140.0f + rand01() * 90.0f;
        gv.peakFreqHz = 360.0f + windEnergy * 240.0f + rand01() * 120.0f;
        gv.panR = std::clamp(panR + (rand01() - 0.5f) * 0.30f, 0.12f, 0.88f);
        gv.gain = std::clamp(0.45f + 0.45f * windEnergy * (0.5f + 0.5f * gustiness), 0.35f, 0.95f);
        mActiveGusts.push_back(gv);
    }

    void WeatherAudioSynth::triggerThunderVoice(
        const PendingThunder& pt,
        const WeatherAudioControlState& ctrl) noexcept
    {
        if (mActiveThunders.size() >= 4u)
        {
            mActiveThunders.erase(mActiveThunders.begin());
        }
        auto rand01 = [this]() noexcept -> float {
            return clamp01(nextWhite() * 0.5f + 0.5f);
        };
        ActiveThunderVoice v{};
        v.distanceM = sanitizeF(pt.distanceM, 150.0f, 3500.0f, 1100.0f);
        v.isClose = (v.distanceM < 850.0f);
        const float distNorm = clamp01((v.distanceM - 170.0f) / 1400.0f);
        v.durationSec = 6.2f + distNorm * 2.8f + rand01() * 1.1f;
        const float dotRight = std::clamp(
            pt.dirXY[0] * ctrl.listenerRightXY[0] + pt.dirXY[1] * ctrl.listenerRightXY[1],
            -1.0f, 1.0f);
        v.panR = 0.5f + 0.36f * dotRight;

        // Pick user clip (multi-variant if present, else base layer)
        const auto& variants = v.isClose ? mUserThunderCloseVariants : mUserThunderDistantVariants;
        const LoadedClip* chosenClip = nullptr;
        if (!variants.empty())
        {
            v.useUserClip = true;
            const std::size_t idx = static_cast<std::size_t>(rand01() * static_cast<float>(variants.size())) % variants.size();
            v.clipVariantIdx = idx + 1u; // 1-based indicates variant vector; 0 indicates base mUserClips
            chosenClip = &variants[idx];
        }
        else
        {
            const LayerId clipId = v.isClose ? LayerId::ThunderClose : LayerId::ThunderDistant;
            v.useUserClip = hasUserLayer(clipId);
            v.clipVariantIdx = 0u;
            if (v.useUserClip)
            {
                chosenClip = &mUserClips[static_cast<std::size_t>(clipId)];
            }
        }
        if (chosenClip && !chosenClip->stereoPcm.empty())
        {
            const float clipSec = static_cast<float>(chosenClip->stereoPcm.size() / 2u) / static_cast<float>(mSampleRate);
            v.durationSec = std::clamp(clipSec + 0.05f, 1.0f, 14.0f);
        }
        v.clipCursor = 0u;

        // Per-bolt randomized acoustic N-wave sub-bass sweep & multi-burst whip-crack
        v.subPhase = 0.0f;
        v.subStartHz = 86.0f + rand01() * 34.0f; // 86..120 Hz initial shock
        v.subEndHz   = 26.0f + rand01() * 12.0f; // dives down to 26..38 Hz deep boom
        v.crackBurstTimes[0] = 0.0f;
        v.crackBurstTimes[1] = 0.018f + rand01() * 0.026f;
        v.crackBurstTimes[2] = 0.052f + rand01() * 0.048f;
        v.crackBurstTimes[3] = 0.105f + rand01() * 0.070f;
        v.crackBurstAmps[0]  = 1.00f;
        v.crackBurstAmps[1]  = 0.55f + rand01() * 0.40f;
        v.crackBurstAmps[2]  = 0.40f + rand01() * 0.45f;
        v.crackBurstAmps[3]  = 0.22f + rand01() * 0.38f;

        // 8 unique randomized 3D jagged-channel arrival taps with stereo sky-roll drift
        const float rollDir = (rand01() < 0.5f) ? -1.0f : 1.0f;
        const std::size_t surgeIdx = 2u + (static_cast<std::size_t>(rand01() * 4.0f) % 4u);
        float tCursor = 0.015f;
        for (std::size_t k = 0u; k < v.taps.size(); ++k)
        {
            const float frac = static_cast<float>(k) / static_cast<float>(v.taps.size() - 1u);
            ThunderTap tap{};
            tap.delaySec = tCursor;
            tap.attackSec = 0.014f + frac * 0.095f + distNorm * 0.08f;
            tap.decayRate = std::clamp((3.6f - frac * 2.85f) * (0.78f + rand01() * 0.45f), 0.42f, 5.2f);
            float baseGain = (1.0f - frac * 0.58f) * (0.65f + rand01() * 0.55f);
            if (k == 0u)
            {
                baseGain = 1.15f;
            }
            else if (k == surgeIdx)
            {
                // Classic secondary thunder boom surge mid-roll!
                baseGain = 0.95f + rand01() * 0.35f;
            }
            tap.gain = baseGain;
            tap.brightness = clamp01((1.0f - frac * 0.85f) * (1.0f - distNorm * 0.65f) * (0.7f + 0.5f * rand01()));
            tap.panOffset = rollDir * (frac - 0.35f) * (0.28f + 0.14f * rand01());
            v.taps[k] = tap;

            const float step = (0.14f + frac * 0.72f) * (0.65f + rand01() * 0.85f) * (1.0f + distNorm * 0.35f);
            tCursor += step;
        }
        mActiveThunders.push_back(v);
    }

    void WeatherAudioSynth::renderStereoBlock(
        float* outInterleavedLR,
        std::size_t frameCount,
        const WeatherAudioControlState& ctrl) noexcept
    {
        if (!outInterleavedLR || frameCount == 0u)
        {
            return;
        }

        const float sr = static_cast<float>(mSampleRate);
        const float dtSample = 1.0f / sr;
        const float blockSec = static_cast<float>(frameCount) * dtSample;

        // Detect newly triggered snow/slush footsteps (suppressed indoors under roof or underwater)
        if (ctrl.active && ctrl.snowStepSerial != 0u && ctrl.snowStepSerial != mLastSnowStepSerial)
        {
            mLastSnowStepSerial = ctrl.snowStepSerial;
            if (clamp01(ctrl.underRoof) < 0.65f && clamp01(ctrl.underwaterFactor) < 0.35f)
            {
                triggerSnowStepVoice(ctrl.snowStepIntensity, ctrl.snowStepPanR, ctrl.snowStepIsSlush, ctrl.temperatureC);
            }
        }

        // Flush queued delayed thunder immediately when user leaves a thunderstorm preset
        if (ctrl.thunderCancelSerial != mLastThunderCancelSerial)
        {
            mLastThunderCancelSerial = ctrl.thunderCancelSerial;
            mPendingThunders.clear();
            mActiveThunders.clear();
        }

        // Detect newly triggered lightning bolts and queue distance-delayed thunder (v_sound = 343 m/s)
        if (ctrl.active && ctrl.lightningBoltId != 0u && ctrl.lightningBoltId != mLastBoltId)
        {
            mLastBoltId = ctrl.lightningBoltId;
            if (mPendingThunders.size() < 6u)
            {
                PendingThunder pt{};
                pt.distanceM = sanitizeF(ctrl.lightningDistanceM, 150.0f, 3500.0f, 1100.0f);
                pt.countdownSec = std::clamp(pt.distanceM / 343.0f, 0.20f, 9.0f);
                pt.dirXY = ctrl.lightningDirXY;
                mPendingThunders.push_back(pt);
            }
        }

        // Advance pending thunder countdowns
        for (std::size_t i = 0u; i < mPendingThunders.size(); )
        {
            mPendingThunders[i].countdownSec -= blockSec;
            if (mPendingThunders[i].countdownSec <= 0.0f)
            {
                if (ctrl.active)
                {
                    triggerThunderVoice(mPendingThunders[i], ctrl);
                }
                mPendingThunders.erase(mPendingThunders.begin() + static_cast<std::ptrdiff_t>(i));
            }
            else
            {
                ++i;
            }
        }

        const float tgtMaster = ctrl.active ? sanitizeF(ctrl.masterVolume, 0.0f, 1.5f, 0.0f) : 0.0f;
        const float tgtRain = ctrl.active ? clamp01(ctrl.rainIntensity) : 0.0f;
        const float tgtSnow = ctrl.active ? clamp01(ctrl.snowIntensity) : 0.0f;
        const float tgtWind = ctrl.active ? sanitizeF(ctrl.windSpeedMs / 16.0f, 0.0f, 1.25f, 0.0f) : 0.0f;
        const float tgtGust = ctrl.active ? clamp01(ctrl.windGustiness) : 0.0f;
        const float tgtUnderRoof = clamp01(ctrl.underRoof);
        const float tgtEnclosure = clamp01(ctrl.enclosure);
        const float tgtUnderwater = clamp01(ctrl.underwaterFactor);
        const float tgtWetness = ctrl.active ? clamp01(ctrl.wetness) : 0.0f;
        const float tgtSleet = ctrl.active ? clamp01(ctrl.sleetFactor) : 0.0f;
        const float tgtHail = ctrl.active ? clamp01(ctrl.hailIntensity) : 0.0f;
        const float tgtWaterProx = ctrl.active ? clamp01(ctrl.waterProximity01) : 0.0f;
        const float tgtOceanEnergy = ctrl.active ? clamp01(ctrl.oceanEnergy01) : 0.0f;
        const float roofDistM = sanitizeF(ctrl.roofDistM, 1.0f, 32.0f, 32.0f);

        // Compute listener-relative stereo pan for wind direction
        const float windPanDot = std::clamp(
            ctrl.windDirXY[0] * ctrl.listenerRightXY[0] + ctrl.windDirXY[1] * ctrl.listenerRightXY[1],
            -1.0f, 1.0f);
        const float tgtWindPanR = 0.5f + 0.30f * windPanDot;

        // Smooth indoor / underwater low-pass cutoff target (17.5 kHz outdoors -> ~820 Hz indoors -> 240 Hz underwater)
        const float indoorFactor = std::max(tgtEnclosure, tgtUnderRoof * 0.55f);
        float tgtCutoffHz = 17500.0f * std::pow(820.0f / 17500.0f, indoorFactor);
        if (tgtUnderwater > 0.01f)
        {
            tgtCutoffHz = tgtCutoffHz + (240.0f - tgtCutoffHz) * tgtUnderwater;
        }

        const float smoothFast = 1.0f - std::exp(-dtSample / 0.06f);
        const float smoothOcc  = 1.0f - std::exp(-dtSample / 0.25f);

        const bool hasUserRainL = hasUserLayer(LayerId::RainLight);
        const bool hasUserRainH = hasUserLayer(LayerId::RainHeavy);
        const bool hasUserRoof  = hasUserLayer(LayerId::RainRoof);
        const bool hasUserRoofL = hasUserLayer(LayerId::RainRoofLight);
        const bool hasUserDrip  = hasUserLayer(LayerId::RainDrip);
        const bool hasUserSleet = hasUserLayer(LayerId::SleetRoof);
        const bool hasUserHailOut = hasUserLayer(LayerId::HailOutdoor);
        const bool hasUserHailRoof = hasUserLayer(LayerId::HailRoof);
        const bool hasUserWind  = hasUserLayer(LayerId::Wind);
        const bool hasUserWindIn = hasUserLayer(LayerId::WindIndoor);
        const bool hasUserSnowW = hasUserLayer(LayerId::SnowWind);
        const bool hasUserOceanC = hasUserLayer(LayerId::OceanCalm);
        const bool hasUserOceanS = hasUserLayer(LayerId::OceanStorm);
        const bool hasUserUnderW = hasUserLayer(LayerId::Underwater);
        const bool hasAnyGust = hasUserLayer(LayerId::WindGust) || !mUserWindGustVariants.empty();

        // Schedule occasional one-shot wind gusts synchronized with live gustiness (only during strong wind > 7.5 m/s).
        // V17: Always available via procedural DSP fallback even without external user audio files.
        (void)hasAnyGust;
        if (ctrl.active && (tgtWind * 16.0f) > 7.5f && tgtGust > 0.25f)
        {
            mGustCooldownSec -= blockSec;
            if (mGustCooldownSec <= 0.0f)
            {
                triggerGustVoice(clamp01(tgtWind * 0.85f), tgtGust, tgtWindPanR);
                const float r = clamp01(nextWhite() * 0.5f + 0.5f);
                mGustCooldownSec = std::clamp((14.0f - tgtGust * 7.5f) * (0.65f + 0.70f * r), 4.5f, 18.0f);
            }
        }
        else if (mGustCooldownSec < 3.5f)
        {
            mGustCooldownSec = 3.5f;
        }

        for (std::size_t fi = 0u; fi < frameCount; ++fi)
        {
            mCurMaster += (tgtMaster - mCurMaster) * smoothFast;
            mCurRain += (tgtRain - mCurRain) * smoothFast;
            mCurSnow += (tgtSnow - mCurSnow) * smoothFast;
            mCurWind += (tgtWind - mCurWind) * smoothFast;
            mCurGust += (tgtGust - mCurGust) * smoothFast;
            mCurUnderRoof += (tgtUnderRoof - mCurUnderRoof) * smoothOcc;
            mCurEnclosure += (tgtEnclosure - mCurEnclosure) * smoothOcc;
            mCurUnderwater += (tgtUnderwater - mCurUnderwater) * smoothFast;
            mCurWetness += (tgtWetness - mCurWetness) * smoothOcc;
            mCurSleet += (tgtSleet - mCurSleet) * smoothFast;
            mCurHail += (tgtHail - mCurHail) * smoothFast;
            mCurWaterProx += (tgtWaterProx - mCurWaterProx) * smoothOcc;
            mCurOceanEnergy += (tgtOceanEnergy - mCurOceanEnergy) * smoothOcc;
            mCurOutdoorCutoffHz += (tgtCutoffHz - mCurOutdoorCutoffHz) * smoothOcc;
            mCurWindPanR += (tgtWindPanR - mCurWindPanR) * smoothOcc;

            if (mCurMaster <= 1e-4f && mActiveThunders.empty() && mActiveGusts.empty())
            {
                outInterleavedLR[fi * 2u + 0u] = 0.0f;
                outInterleavedLR[fi * 2u + 1u] = 0.0f;
                continue;
            }

            mLfoPhaseA += dtSample * (0.21f + 0.35f * mCurGust);
            mLfoPhaseB += dtSample * (0.53f + 0.65f * mCurGust);
            if (mLfoPhaseA > kTwoPi) mLfoPhaseA -= kTwoPi;
            if (mLfoPhaseB > kTwoPi) mLfoPhaseB -= kTwoPi;
            const float gustLfo = 0.5f + 0.32f * std::sin(mLfoPhaseA) + 0.18f * std::sin(mLfoPhaseB);

            float outOutdoorL = 0.0f;
            float outOutdoorR = 0.0f;
            float outRoofL = 0.0f;
            float outRoofR = 0.0f;

            // --- 1. Rain bed + stochastic droplet impacts ---
            if (mCurRain > 0.005f)
            {
                if (hasUserRainL || hasUserRainH)
                {
                    float rLL = 0.0f, rLR = 0.0f, rHL = 0.0f, rHR = 0.0f;
                    if (hasUserRainL) sampleLoopClip(LayerId::RainLight, rLL, rLR);
                    if (hasUserRainH) sampleLoopClip(LayerId::RainHeavy, rHL, rHR);
                    const float heavyMix = clamp01((mCurRain - 0.35f) * 1.6f);
                    const float rainGain = 0.65f * std::sqrt(mCurRain);
                    if (hasUserRainL && hasUserRainH)
                    {
                        outOutdoorL += (rLL * (1.0f - heavyMix) + rHL * heavyMix) * rainGain;
                        outOutdoorR += (rLR * (1.0f - heavyMix) + rHR * heavyMix) * rainGain;
                    }
                    else if (hasUserRainH)
                    {
                        outOutdoorL += rHL * rainGain;
                        outOutdoorR += rHR * rainGain;
                    }
                    else
                    {
                        outOutdoorL += rLL * rainGain;
                        outOutdoorR += rLR * rainGain;
                    }
                }
                else
                {
                    const float wL = nextWhite();
                    const float wR = nextWhite();
                    const float pL = mPinkRainL.process(wL);
                    const float pR = mPinkRainR.process(wR);
                    const float rainFc = 2200.0f + mCurRain * 4200.0f;
                    float lpL, bpL, hpL, lpR, bpR, hpR;
                    mRainToneL.process(pL * 0.72f + wL * 0.08f, rainFc, 0.55f, sr, lpL, bpL, hpL);
                    mRainToneR.process(pR * 0.72f + wR * 0.08f, rainFc, 0.55f, sr, lpR, bpR, hpR);
                    // Blend airy drizzle (more BP) -> heavy downpour (warmer LP + broad splash)
                    const float bedGain = 0.52f * std::pow(mCurRain, 0.75f);
                    outOutdoorL += (bpL * 0.55f + lpL * (0.25f + 0.55f * mCurRain)) * bedGain;
                    outOutdoorR += (bpR * 0.55f + lpR * (0.25f + 0.55f * mCurRain)) * bedGain;

                    // Stochastic Poisson outdoor droplet sparks (~18..140 drops/sec)
                    const float dropProb = (18.0f + 125.0f * mCurRain) * dtSample;
                    if ((nextWhite() * 0.5f + 0.5f) < dropProb)
                    {
                        spawnDrop(false, mCurRain, roofDistM);
                    }
                }

                // --- 2. Indoor roof-patter layer (activated smoothly when under roof) ---
                if (mCurUnderRoof > 0.02f)
                {
                    if (hasUserRoof || hasUserRoofL || hasUserSleet)
                    {
                        float rfL = 0.0f, rfR = 0.0f;
                        const float heavyRoofMix = clamp01((mCurRain - 0.18f) / 0.48f);
                        if (hasUserRoofL && hasUserRoof)
                        {
                            float rlL = 0.0f, rlR = 0.0f, rhL = 0.0f, rhR = 0.0f;
                            sampleLoopClip(LayerId::RainRoofLight, rlL, rlR);
                            sampleLoopClip(LayerId::RainRoof, rhL, rhR);
                            rfL = rlL * (1.0f - heavyRoofMix) + rhL * heavyRoofMix;
                            rfR = rlR * (1.0f - heavyRoofMix) + rhR * heavyRoofMix;
                        }
                        else if (hasUserRoof)
                        {
                            sampleLoopClip(LayerId::RainRoof, rfL, rfR);
                        }
                        else if (hasUserRoofL)
                        {
                            sampleLoopClip(LayerId::RainRoofLight, rfL, rfR);
                        }
                        if (hasUserSleet && mCurSleet > 0.02f)
                        {
                            float slL = 0.0f, slR = 0.0f;
                            sampleLoopClip(LayerId::SleetRoof, slL, slR);
                            const float slW = clamp01(mCurSleet * 0.85f);
                            rfL = rfL * (1.0f - slW) + slL * slW;
                            rfR = rfR * (1.0f - slW) + slR * slW;
                        }
                        const float rfGain = 0.55f * std::sqrt(mCurRain) * mCurUnderRoof;
                        outRoofL += rfL * rfGain;
                        outRoofR += rfR * rfGain;
                    }
                    else
                    {
                        const float rwL = mPinkRoofL.process(nextWhite());
                        const float rwR = mPinkRoofR.process(nextWhite());
                        float lpL, bpL, hpL, lpR, bpR, hpR;
                        mRoofToneL.process(rwL, 620.0f + mCurRain * 280.0f, 0.95f, sr, lpL, bpL, hpL);
                        mRoofToneR.process(rwR, 620.0f + mCurRain * 280.0f, 0.95f, sr, lpR, bpR, hpR);
                        const float prox = std::clamp(5.0f / std::max(roofDistM, 1.5f), 0.35f, 1.1f);
                        const float bed = (0.34f * std::sqrt(mCurRain)) * mCurUnderRoof * prox;
                        outRoofL += (bpL * 0.65f + lpL * 0.35f) * bed;
                        outRoofR += (bpR * 0.65f + lpR * 0.35f) * bed;

                        const float roofDropProb = (12.0f + 78.0f * mCurRain) * dtSample;
                        if ((nextWhite() * 0.5f + 0.5f) < roofDropProb)
                        {
                            spawnDrop(true, mCurRain, roofDistM);
                        }
                    }
                }
            }

            // --- 2b. Post-rain eaves/roof dripping during the drying phase ---
            if (hasUserDrip && mCurWetness > 0.10f && mCurRain < 0.28f)
            {
                float drL = 0.0f, drR = 0.0f;
                sampleLoopClip(LayerId::RainDrip, drL, drR);
                const float dryFadeIn = clamp01((0.28f - mCurRain) / 0.22f);
                const float wetFade = clamp01((mCurWetness - 0.10f) / 0.55f);
                const float roofBoost = 0.45f + 0.55f * mCurUnderRoof;
                const float drGain = 0.46f * wetFade * dryFadeIn * roofBoost;
                outRoofL += drL * drGain;
                outRoofR += drR * drGain;
            }

            // --- 2c. Hard icy hail clatter outdoors & hammering on roofs ---
            if (mCurHail > 0.005f)
            {
                if (hasUserHailOut)
                {
                    float hOL = 0.0f, hOR = 0.0f;
                    sampleLoopClip(LayerId::HailOutdoor, hOL, hOR);
                    const float hGain = 0.72f * std::sqrt(mCurHail);
                    outOutdoorL += hOL * hGain;
                    outOutdoorR += hOR * hGain;
                }
                else
                {
                    // Procedural icy hailstone transient sparks when no WAV is installed
                    const float hailProb = (38.0f + 195.0f * mCurHail) * dtSample;
                    if ((nextWhite() * 0.5f + 0.5f) < hailProb)
                    {
                        spawnDrop(false, mCurHail * 1.15f, roofDistM);
                    }
                }
                if (mCurUnderRoof > 0.02f)
                {
                    if (hasUserHailRoof)
                    {
                        float hRL = 0.0f, hRR = 0.0f;
                        sampleLoopClip(LayerId::HailRoof, hRL, hRR);
                        const float hrGain = 0.70f * std::sqrt(mCurHail) * mCurUnderRoof;
                        outRoofL += hRL * hrGain;
                        outRoofR += hRR * hrGain;
                    }
                    else
                    {
                        const float hRoofProb = (26.0f + 130.0f * mCurHail) * dtSample;
                        if ((nextWhite() * 0.5f + 0.5f) < hRoofProb)
                        {
                            spawnDrop(true, mCurHail * 1.25f, roofDistM);
                        }
                    }
                }
            }

            // Advance active outdoor + roof droplet impulse voices
            for (auto& dv : mDrops)
            {
                if (dv.env > 0.002f)
                {
                    const float sig = std::sin(dv.phase) * dv.env * dv.amp;
                    dv.phase += dv.phaseInc;
                    dv.env *= dv.decay;
                    if (dv.isRoof)
                    {
                        outRoofL += sig * (1.0f - dv.panR);
                        outRoofR += sig * dv.panR;
                    }
                    else
                    {
                        outOutdoorL += sig * (1.0f - dv.panR);
                        outOutdoorR += sig * dv.panR;
                    }
                }
            }

            // --- 3. Dynamic wind & blizzard howl (strictly silent below ~3.2 m/s, never forced by calm snow) ---
            const float curWindMs = mCurWind * 16.0f;
            const float windT = clamp01((curWindMs - 3.2f) / (15.0f - 3.2f));
            const float effWindEnergy = windT * windT * (3.0f - 2.0f * windT);
            if (effWindEnergy > 0.01f)
            {
                float wL = 0.0f, wR = 0.0f;
                if (hasUserSnowW && hasUserWind && mCurSnow > 0.15f)
                {
                    const float snowMix = clamp01((mCurSnow - 0.15f) / 0.40f);
                    float wAL = 0.0f, wAR = 0.0f, wBL = 0.0f, wBR = 0.0f;
                    sampleLoopClip(LayerId::Wind, wAL, wAR);
                    sampleLoopClip(LayerId::SnowWind, wBL, wBR);
                    const float g = (0.45f * (1.0f - snowMix) + 0.48f * snowMix) * effWindEnergy * (0.75f + 0.35f * gustLfo);
                    wL = (wAL * (1.0f - snowMix) + wBL * snowMix) * g;
                    wR = (wAR * (1.0f - snowMix) + wBR * snowMix) * g;
                }
                else if (hasUserSnowW && mCurSnow > 0.35f)
                {
                    sampleLoopClip(LayerId::SnowWind, wL, wR);
                    const float g = 0.48f * effWindEnergy * (0.75f + 0.35f * gustLfo);
                    wL *= g;
                    wR *= g;
                }
                else if (hasUserWind)
                {
                    sampleLoopClip(LayerId::Wind, wL, wR);
                    const float g = 0.45f * effWindEnergy * (0.75f + 0.35f * gustLfo);
                    wL *= g;
                    wR *= g;
                }
                else
                {
                    const float pWL = mPinkWindL.process(nextWhite());
                    const float pWR = mPinkWindR.process(nextWhite());
                    const float icyWind01 = clamp01((-5.0f - sanitizeF(ctrl.temperatureC, -25.0f, 45.0f, 16.0f)) / 14.0f);
                    const float lowFc  = 110.0f + effWindEnergy * 240.0f + gustLfo * 140.0f * mCurGust;
                    const float highFc = 520.0f + effWindEnergy * 780.0f + icyWind01 * 280.0f + gustLfo * 480.0f * (0.35f + std::max(mCurSnow, icyWind01 * 0.6f) * 0.65f);
                    float lp1L, bp1L, hp1L, lp1R, bp1R, hp1R;
                    float lp2L, bp2L, hp2L, lp2R, bp2R, hp2R;
                    mWindBpLowL.process(pWL, lowFc, 2.2f + mCurGust * 1.4f, sr, lp1L, bp1L, hp1L);
                    mWindBpLowR.process(pWR, lowFc * 1.04f, 2.2f + mCurGust * 1.4f, sr, lp1R, bp1R, hp1R);
                    mWindBpHighL.process(pWL, highFc, 3.1f + mCurSnow * 1.8f + icyWind01 * 0.75f, sr, lp2L, bp2L, hp2L);
                    mWindBpHighR.process(pWR, highFc * 0.96f, 3.1f + mCurSnow * 1.8f + icyWind01 * 0.75f, sr, lp2R, bp2R, hp2R);

                    const float howlW = 0.14f + 0.28f * mCurSnow + 0.22f * mCurGust + 0.11f * icyWind01;
                    const float windGain = 0.38f * effWindEnergy * (0.65f + 0.55f * gustLfo);
                    wL = (bp1L * 0.72f + bp2L * howlW) * windGain;
                    wR = (bp1R * 0.72f + bp2R * howlW) * windGain;
                }
                const float panL = std::sqrt(std::max(0.0f, 1.0f - mCurWindPanR)) * 1.4142f;
                const float panR = std::sqrt(std::max(0.0f, mCurWindPanR)) * 1.4142f;
                outOutdoorL += wL * panL;
                outOutdoorR += wR * panR;

                // --- 3b. Cozy indoor structural wind draft/howl when enclosed during high wind ---
                if (hasUserWindIn && mCurEnclosure > 0.15f && effWindEnergy > 0.22f)
                {
                    float wiL = 0.0f, wiR = 0.0f;
                    sampleLoopClip(LayerId::WindIndoor, wiL, wiR);
                    const float encW = clamp01((mCurEnclosure - 0.15f) / 0.65f);
                    const float wiGain = 0.48f * effWindEnergy * encW * (0.72f + 0.42f * gustLfo);
                    outRoofL += wiL * wiGain;
                    outRoofR += wiR * wiGain;
                }
            }

            // --- 3c. One-shot stereo wind gusts (user clips or V17 procedural fallback) ---
            for (std::size_t gi = 0u; gi < mActiveGusts.size(); )
            {
                auto& gv = mActiveGusts[gi];
                if (gv.useProcedural)
                {
                    gv.ageSec += dtSample;
                    if (gv.ageSec < gv.durationSec)
                    {
                        const float u = clamp01(gv.ageSec / std::max(gv.durationSec, 0.2f));
                        const float bell = std::sin(u * 3.14159265f);
                        const float env = bell * std::sqrt(std::max(0.0f, bell));
                        const float freq = gv.baseFreqHz + (gv.peakFreqHz - gv.baseFreqHz) * env;
                        float lpL, bpL, hpL, lpR, bpR, hpR;
                        gv.bpL.process(nextWhite() * 0.35f, freq, 2.2f, sr, lpL, bpL, hpL);
                        gv.bpR.process(nextWhite() * 0.35f, freq * 1.04f, 2.2f, sr, lpR, bpR, hpR);
                        const float pL = std::sqrt(std::max(0.0f, 1.0f - gv.panR)) * 1.4142f;
                        const float pR = std::sqrt(std::max(0.0f, gv.panR)) * 1.4142f;
                        const float gScale = env * gv.gain * 0.28f;
                        outOutdoorL += (bpL * 0.75f + lpL * 0.25f) * pL * gScale;
                        outOutdoorR += (bpR * 0.75f + lpR * 0.25f) * pR * gScale;
                        ++gi;
                    }
                    else
                    {
                        mActiveGusts.erase(mActiveGusts.begin() + static_cast<std::ptrdiff_t>(gi));
                    }
                }
                else
                {
                    const LoadedClip* gClip = gv.useVariant
                        ? ((gv.variantIdx < mUserWindGustVariants.size()) ? &mUserWindGustVariants[gv.variantIdx] : nullptr)
                        : &mUserClips[static_cast<std::size_t>(LayerId::WindGust)];
                    if (gClip && gv.cursorFrame < (gClip->stereoPcm.size() / 2u))
                    {
                        const float pL = std::sqrt(std::max(0.0f, 1.0f - gv.panR)) * 1.4142f;
                        const float pR = std::sqrt(std::max(0.0f, gv.panR)) * 1.4142f;
                        outOutdoorL += gClip->stereoPcm[gv.cursorFrame * 2u + 0u] * pL * gv.gain;
                        outOutdoorR += gClip->stereoPcm[gv.cursorFrame * 2u + 1u] * pR * gv.gain;
                        ++gv.cursorFrame;
                        ++gi;
                    }
                    else
                    {
                        mActiveGusts.erase(mActiveGusts.begin() + static_cast<std::ptrdiff_t>(gi));
                    }
                }
            }

            // --- 3d. Dynamic ocean / shoreline surf driven by live wave/swell energy & water proximity ---
            if (mCurWaterProx > 0.01f && mCurUnderwater < 0.95f)
            {
                float oL = 0.0f, oR = 0.0f;
                const float stormMix = clamp01((mCurOceanEnergy - 0.25f) / 0.65f);
                if (hasUserOceanC || hasUserOceanS)
                {
                    if (hasUserOceanC && hasUserOceanS)
                    {
                        float cL = 0.0f, cR = 0.0f, stL = 0.0f, stR = 0.0f;
                        sampleLoopClip(LayerId::OceanCalm, cL, cR);
                        sampleLoopClip(LayerId::OceanStorm, stL, stR);
                        oL = cL * (1.0f - stormMix) + stL * stormMix;
                        oR = cR * (1.0f - stormMix) + stR * stormMix;
                    }
                    else if (hasUserOceanS)
                    {
                        sampleLoopClip(LayerId::OceanStorm, oL, oR);
                        oL *= (0.35f + 0.65f * stormMix);
                        oR *= (0.35f + 0.65f * stormMix);
                    }
                    else
                    {
                        sampleLoopClip(LayerId::OceanCalm, oL, oR);
                    }
                }
                else
                {
                    // V17: Procedural stereo shoreline surf & breaking-foam wash when no external WAV/OGG is present.
                    mOceanWavePhaseA += dtSample * (0.68f + 0.42f * stormMix);
                    mOceanWavePhaseB += dtSample * (0.43f + 0.28f * stormMix);
                    if (mOceanWavePhaseA > 6.2831853f) mOceanWavePhaseA -= 6.2831853f;
                    if (mOceanWavePhaseB > 6.2831853f) mOceanWavePhaseB -= 6.2831853f;
                    const float surfRollL = 0.55f + 0.45f * std::sin(mOceanWavePhaseA) * (0.65f + 0.35f * std::sin(mOceanWavePhaseB));
                    const float surfRollR = 0.55f + 0.45f * std::sin(mOceanWavePhaseA + 0.55f) * (0.65f + 0.35f * std::sin(mOceanWavePhaseB - 0.40f));
                    const float pL = mPinkOceanL.process(nextWhite());
                    const float pR = mPinkOceanR.process(nextWhite());
                    float swLpL, swBpL, swHpL, swLpR, swBpR, swHpR;
                    const float swellHz = 220.0f + 260.0f * stormMix;
                    mOceanLpL.process(pL, swellHz, 0.72f, sr, swLpL, swBpL, swHpL);
                    mOceanLpR.process(pR, swellHz, 0.72f, sr, swLpR, swBpR, swHpR);
                    float fmLpL, fmBpL, fmHpL, fmLpR, fmBpR, fmHpR;
                    const float foamHz = 980.0f + 1250.0f * stormMix;
                    mOceanFoamBpL.process(pL, foamHz, 0.85f, sr, fmLpL, fmBpL, fmHpL);
                    mOceanFoamBpR.process(pR, foamHz, 0.85f, sr, fmLpR, fmBpR, fmHpR);
                    const float foamAmt = 0.14f + 0.34f * stormMix;
                    oL = (swLpL * 0.65f + fmBpL * foamAmt) * (0.45f + 0.55f * surfRollL);
                    oR = (swLpR * 0.65f + fmBpR * foamAmt) * (0.45f + 0.55f * surfRollR);
                }
                const float oGain = (0.32f + 0.30f * mCurOceanEnergy) * mCurWaterProx;
                outOutdoorL += oL * oGain;
                outOutdoorR += oR * oGain;
            }

            // --- 4. Distance-delayed 4-layer physical stereo thunder (whip-crack + sub-bass N-wave + tearing mid-body + rolling 8-tap sub rumble) ---
            float thunderL = 0.0f;
            float thunderR = 0.0f;
            float thunderSubL = 0.0f;
            float thunderSubR = 0.0f;
            for (std::size_t ti = 0u; ti < mActiveThunders.size(); )
            {
                auto& tv = mActiveThunders[ti];
                tv.ageSec += dtSample;
                if (tv.ageSec >= tv.durationSec)
                {
                    mActiveThunders.erase(mActiveThunders.begin() + static_cast<std::ptrdiff_t>(ti));
                    continue;
                }
                float sL = 0.0f, sR = 0.0f;
                float subOnlyL = 0.0f, subOnlyR = 0.0f;
                if (tv.useUserClip)
                {
                    const LoadedClip* clipPtr = nullptr;
                    if (tv.clipVariantIdx > 0u)
                    {
                        const auto& variants = tv.isClose ? mUserThunderCloseVariants : mUserThunderDistantVariants;
                        const std::size_t vi = tv.clipVariantIdx - 1u;
                        if (vi < variants.size())
                        {
                            clipPtr = &variants[vi];
                        }
                    }
                    else
                    {
                        clipPtr = &mUserClips[static_cast<std::size_t>(
                            tv.isClose ? LayerId::ThunderClose : LayerId::ThunderDistant)];
                    }
                    if (clipPtr && tv.clipCursor < (clipPtr->stereoPcm.size() / 2u))
                    {
                        sL = clipPtr->stereoPcm[tv.clipCursor * 2u + 0u] * 1.15f;
                        sR = clipPtr->stereoPcm[tv.clipCursor * 2u + 1u] * 1.15f;
                        ++tv.clipCursor;
                    }
                    else
                    {
                        tv.ageSec = tv.durationSec;
                    }
                    const float pL = std::sqrt(std::max(0.0f, 1.0f - tv.panR)) * 1.4142f;
                    const float pR = std::sqrt(std::max(0.0f, tv.panR)) * 1.4142f;
                    const float fullL = sL * pL;
                    const float fullR = sR * pR;
                    // Phase-coherent ~160 Hz sub-bass crossover so real thunder WAVs rumble strongly
                    // through roofs/walls indoors (exact sum outdoors -> zero coloration!).
                    const float subAlpha = 1.0f - std::exp(-kTwoPi * 160.0f * dtSample);
                    tv.lpStateL += (fullL - tv.lpStateL) * subAlpha;
                    tv.lpStateR += (fullR - tv.lpStateR) * subAlpha;
                    thunderSubL += tv.lpStateL;
                    thunderSubR += tv.lpStateR;
                    thunderL += (fullL - tv.lpStateL);
                    thunderR += (fullR - tv.lpStateR);
                }
                else
                {
                    const float a = tv.ageSec;
                    const float proximity = clamp01(1.0f - (tv.distanceM - 170.0f) / 1450.0f);
                    const float distGain = std::clamp(0.42f + 1.05f * std::pow(proximity, 0.72f), 0.35f, 1.50f);

                    // Evaluate 8 randomized 3D channel arrival taps (separate L/R weighted by per-tap sky-roll pan)
                    float lowEnvL = 0.0f, lowEnvR = 0.0f;
                    float midEnvL = 0.0f, midEnvR = 0.0f;
                    for (std::size_t k = 0u; k < tv.taps.size(); ++k)
                    {
                        const auto& tap = tv.taps[k];
                        const float dtTap = a - tap.delaySec;
                        if (dtTap <= 0.0f)
                        {
                            continue;
                        }
                        const float envTap = tap.gain * std::exp(-dtTap * tap.decayRate) * std::min(dtTap / tap.attackSec, 1.0f);
                        const float tapPanR = std::clamp(tv.panR + tap.panOffset, 0.08f, 0.92f);
                        const float wR = std::sqrt(tapPanR) * 1.4142f;
                        const float wL = std::sqrt(1.0f - tapPanR) * 1.4142f;
                        lowEnvL += envTap * wL;
                        lowEnvR += envTap * wR;
                        midEnvL += envTap * tap.brightness * wL;
                        midEnvR += envTap * tap.brightness * wR;
                    }
                    // Smooth fade-out at end of tail so voice never clicks
                    const float tailFade = clamp01((tv.durationSec - a) * 1.8f);
                    lowEnvL *= tailFade;
                    lowEnvR *= tailFade;
                    midEnvL *= tailFade;
                    midEnvR *= tailFade;

                    const float nL = nextWhite();
                    const float nR = nextWhite();

                    // Layer D: Deep sub-bass rolling rumble (bandwidth-compensated 2-pole LP at 48..145 Hz)
                    const float subFc = std::clamp(145.0f - tv.distanceM * 0.055f, 48.0f, 145.0f);
                    const float lpAlpha = 1.0f - std::exp(-kTwoPi * subFc * dtSample);
                    tv.lpStateL += (nL - tv.lpStateL) * lpAlpha;
                    tv.lpStateR += (nR - tv.lpStateR) * lpAlpha;
                    tv.lp2StateL += (tv.lpStateL - tv.lp2StateL) * lpAlpha;
                    tv.lp2StateR += (tv.lpStateR - tv.lp2StateR) * lpAlpha;
                    const float bwComp = std::sqrt(120.0f / std::max(subFc, 40.0f));
                    const float rumbleL = std::tanh(tv.lp2StateL * 14.5f * bwComp * lowEnvL) * 0.72f;
                    const float rumbleR = std::tanh(tv.lp2StateR * 14.5f * bwComp * lowEnvR) * 0.72f;

                    // Layer C: Mid-body jagged tearing roar (SVF bandpass 240..720 Hz with subtle grit)
                    const float midFc = std::clamp(280.0f + proximity * 420.0f, 220.0f, 760.0f);
                    const float gMid = std::tan(kPi * midFc / sr);
                    const float kMid = 1.15f;
                    const float a1M = 1.0f / (1.0f + gMid * (gMid + kMid));
                    const float a2M = gMid * a1M;
                    const float a3M = gMid * a2M;
                    const float v3ML = nL - tv.midBpL_ic2;
                    const float bpML = a1M * tv.midBpL_ic1 + a2M * v3ML;
                    const float lpML = tv.midBpL_ic2 + a2M * tv.midBpL_ic1 + a3M * v3ML;
                    tv.midBpL_ic1 = 2.0f * bpML - tv.midBpL_ic1;
                    tv.midBpL_ic2 = 2.0f * lpML - tv.midBpL_ic2;
                    const float v3MR = nR - tv.midBpR_ic2;
                    const float bpMR = a1M * tv.midBpR_ic1 + a2M * v3MR;
                    const float lpMR = tv.midBpR_ic2 + a2M * tv.midBpR_ic1 + a3M * v3MR;
                    tv.midBpR_ic1 = 2.0f * bpMR - tv.midBpR_ic1;
                    tv.midBpR_ic2 = 2.0f * lpMR - tv.midBpR_ic2;
                    const float tearL = std::tanh(bpML * 4.2f * midEnvL) * 0.54f;
                    const float tearR = std::tanh(bpMR * 4.2f * midEnvR) * 0.54f;

                    // Layer A: Supersonic whip-crack multi-burst (900..2800 Hz tearing snap for close/mid strikes)
                    float crackL = 0.0f, crackR = 0.0f;
                    if (a < 0.30f && proximity > 0.15f)
                    {
                        float crackEnv = 0.0f;
                        for (int cb = 0; cb < 4; ++cb)
                        {
                            const float dc = a - tv.crackBurstTimes[cb];
                            if (dc > 0.0f)
                            {
                                crackEnv += tv.crackBurstAmps[cb] * std::exp(-dc * 55.0f) * std::min(dc / 0.0025f, 1.0f);
                            }
                        }
                        const float crackFc = 1150.0f + proximity * 1450.0f;
                        const float gC = std::tan(kPi * crackFc / sr);
                        const float kC = 0.85f;
                        const float a1C = 1.0f / (1.0f + gC * (gC + kC));
                        const float a2C = gC * a1C;
                        const float a3C = gC * a2C;
                        const float v3CL = nL - tv.crackBpL_ic2;
                        const float bpCL = a1C * tv.crackBpL_ic1 + a2C * v3CL;
                        const float lpCL = tv.crackBpL_ic2 + a2C * tv.crackBpL_ic1 + a3C * v3CL;
                        tv.crackBpL_ic1 = 2.0f * bpCL - tv.crackBpL_ic1;
                        tv.crackBpL_ic2 = 2.0f * lpCL - tv.crackBpL_ic2;
                        const float v3CR = nR - tv.crackBpR_ic2;
                        const float bpCR = a1C * tv.crackBpR_ic1 + a2C * v3CR;
                        const float lpCR = tv.crackBpR_ic2 + a2C * tv.crackBpR_ic1 + a3C * v3CR;
                        tv.crackBpR_ic1 = 2.0f * bpCR - tv.crackBpR_ic1;
                        tv.crackBpR_ic2 = 2.0f * lpCR - tv.crackBpR_ic2;

                        const float pL0 = std::sqrt(std::max(0.0f, 1.0f - tv.panR)) * 1.4142f;
                        const float pR0 = std::sqrt(std::max(0.0f, tv.panR)) * 1.4142f;
                        const float crackGain = crackEnv * proximity * proximity * 1.15f;
                        crackL = std::tanh(bpCL * 3.4f * crackGain) * 0.68f * pL0;
                        crackR = std::tanh(bpCR * 3.4f * crackGain) * 0.68f * pR0;
                    }

                    // Layer B: Acoustic N-wave pitch-diving sub-bass shockwave punch (first 0.35s)
                    float shockL = 0.0f, shockR = 0.0f;
                    if (a < 0.40f && proximity > 0.12f)
                    {
                        const float sweepT = clamp01(a / 0.24f);
                        const float curHz = tv.subStartHz + (tv.subEndHz - tv.subStartHz) * std::sqrt(sweepT);
                        tv.subPhase += kTwoPi * curHz * dtSample;
                        if (tv.subPhase > kTwoPi) tv.subPhase -= kTwoPi;
                        const float shockEnv = std::exp(-a * 8.5f) * std::min(a / 0.008f, 1.0f) * proximity;
                        const float shockWave = std::tanh(std::sin(tv.subPhase) * 2.1f) * shockEnv * 0.58f;
                        const float pL0 = std::sqrt(std::max(0.0f, 1.0f - tv.panR)) * 1.4142f;
                        const float pR0 = std::sqrt(std::max(0.0f, tv.panR)) * 1.4142f;
                        shockL = shockWave * pL0;
                        shockR = shockWave * pR0;
                    }

                    sL = (tearL + crackL) * distGain;
                    sR = (tearR + crackR) * distGain;
                    subOnlyL = (rumbleL + shockL) * distGain;
                    subOnlyR = (rumbleR + shockR) * distGain;
                    thunderL += sL;
                    thunderR += sR;
                    thunderSubL += subOnlyL;
                    thunderSubR += subOnlyR;
                }
                ++ti;
            }

            // Smooth sidechain envelope: subtly ducks rain/wind (~2.5 dB) during strong thunderclap peaks for real punch!
            const float thunderPeak = std::max(
                std::fabs(thunderL + thunderSubL),
                std::fabs(thunderR + thunderSubR));
            const float duckAlpha = (thunderPeak > mThunderDuckEnv)
                ? (1.0f - std::exp(-dtSample / 0.006f))
                : (1.0f - std::exp(-dtSample / 0.45f));
            mThunderDuckEnv += (thunderPeak - mThunderDuckEnv) * duckAlpha;
            const float rainWindDuck = 1.0f / (1.0f + mThunderDuckEnv * 0.52f);

            // --- 4b. Synthesized powdery snow / wet slush footstep crunch voices ---
            float snowStepL = 0.0f;
            float snowStepR = 0.0f;
            const float stepOutdoorMask = clamp01(1.0f - mCurUnderRoof * 1.45f) * (1.0f - mCurUnderwater);
            if (stepOutdoorMask > 1e-3f)
            {
                for (auto& sv : mSnowSteps)
                {
                    if (!sv.active) continue;
                    sv.ageSec += dtSample;
                    if (sv.ageSec >= sv.durationSec)
                    {
                        sv.active = false;
                        continue;
                    }
                    const float pL = std::sqrt(std::max(0.0f, 1.0f - sv.panR)) * 1.4142f;
                    const float pR = std::sqrt(std::max(0.0f, sv.panR)) * 1.4142f;
                    if (sv.useUserClip)
                    {
                        const LoadedClip* clipPtr = nullptr;
                        if (sv.isSlush && (!mUserSnowStepSlushVariants.empty() || hasUserLayer(LayerId::SnowStepSlush)))
                        {
                            clipPtr = (sv.clipVariantIdx > 0u && (sv.clipVariantIdx - 1u) < mUserSnowStepSlushVariants.size())
                                ? &mUserSnowStepSlushVariants[sv.clipVariantIdx - 1u]
                                : &mUserClips[static_cast<std::size_t>(LayerId::SnowStepSlush)];
                        }
                        else
                        {
                            clipPtr = (sv.clipVariantIdx > 0u && (sv.clipVariantIdx - 1u) < mUserSnowStepVariants.size())
                                ? &mUserSnowStepVariants[sv.clipVariantIdx - 1u]
                                : &mUserClips[static_cast<std::size_t>(LayerId::SnowStep)];
                        }
                        if (clipPtr && sv.clipCursor < (clipPtr->stereoPcm.size() / 2u))
                        {
                            const float gain = sv.intensity * 0.65f * stepOutdoorMask;
                            snowStepL += clipPtr->stereoPcm[sv.clipCursor * 2u + 0u] * pL * gain;
                            snowStepR += clipPtr->stereoPcm[sv.clipCursor * 2u + 1u] * pR * gain;
                            ++sv.clipCursor;
                        }
                        else
                        {
                            sv.active = false;
                        }
                    }
                    else
                    {
                        const float a = sv.ageSec;
                        const float tailFade = clamp01((sv.durationSec - a) * 28.0f);
                        // Two-stage heel-to-toe snowpack compression envelope
                        const float heelEnv = std::min(a / 0.011f, 1.0f) * std::exp(-a * 24.0f);
                        const float dtToe = a - sv.toeDelaySec;
                        const float toeEnv = (dtToe > 0.0f)
                            ? (std::min(dtToe / 0.016f, 1.0f) * std::exp(-dtToe * 18.5f))
                            : 0.0f;
                        const float bodyEnv = (heelEnv * 0.92f + toeEnv * 0.78f) * tailFade;

                        // Stochastic micro-grain ice-crystal fracture spikes (crisp powdery snow squeak/crunch)
                        const float uGrain = nextWhite() * 0.5f + 0.5f;
                        if (uGrain < (sv.grainRateHz * dtSample * (0.45f + 0.85f * bodyEnv)))
                        {
                            sv.grainEnv = std::min(1.35f, sv.grainEnv + 0.55f + 0.45f * uGrain);
                        }
                        sv.grainEnv *= std::exp(-dtSample / (sv.isSlush ? 0.0065f : 0.0032f));

                        const float wn = nextWhite();
                        // Bandpass-shaped granular crystal crackle (higher & sharper for dry frost, wetter mid-squish for slush)
                        const float fcShift = sv.crunchFreqHz * (0.85f + 0.30f * heelEnv);
                        float cLp, cBp, cHp;
                        sv.crunchBp.process(wn, fcShift, sv.isSlush ? 1.4f : 2.1f, sr, cLp, cBp, cHp);
                        // Soft muffled low-end snowpack compression thump
                        float tLp, tBp, tHp;
                        sv.thumpBp.process(wn, sv.thumpFreqHz, 1.15f, sr, tLp, tBp, tHp);

                        const float crystalPart = cBp * (0.35f + 1.25f * sv.grainEnv) * bodyEnv;
                        const float thumpPart = tBp * bodyEnv * (sv.isSlush ? 1.25f : 0.95f);
                        const float sample = std::tanh((crystalPart * 1.45f + thumpPart * 0.75f) * sv.intensity * 1.15f)
                            * 0.38f * stepOutdoorMask;
                        snowStepL += sample * pL;
                        snowStepR += sample * pR;
                    }
                }
            }

            // --- 5. Smooth indoor & underwater low-pass occlusion filter ---
            const float indoorFactorCur = std::max(mCurEnclosure, mCurUnderRoof * 0.55f);
            const float outdoorGain = (1.0f - indoorFactorCur * 0.68f) * (1.0f - mCurUnderwater * 0.92f);
            float occLpL, occBpL, occHpL, occLpR, occBpR, occHpR;
            mOutdoorOccLpL.process(outOutdoorL * rainWindDuck + thunderL * 1.10f, mCurOutdoorCutoffHz, 0.707f, sr, occLpL, occBpL, occHpL);
            mOutdoorOccLpR.process(outOutdoorR * rainWindDuck + thunderR * 1.10f, mCurOutdoorCutoffHz, 0.707f, sr, occLpR, occBpR, occHpR);

            // Deep sub-bass thunder transmits strongly through walls/roofs while crisp highs muffle smoothly via occLp
            const float subThruGain = (1.0f - indoorFactorCur * 0.32f) * (1.0f - mCurUnderwater * 0.85f);
            const float roofGain = (1.0f - mCurUnderwater);

            float uwL = 0.0f, uwR = 0.0f;
            if (mCurUnderwater > 0.01f)
            {
                if (hasUserUnderW)
                {
                    sampleLoopClip(LayerId::Underwater, uwL, uwR);
                    const float uwGain = 0.58f * mCurUnderwater;
                    uwL *= uwGain;
                    uwR *= uwGain;
                }
                else
                {
                    // V17: Procedural submerged low-frequency pressure & muffled current ambience.
                    const float driftMod = 0.78f + 0.22f * std::sin(mLfoPhaseA * 0.65f + 0.8f);
                    const float uwCutoff = 125.0f + 85.0f * driftMod;
                    float uLpL, uBpL, uHpL, uLpR, uBpR, uHpR;
                    mUnderwLpL.process(mPinkUnderwL.process(nextWhite()), uwCutoff, 0.78f, sr, uLpL, uBpL, uHpL);
                    mUnderwLpR.process(mPinkUnderwR.process(nextWhite()), uwCutoff * 1.05f, 0.78f, sr, uLpR, uBpR, uHpR);
                    const float uwGain = 0.42f * mCurUnderwater * driftMod;
                    uwL = uLpL * uwGain;
                    uwR = uLpR * uwGain;
                }
            }

            const float mixL = (occLpL * outdoorGain + outRoofL * roofGain + thunderSubL * subThruGain + snowStepL + uwL) * mCurMaster;
            const float mixR = (occLpR * outdoorGain + outRoofR * roofGain + thunderSubR * subThruGain + snowStepR + uwR) * mCurMaster;

            // Gentle soft limiter (zero digital clipping!)
            outInterleavedLR[fi * 2u + 0u] = std::tanh(mixL * 0.92f);
            outInterleavedLR[fi * 2u + 1u] = std::tanh(mixR * 0.92f);
        }
    }

#ifndef FIREDODO_WEATHER_AUDIO_STANDALONE
    WeatherAudioEngine& WeatherAudioEngine::instance() noexcept
    {
        static WeatherAudioEngine sInstance;
        return sInstance;
    }

    WeatherAudioEngine::~WeatherAudioEngine() noexcept
    {
        shutdown();
    }

    void WeatherAudioEngine::initialize(
        const std::string& userSoundDir,
        const std::string& appSoundDir) noexcept
    {
        if (mInitialized)
        {
            return;
        }
        mInitialized = true;
        mScratchStereo.resize(kChunkFrames * 2u, 0.0f);
        mSynth.setSampleRate(WeatherAudioSynth::kSampleRate);
        mSynth.loadOptionalUserLayers(userSoundDir);
        mSynth.loadOptionalUserLayers(appSoundDir);

#if defined(LL_OPENAL)
        alGetError();
        ALuint src = 0u;
        alGenSources(1, &src);
        if (alGetError() == AL_NO_ERROR && src != 0u)
        {
            ALuint bufs[4] = {};
            alGenBuffers(4, bufs);
            if (alGetError() == AL_NO_ERROR)
            {
                mAlSource = static_cast<std::uint32_t>(src);
                for (std::size_t i = 0u; i < 4u; ++i) mAlBuffers[i] = static_cast<std::uint32_t>(bufs[i]);
                alSourcei(src, AL_LOOPING, AL_FALSE);
                alSource3f(src, AL_POSITION, 0.0f, 0.0f, 0.0f);
                alSource3f(src, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
                alSourcef(src, AL_ROLLOFF_FACTOR, 0.0f);
                alSourcei(src, AL_SOURCE_RELATIVE, AL_TRUE);
                alSourcef(src, AL_GAIN, 1.0f);
                mOpenAlReady = true;
                std::size_t loadedBase = 0u;
                for (std::size_t li = 0u; li < static_cast<std::size_t>(WeatherAudioSynth::LayerId::Count); ++li)
                {
                    if (mSynth.hasUserLayer(static_cast<WeatherAudioSynth::LayerId>(li))) ++loadedBase;
                }
                LL_INFOS("WeatherAudio") << "Firedodo LGPL hybrid weather audio initialized on OpenAL Soft"
                                         << " (baseLayers=" << loadedBase << "/" << static_cast<std::size_t>(WeatherAudioSynth::LayerId::Count)
                                         << ", userDir='" << userSoundDir << "')." << LL_ENDL;
            }
            else
            {
                alDeleteSources(1, &src);
            }
        }
#endif
    }

    void WeatherAudioEngine::stopAndDrainOpenAL() noexcept
    {
#if defined(LL_OPENAL)
        if (!mOpenAlReady || mAlSource == 0u) return;
        const ALuint src = static_cast<ALuint>(mAlSource);
        ALint state = AL_STOPPED;
        alGetSourcei(src, AL_SOURCE_STATE, &state);
        if (state == AL_PLAYING || state == AL_PAUSED)
        {
            alSourceStop(src);
        }
        ALint queued = 0;
        alGetSourcei(src, AL_BUFFERS_QUEUED, &queued);
        while (queued-- > 0)
        {
            ALuint b = 0u;
            alSourceUnqueueBuffers(src, 1, &b);
        }
        alGetError();
#endif
    }

    void WeatherAudioEngine::update(const WeatherAudioControlState& ctrl) noexcept
    {
        if (!mInitialized)
        {
            return;
        }
#if defined(LL_OPENAL)
        if (!mOpenAlReady || mAlSource == 0u)
        {
            return;
        }
        const bool shouldPlay = ctrl.active && (ctrl.masterVolume > 1e-4f);
        const ALuint src = static_cast<ALuint>(mAlSource);
        if (!shouldPlay && mSynth.pendingThunderCount() == 0u)
        {
            ALint state = AL_STOPPED;
            alGetSourcei(src, AL_SOURCE_STATE, &state);
            if (state == AL_PLAYING)
            {
                stopAndDrainOpenAL();
            }
            return;
        }

        ALint processed = 0;
        ALint queued = 0;
        alGetSourcei(src, AL_BUFFERS_PROCESSED, &processed);
        alGetSourcei(src, AL_BUFFERS_QUEUED, &queued);

        // Prime all 4 ring buffers on fresh start
        if (queued == 0)
        {
            for (std::size_t i = 0u; i < mAlBuffers.size(); ++i)
            {
                mSynth.renderStereoBlock(mScratchStereo.data(), kChunkFrames, ctrl);
                alBufferData(
                    static_cast<ALuint>(mAlBuffers[i]),
                    AL_FORMAT_STEREO_FLOAT32,
                    mScratchStereo.data(),
                    static_cast<ALsizei>(mScratchStereo.size() * sizeof(float)),
                    static_cast<ALsizei>(mSynth.sampleRate()));
                const ALuint bufId = static_cast<ALuint>(mAlBuffers[i]);
                alSourceQueueBuffers(src, 1, &bufId);
            }
        }
        else
        {
            while (processed-- > 0)
            {
                ALuint bufId = 0u;
                alSourceUnqueueBuffers(src, 1, &bufId);
                if (bufId != 0u)
                {
                    mSynth.renderStereoBlock(mScratchStereo.data(), kChunkFrames, ctrl);
                    alBufferData(
                        bufId,
                        AL_FORMAT_STEREO_FLOAT32,
                        mScratchStereo.data(),
                        static_cast<ALsizei>(mScratchStereo.size() * sizeof(float)),
                        static_cast<ALsizei>(mSynth.sampleRate()));
                    alSourceQueueBuffers(src, 1, &bufId);
                }
            }
        }

        ALint state = AL_STOPPED;
        alGetSourcei(src, AL_SOURCE_STATE, &state);
        if (state != AL_PLAYING)
        {
            alSourcePlay(src);
        }
        alGetError();
#else
        (void)ctrl;
#endif
    }

    void WeatherAudioEngine::shutdown() noexcept
    {
        if (!mInitialized) return;
#if defined(LL_OPENAL)
        if (mOpenAlReady)
        {
            stopAndDrainOpenAL();
            const ALuint src = static_cast<ALuint>(mAlSource);
            if (src != 0u) alDeleteSources(1, &src);
            ALuint bufs[4] = {mAlBuffers[0], mAlBuffers[1], mAlBuffers[2], mAlBuffers[3]};
            alDeleteBuffers(4, bufs);
            mAlSource = 0u;
            mAlBuffers = {};
            mOpenAlReady = false;
        }
#endif
        mInitialized = false;
    }
#endif
} // namespace firedodo_weather
