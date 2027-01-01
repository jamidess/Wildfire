// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)

// The sea state of the region water: one wind over the sea decides how high, how long and how steep the
// waves are, and how much of the surface is white. Nothing here needs the viewer or the graphics card, so
// the tests run exactly the numbers that the client runs.

#ifndef FIREDODO_WEATHER_SEA_STATE_H
#define FIREDODO_WEATHER_SEA_STATE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace firedodo_weather
{
    struct RegionSeaState
    {
        float heightM = 0.0f;       // significant wave height: the mean of the highest third, trough to crest. 0 = flat
        float lengthM = 16.5f;      // distance between the biggest crests
        float pull = 0.45f;         // how hard the crests are drawn together (0 = round, 1.6 = about to fall over)
        float leanM = 0.0f;         // how far the highest crests lean forward with the wind
        float foamShare = 0.0f;     // share of the surface that is white, near as well as far away
        float streaks = 0.0f;       // [0..1] how much the old foam is drawn out along the wind
        float spray = 0.0f;         // [0..1] drops torn off the breaking crests
        float swellShare = 0.25f;   // share of the wave height that old waves from another direction bring

        bool operator==(const RegionSeaState&) const = default;
    };

    // The deepest trough is not as deep as the highest crest is high.
    constexpr float kSeaTroughScale = 0.78f;
    // Old swell: 1.7 times longer waves, 48 degrees off the wind.
    constexpr float kSeaSwellLengthRatio = 1.7f;
    constexpr float kSeaSwellTurnRad = -0.8377580f;
    // The sizes of the three wave tiles and the wave numbers (rad/m) where one hands over to the next. The first
    // tile carries every wave longer than about 3 m. Those are the ones that break, so the foam repeats every
    // 184 m and not every 47 m.
    constexpr std::array<float, 3> kSeaTileM = {184.0f, 47.0f, 11.0f};
    constexpr std::array<float, 4> kSeaBandEdges = {1.55f, 2.15f, 5.90f, 8.10f};
    constexpr float kSeaTilePoints = 256.0f;
    // Foam that has stopped breaking stays white for a while, so more is white than what breaks right now.
    constexpr float kSeaWhitePerBreaking = 4.4f;
    // Footprints (m) for which SeaSpectrum::hiddenSlope is known: each is three times the one before.
    constexpr float kSeaHiddenFirstM = 0.04f;
    constexpr std::size_t kSeaHiddenCount = 8u;

    // Named sea states for the slider, and the wind that gives them.
    constexpr std::array<float, 6> kSeaLevelWindMs = {1.5f, 7.0f, 10.0f, 14.0f, 20.0f, 24.0f};
    constexpr std::array<const char*, 6> kSeaLevelName = {"Calm", "Moderate", "Fresh", "Rough", "Storm", "Severe Storm"};

    namespace sea_detail
    {
        inline float mix(float a, float b, float t) noexcept { return a + (b - a) * t; }

        inline float step01(float lo, float hi, float x) noexcept
        {
            const float t = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }

        inline double normalBelow(double z) noexcept { return 0.5 * std::erfc(-z * 0.70710678118654752); }
    }

    // Share of the sea that is white at a wind of windMs, 10 m up, as counted on photographs of the real sea
    // (Callaghan et al. 2008).
    inline float realWhitecapShare(float windMs) noexcept
    {
        const float u = std::clamp(windMs, 0.0f, 26.0f);
        const float low = (u > 3.70f) ? 3.18e-5f * (u - 3.70f) * (u - 3.70f) * (u - 3.70f) : 0.0f;
        const float high = 4.82e-6f * (u + 1.98f) * (u + 1.98f) * (u + 1.98f);
        // The two curves meet near 10 m/s; the smaller one holds on both sides.
        return (u <= 3.70f) ? 0.0f : std::min(low, high);
    }

    inline float seaWindForLevel(float level) noexcept
    {
        const float x = std::clamp(level, 0.0f, static_cast<float>(kSeaLevelWindMs.size() - 1u));
        const std::size_t i = std::min(static_cast<std::size_t>(x), kSeaLevelWindMs.size() - 2u);
        return sea_detail::mix(kSeaLevelWindMs[i], kSeaLevelWindMs[i + 1u], x - static_cast<float>(i));
    }

    // The named sea state that is closest to a wind.
    inline std::size_t seaLevelForWind(float windMs) noexcept
    {
        std::size_t i = 0u;
        while (i + 1u < kSeaLevelWindMs.size() && windMs > 0.5f * (kSeaLevelWindMs[i] + kSeaLevelWindMs[i + 1u])) ++i;
        return i;
    }

    // WildfireWaterWaveStrength is 0 for flat water, 0.5 for waves as high as the wind has them and 1.5 for the
    // highest. The window shows it as how many times as high the waves are.
    inline float seaHeightFactor(float waves) noexcept { return (waves <= 0.5f) ? waves * 2.0f : 1.0f + (waves - 0.5f) * 0.6f; }
    inline float seaWavesForHeightFactor(float factor) noexcept { return (factor <= 1.0f) ? factor * 0.5f : 0.5f + (factor - 1.0f) / 0.6f; }

    inline RegionSeaState regionSeaStateForWind(float windMs) noexcept
    {
        struct Knot { float windMs, heightM, lengthM, pull; };
        // The waves are kept low, because the water that avatars and boats meet is flat. They look big by being
        // steep: storm waves are about 17 times as long as they are high, as in a real storm.
        constexpr std::array<Knot, 8> k = {{
            {0.0f, 0.18f, 16.5f, 0.45f},
            {3.5f, 0.22f, 15.0f, 0.65f},
            {5.0f, 0.25f, 13.0f, 0.85f},
            {7.0f, 0.32f, 11.0f, 1.10f},
            {10.0f, 0.55f, 14.0f, 1.30f},
            {14.0f, 0.80f, 16.0f, 1.45f},
            {20.0f, 1.08f, 18.0f, 1.60f},
            {24.0f, 1.30f, 22.0f, 1.60f},
        }};
        const float u = std::isfinite(windMs) ? std::clamp(windMs, k.front().windMs, k.back().windMs) : 0.0f;
        std::size_t i = 0u;
        while (i + 2u < k.size() && u > k[i + 1u].windMs) ++i;
        const float t = (u - k[i].windMs) / (k[i + 1u].windMs - k[i].windMs);
        RegionSeaState out{};
        out.heightM = sea_detail::mix(k[i].heightM, k[i + 1u].heightM, t);
        out.lengthM = sea_detail::mix(k[i].lengthM, k[i + 1u].lengthM, t);
        out.pull = sea_detail::mix(k[i].pull, k[i + 1u].pull, t);
        out.leanM = 0.25f * sea_detail::step01(8.0f, 18.0f, u);
        out.foamShare = realWhitecapShare(u);
        out.streaks = std::clamp((u - 11.0f) / 7.0f, 0.0f, 1.0f);
        out.spray = sea_detail::step01(15.0f, 24.0f, u);
        return out;
    }

    // What the user has set, on top of what the wind gives.
    struct SeaControls
    {
        float waves = 0.5f;         // 0 = flat water, 0.5 = as the wind has it, 1.5 = 1.6 times as high
        float length = 1.0f;        // 0.5 = half as far between the crests, 1 = as the wind has it, 2 = up to twice as far
        float choppiness = 1.0f;    // 0.2 = round waves, 1 = as the wind has it, 2 = as sharp as they can be
        float whitecaps = 1.0f;     // 0 = no foam, 1 = as in nature, 2 = twice as much
        float swell = -1.0f;        // < 0 = as usual, otherwise the share of the height that old swell brings
    };

    // Every slider goes evenly to the most and the least that water can take, so no part of it is without effect.
    // lengthFactor: shorter waves on a lake, longer ones on the open ocean.
    inline RegionSeaState regionSeaState(float windMs, const SeaControls& user, float lengthFactor = 1.0f) noexcept
    {
        const auto ranged = [](float v, float lo, float hi, float otherwise) noexcept {
            return std::isfinite(v) ? std::clamp(v, lo, hi) : otherwise;
        };
        RegionSeaState out = regionSeaStateForWind(windMs);
        const float lifted = seaHeightFactor(ranged(user.waves, 0.0f, 1.5f, 0.5f));
        const float drawnOut = ranged(user.length, 0.5f, 2.0f, 1.0f);
        const auto lengthAt = [&](float higher) noexcept {
            // Higher waves are longer too, or they would be steeper than water can stand.
            const float own = std::max(out.lengthM * lengthFactor * std::pow(std::max(higher, 1.0f), 0.8f), 5.0f);
            return (drawnOut <= 1.0f)
                ? sea_detail::mix(std::max(own * 0.5f, 5.0f), own, drawnOut * 2.0f - 1.0f)
                : sea_detail::mix(own, std::max(std::min(own * 2.0f, 45.0f), own), drawnOut - 1.0f);
        };
        const float steepest = 0.085f;
        const float heightM = std::min(out.heightM, lengthAt(1.0f) * steepest) * lifted;
        out.lengthM = lengthAt(lifted);
        out.heightM = std::min(heightM, out.lengthM * steepest);
        const float chop = ranged(user.choppiness, 0.0f, 2.0f, 1.0f);
        out.pull = (chop <= 1.0f) ? out.pull * chop : sea_detail::mix(out.pull, std::min(out.pull * 1.35f, 1.9f), chop - 1.0f);
        out.leanM *= std::min(chop, 1.0f) * std::min(lifted, 1.0f);
        if (user.swell >= 0.0f) out.swellShare = ranged(user.swell, 0.0f, 0.75f, 0.25f);
        const float rough = sea_detail::step01(0.25f, 0.8f, lifted);
        out.foamShare *= ranged(user.whitecaps, 0.0f, 2.0f, 1.0f) * rough;
        out.streaks *= rough;
        out.spray *= rough * std::min(ranged(user.whitecaps, 0.0f, 2.0f, 1.0f), 1.0f);
        return out;
    }

    inline bool seaStateValid(const RegionSeaState& s) noexcept
    {
        const auto within = [](float v, float lo, float hi) noexcept { return std::isfinite(v) && v >= lo && v <= hi; };
        return within(s.heightM, 0.0f, 2.5f) && within(s.lengthM, 2.0f, 60.0f) && within(s.pull, 0.0f, 2.0f) &&
               within(s.leanM, 0.0f, 0.5f) && within(s.foamShare, 0.0f, 0.5f) && within(s.streaks, 0.0f, 1.0f) &&
               within(s.spray, 0.0f, 1.0f) && within(s.swellShare, 0.0f, 0.95f);
    }

    // What the shaders need to draw a RegionSeaState, and what the drawn sea will measure.
    struct SeaSpectrum
    {
        float peakOmega = 1.0f;     // rad/s of the biggest wind waves
        float windGain = 0.0f;
        float swellOmega = 1.0f;
        float swellGain = 0.0f;
        float slopeVariance = 0.0f; // of all waves that are drawn
        // Slope variance of the waves that disappear in a footprint of kSeaHiddenFirstM * 3^i metres.
        std::array<float, kSeaHiddenCount> hiddenSlope{};
        float foldSigma = 0.05f;    // spread of the fold (1 = flat water, 0 = the surface stands up and breaks)
        float breakBelow = -1.0f;   // the fold that the breaking share of the surface lies below
        float breakWidth = 0.02f;
    };

    namespace sea_detail
    {
        inline double omegaOf(double k) noexcept
        {
            return std::sqrt(9.81 * k * std::tanh(std::min(k * 24.0, 20.0)) * (1.0 + k * k / 136900.0));
        }

        // Donelan-Banner spread: narrow for the big waves, wide for the short ones.
        inline double spreadSharpness(double r) noexcept
        {
            if (r < 0.95) return 2.61 * std::pow(std::max(r, 0.56), 1.3);
            if (r < 1.6) return 2.28 * std::pow(r, -1.3);
            return std::pow(10.0, -0.4 + 0.8393 * std::pow(r, -1.134));
        }

        struct Turns { double c2, c4; }; // mean cos 2a and cos 4a over all directions a around the main one

        template <typename F>
        inline Turns turnsOf(F&& weight) noexcept
        {
            double w = 0.0, c2 = 0.0, c4 = 0.0;
            constexpr int n = 96;
            for (int i = 0; i < n; ++i)
            {
                const double a = (i + 0.5) * (3.14159265358979 / n);
                const double p = weight(a);
                w += p;
                c2 += p * std::cos(2.0 * a);
                c4 += p * std::cos(4.0 * a);
            }
            return {c2 / w, c4 / w};
        }

        inline Turns windTurns(double sharpness) noexcept
        {
            constexpr int n = 48;
            constexpr double lo = 0.38, hi = 2.75;
            static const std::array<Turns, n> table = [] {
                std::array<Turns, n> t{};
                for (int i = 0; i < n; ++i)
                {
                    const double b = lo + (hi - lo) * i / (n - 1);
                    t[static_cast<std::size_t>(i)] = turnsOf([b](double a) { const double c = std::cosh(b * a); return 1.0 / (c * c); });
                }
                return t;
            }();
            const double x = std::clamp((sharpness - lo) / (hi - lo), 0.0, 1.0) * (n - 1);
            const int i = std::min(static_cast<int>(x), n - 2);
            const Turns& a = table[static_cast<std::size_t>(i)];
            const Turns& b = table[static_cast<std::size_t>(i) + 1u];
            return {a.c2 + (b.c2 - a.c2) * (x - i), a.c4 + (b.c4 - a.c4) * (x - i)};
        }

        inline Turns swellTurns() noexcept
        {
            static const Turns t = turnsOf([](double a) { return std::pow(std::cos(0.5 * a), 60.0); });
            return t;
        }

        // The fold J = (1 + a)(1 + b) - c^2 of a sea whose a, b and c are normally distributed waves sums.
        // With s = (a + b)/2 and d = (a - b)/2 it is (1 + s)^2 - d^2 - c^2.
        struct FoldStatistics
        {
            double ss = 0.0, dd = 0.0, cc = 0.0, sd = 0.0, sc = 0.0, dc = 0.0;

            double shareBelow(double fold) const noexcept
            {
                const double sigmaD = std::sqrt(std::max(dd, 1e-14));
                const double dcSlope = dc / (sigmaD * sigmaD);
                const double sigmaC = std::sqrt(std::max(cc - dcSlope * dc, 1e-14));
                const double det = std::max(dd * cc - dc * dc, 1e-28);
                const double byD = (sd * cc - sc * dc) / det;
                const double byC = (sc * dd - sd * dc) / det;
                const double sigmaS = std::sqrt(std::max(ss - byD * sd - byC * sc, 1e-14));
                double sum = 0.0, weight = 0.0;
                constexpr int n = 8;
                constexpr double reach = 4.4;
                for (int i = -n; i <= n; ++i)
                {
                    const double u = reach * i / n;
                    const double wd = std::exp(-0.5 * u * u);
                    const double d = sigmaD * u;
                    for (int j = -n; j <= n; ++j)
                    {
                        const double v = reach * j / n;
                        const double w = wd * std::exp(-0.5 * v * v);
                        const double c = dcSlope * d + sigmaC * v;
                        const double q = fold + d * d + c * c;
                        weight += w;
                        if (q > 0.0) sum += w * normalBelow((std::sqrt(q) - 1.0 - byD * d - byC * c) / sigmaS);
                    }
                }
                return sum / weight;
            }

            double foldAtShare(double share) const noexcept
            {
                double lo = 1.0 - 7.0 * 2.0 * std::sqrt(ss) - 0.2, hi = 1.0 + 4.0 * std::sqrt(ss);
                for (int i = 0; i < 18; ++i)
                {
                    const double m = 0.5 * (lo + hi);
                    (shareBelow(m) < share ? lo : hi) = m;
                }
                return 0.5 * (lo + hi);
            }
        };
    }

    // Everything about the spectrum that depends on the sea state. Takes about a quarter of a millisecond, so
    // call it when the sea state has changed and not for every picture.
    inline SeaSpectrum computeSeaSpectrum(const RegionSeaState& sea) noexcept
    {
        using namespace sea_detail;
        constexpr int n = 160;
        const double kLow = 6.283185307 / kSeaTileM[0], kHigh = 6.283185307 * 127.0 / kSeaTileM[2];
        const double height = std::max(static_cast<double>(sea.heightM), 1e-3);
        const double peakK = 6.283185307 / std::clamp(static_cast<double>(sea.lengthM), 2.0, 60.0);
        const double windOmega = omegaOf(peakK);
        const double swellOmega = windOmega / std::sqrt(static_cast<double>(kSeaSwellLengthRatio));
        const double swellPart = std::clamp(static_cast<double>(sea.swellShare), 0.0, 0.95);
        std::array<double, n> ks{}, wind{}, swell{};
        double windSum = 0.0, swellSum = 0.0;
        const double stepLog = std::log(kHigh / kLow) / n;
        for (int i = 0; i < n; ++i)
        {
            const std::size_t at = static_cast<std::size_t>(i);
            const double k = kLow * std::exp((i + 0.5) * stepLog);
            const double om = omegaOf(k);
            const double dOmega = omegaOf(k * std::exp(0.5 * stepLog)) - omegaOf(k * std::exp(-0.5 * stepLog));
            const double damp = std::exp(-k * k * 0.00022);
            const double sigma = (om <= windOmega ? 0.07 : 0.09) * windOmega;
            const double peak = std::exp(-0.5 * (om - windOmega) * (om - windOmega) / (sigma * sigma));
            const double r4 = std::pow(windOmega / om, 4.0);
            ks[at] = k;
            wind[at] = std::pow(om, -5.0) * std::exp(-1.25 * std::min(r4, 60.0)) * std::pow(3.3, peak) * damp * dOmega;
            const double sw = (om - swellOmega) / (0.10 * swellOmega);
            swell[at] = std::exp(-0.5 * sw * sw) * damp * dOmega;
            windSum += wind[at];
            swellSum += swell[at];
        }
        const double variance = height * height / 16.0;
        const double windGain = variance * (1.0 - swellPart * swellPart) / std::max(windSum, 1e-30);
        const double swellGain = variance * swellPart * swellPart / std::max(swellSum, 1e-30);

        SeaSpectrum out{};
        out.peakOmega = static_cast<float>(windOmega);
        out.windGain = static_cast<float>(windGain);
        out.swellOmega = static_cast<float>(swellOmega);
        out.swellGain = static_cast<float>(swellGain);

        FoldStatistics fold{};
        const Turns old = swellTurns();
        const double turn2 = std::cos(2.0 * kSeaSwellTurnRad), turn2s = std::sin(2.0 * kSeaSwellTurnRad);
        const double turn4 = std::cos(4.0 * kSeaSwellTurnRad), turn4s = std::sin(4.0 * kSeaSwellTurnRad);
        const double texel = kSeaTileM[0] / kSeaTilePoints;
        std::array<double, kSeaHiddenCount> left{};
        double slope = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const std::size_t at = static_cast<std::size_t>(i);
            const double k = ks[at], k2 = k * k;
            const double ew = wind[at] * windGain, es = swell[at] * swellGain;
            const double mss = (ew + es) * k2;
            slope += mss;
            double print = kSeaHiddenFirstM;
            for (std::size_t f = 0u; f < kSeaHiddenCount; ++f, print *= 3.0)
            {
                left[f] += mss * std::exp(-0.25 * (k * print) * (k * print));
            }
            // The breaking waves are those of the first tile, read between its points.
            const double gate = 1.0 - static_cast<double>(step01(kSeaBandEdges[0], kSeaBandEdges[1], static_cast<float>(k)));
            if (gate <= 0.0) continue;
            const double seen = gate * (2.0 + std::cos(k * texel)) / 3.0 * k2 * sea.pull * sea.pull;
            const Turns w = windTurns(spreadSharpness(omegaOf(k) / windOmega));
            const double c2 = ew * w.c2 + es * old.c2 * turn2, s2 = es * old.c2 * turn2s;
            const double c4 = ew * w.c4 + es * old.c4 * turn4, s4 = es * old.c4 * turn4s;
            const double e = ew + es;
            // a = -k cos^2, b = -k sin^2, c = -k cos sin of the direction
            fold.ss += seen * e * 0.25;
            fold.dd += seen * (e + c4) * 0.125;
            fold.cc += seen * (e - c4) * 0.125;
            fold.sd += seen * c2 * 0.25;
            fold.sc += seen * s2 * 0.25;
            fold.dc += seen * s4 * 0.125;
        }
        out.slopeVariance = static_cast<float>(slope);
        for (std::size_t f = 0u; f < kSeaHiddenCount; ++f) out.hiddenSlope[f] = static_cast<float>(std::max(slope - left[f], 0.0));
        out.foldSigma = static_cast<float>(std::max(2.0 * std::sqrt(fold.ss), 1e-3));
        const double breaking = std::clamp(static_cast<double>(sea.foamShare) / kSeaWhitePerBreaking, 0.0, 0.25);
        if (breaking > 1e-6)
        {
            const double limit = fold.foldAtShare(breaking);
            out.breakBelow = static_cast<float>(limit);
            out.breakWidth = static_cast<float>(std::max(limit - fold.foldAtShare(breaking * 0.25), 0.02));
        }
        else
        {
            out.breakBelow = -8.0f; // nothing breaks
        }
        return out;
    }
} // namespace firedodo_weather

#endif // FIREDODO_WEATHER_SEA_STATE_H
