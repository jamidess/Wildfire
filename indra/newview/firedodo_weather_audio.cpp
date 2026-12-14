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
        constexpr std::size_t kChunkFrames = 2048u; // ~46.4 ms at 44.1 kHz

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
        mLfoPhaseA = 0.0f;
        mLfoPhaseB = 1.73f;
        mPinkRainL = {};
        mPinkRainR = {};
        mPinkWindL = {};
        mPinkWindR = {};
        mPinkRoofL = {};
        mPinkRoofR = {};
        mRainToneL = {};
        mRainToneR = {};
        mWindBpLowL = {};
        mWindBpLowR = {};
        mWindBpHighL = {};
        mWindBpHighR = {};
        mRoofToneL = {};
        mRoofToneR = {};
        mOutdoorOccLpL = {};
        mOutdoorOccLpR = {};
        for (auto& d : mDrops) d = {};
        mPendingThunders.clear();
        mActiveThunders.clear();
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
            "thunder_distant"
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

    void WeatherAudioSynth::triggerThunderVoice(
        const PendingThunder& pt,
        const WeatherAudioControlState& ctrl) noexcept
    {
        if (mActiveThunders.size() >= 4u)
        {
            mActiveThunders.erase(mActiveThunders.begin());
        }
        ActiveThunderVoice v{};
        v.distanceM = sanitizeF(pt.distanceM, 150.0f, 3500.0f, 1100.0f);
        v.isClose = (v.distanceM < 850.0f);
        v.durationSec = v.isClose ? 5.8f : 7.2f;
        const float dotRight = std::clamp(
            pt.dirXY[0] * ctrl.listenerRightXY[0] + pt.dirXY[1] * ctrl.listenerRightXY[1],
            -1.0f, 1.0f);
        v.panR = 0.5f + 0.38f * dotRight;
        const LayerId clipId = v.isClose ? LayerId::ThunderClose : LayerId::ThunderDistant;
        v.useUserClip = hasUserLayer(clipId);
        v.clipCursor = 0u;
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
        const bool hasUserWind  = hasUserLayer(LayerId::Wind);
        const bool hasUserSnowW = hasUserLayer(LayerId::SnowWind);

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
            mCurOutdoorCutoffHz += (tgtCutoffHz - mCurOutdoorCutoffHz) * smoothOcc;
            mCurWindPanR += (tgtWindPanR - mCurWindPanR) * smoothOcc;

            if (mCurMaster <= 1e-4f && mActiveThunders.empty())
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
                    if (hasUserRoof)
                    {
                        float rfL = 0.0f, rfR = 0.0f;
                        sampleLoopClip(LayerId::RainRoof, rfL, rfR);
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

            // --- 3. Dynamic wind & blizzard howl ---
            const float effWindEnergy = clamp01(mCurWind * 0.85f + mCurSnow * 0.30f);
            if (effWindEnergy > 0.03f)
            {
                float wL = 0.0f, wR = 0.0f;
                if (hasUserSnowW && mCurSnow > 0.35f)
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
                    const float lowFc  = 110.0f + effWindEnergy * 240.0f + gustLfo * 140.0f * mCurGust;
                    const float highFc = 520.0f + effWindEnergy * 780.0f + gustLfo * 480.0f * (0.35f + mCurSnow * 0.65f);
                    float lp1L, bp1L, hp1L, lp1R, bp1R, hp1R;
                    float lp2L, bp2L, hp2L, lp2R, bp2R, hp2R;
                    mWindBpLowL.process(pWL, lowFc, 2.2f + mCurGust * 1.4f, sr, lp1L, bp1L, hp1L);
                    mWindBpLowR.process(pWR, lowFc * 1.04f, 2.2f + mCurGust * 1.4f, sr, lp1R, bp1R, hp1R);
                    mWindBpHighL.process(pWL, highFc, 3.1f + mCurSnow * 1.8f, sr, lp2L, bp2L, hp2L);
                    mWindBpHighR.process(pWR, highFc * 0.96f, 3.1f + mCurSnow * 1.8f, sr, lp2R, bp2R, hp2R);

                    const float howlW = 0.14f + 0.28f * mCurSnow + 0.22f * mCurGust;
                    const float windGain = 0.38f * effWindEnergy * (0.65f + 0.55f * gustLfo);
                    wL = (bp1L * 0.72f + bp2L * howlW) * windGain;
                    wR = (bp1R * 0.72f + bp2R * howlW) * windGain;
                }
                const float panL = std::sqrt(std::max(0.0f, 1.0f - mCurWindPanR)) * 1.4142f;
                const float panR = std::sqrt(std::max(0.0f, mCurWindPanR)) * 1.4142f;
                outOutdoorL += wL * panL;
                outOutdoorR += wR * panR;
            }

            // --- 4. Distance-delayed multi-stage stereo thunder ---
            float thunderL = 0.0f;
            float thunderR = 0.0f;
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
                if (tv.useUserClip)
                {
                    const auto& clip = mUserClips[static_cast<std::size_t>(
                        tv.isClose ? LayerId::ThunderClose : LayerId::ThunderDistant)];
                    const std::size_t totalFrames = clip.stereoPcm.size() / 2u;
                    if (tv.clipCursor < totalFrames)
                    {
                        sL = clip.stereoPcm[tv.clipCursor * 2u + 0u];
                        sR = clip.stereoPcm[tv.clipCursor * 2u + 1u];
                        ++tv.clipCursor;
                    }
                    else
                    {
                        tv.ageSec = tv.durationSec;
                    }
                }
                else
                {
                    const float a = tv.ageSec;
                    const float distScale = std::clamp(1150.0f / std::max(tv.distanceM, 250.0f), 0.25f, 1.35f);
                    // Multi-tap rolling thunder envelope (crack + 4 staggered channel echoes)
                    const float crack = tv.isClose ? (std::exp(-a * 34.0f) * 1.10f) : 0.0f;
                    const float e0 = std::exp(-std::max(a - 0.05f, 0.0f) * 1.15f) * std::min(a / 0.06f, 1.0f);
                    const float e1 = (a > 0.32f) ? (0.72f * std::exp(-(a - 0.32f) * 1.05f)) : 0.0f;
                    const float e2 = (a > 0.85f) ? (0.55f * std::exp(-(a - 0.85f) * 0.82f)) : 0.0f;
                    const float e3 = (a > 1.65f) ? (0.38f * std::exp(-(a - 1.65f) * 0.68f)) : 0.0f;
                    const float env = (e0 + e1 + e2 + e3) * 0.45f;

                    const float nL = nextWhite();
                    const float nR = nextWhite();
                    // Distance-dependent 2-pole sub-bass low-pass (closer = brighter rumble, far = deep 75 Hz boom)
                    const float rFc = std::clamp(260.0f - tv.distanceM * 0.075f, 65.0f, 240.0f);
                    const float lpAlpha = 1.0f - std::exp(-kTwoPi * rFc * dtSample);
                    tv.lpStateL += (nL - tv.lpStateL) * lpAlpha;
                    tv.lpStateR += (nR - tv.lpStateR) * lpAlpha;
                    tv.lp2StateL += (tv.lpStateL - tv.lp2StateL) * lpAlpha;
                    tv.lp2StateR += (tv.lpStateR - tv.lp2StateR) * lpAlpha;

                    const float rumbleL = tv.lp2StateL * 4.2f * env;
                    const float rumbleR = tv.lp2StateR * 4.2f * env;
                    const float crackL = nL * crack * 0.62f;
                    const float crackR = nR * crack * 0.62f;
                    sL = (rumbleL + crackL) * distScale;
                    sR = (rumbleR + crackR) * distScale;
                }
                const float pL = std::sqrt(std::max(0.0f, 1.0f - tv.panR)) * 1.4142f;
                const float pR = std::sqrt(std::max(0.0f, tv.panR)) * 1.4142f;
                thunderL += sL * pL;
                thunderR += sR * pR;
                ++ti;
            }

            // --- 5. Smooth indoor & underwater low-pass occlusion filter ---
            const float indoorFactorCur = std::max(mCurEnclosure, mCurUnderRoof * 0.55f);
            const float outdoorGain = (1.0f - indoorFactorCur * 0.68f) * (1.0f - mCurUnderwater * 0.92f);
            float occLpL, occBpL, occHpL, occLpR, occBpR, occHpR;
            mOutdoorOccLpL.process(outOutdoorL + thunderL * 1.05f, mCurOutdoorCutoffHz, 0.707f, sr, occLpL, occBpL, occHpL);
            mOutdoorOccLpR.process(outOutdoorR + thunderR * 1.05f, mCurOutdoorCutoffHz, 0.707f, sr, occLpR, occBpR, occHpR);

            // Low-frequency thunder sub-bass transmits through walls slightly more than rain treble
            const float thunderThru = 0.34f * (1.0f - mCurUnderwater * 0.85f);
            const float roofGain = (1.0f - mCurUnderwater);

            const float mixL = (occLpL * outdoorGain + outRoofL * roofGain + thunderL * thunderThru) * mCurMaster;
            const float mixR = (occLpR * outdoorGain + outRoofR * roofGain + thunderR * thunderThru) * mCurMaster;

            // Gentle soft limiter (zero digital clipping!)
            outInterleavedLR[fi * 2u + 0u] = std::tanh(mixL * 0.88f);
            outInterleavedLR[fi * 2u + 1u] = std::tanh(mixR * 0.88f);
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
                LL_INFOS("WeatherAudio") << "Firedodo LGPL hybrid weather audio initialized on OpenAL Soft." << LL_ENDL;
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
