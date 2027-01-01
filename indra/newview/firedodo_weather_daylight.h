// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)

// The light under the clouds of the personal weather. A closed deck of clouds does not only take the sun away: it
// spreads its light, so that the ground is lit from the whole sky and the sky is about as bright as white things
// on the ground. Everything here is counted from the light that the region has by itself, so a night stays a night.
//
// Sky, clouds, fog, water, surfaces and the traced light all take their numbers from here. Nothing needs the
// viewer or the graphics card, so the tests run exactly what the client runs.

#ifndef FIREDODO_WEATHER_DAYLIGHT_H
#define FIREDODO_WEATHER_DAYLIGHT_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace firedodo_weather
{
    // The region's own light as it meets the surfaces, before any weather: the values of
    // firedodo_native::TerrainLightingParameters and two that belong to the sky.
    struct RegionLight
    {
        std::array<float, 3> sunRgb{};      // colour of the sun or the moon (sRGB)
        std::array<float, 3> ambientRgb{};  // sRGB
        std::array<float, 3> blueDensity{};
        float hazeDensity = 0.0f;
        float densityMultiplier = 0.0f;
        float maxY = 1.0f;
        float lightNormY = 1.0f;            // height of the light as the shaders use it, never below the horizon
        float lightUp = 1.0f;               // z of the unit vector to the sun or the moon
        float cloudShadow = 0.0f;
        float sunScale = 1.0f;
        float ambientScale = 1.0f;
        float probeAmbiance = 0.0f;         // 0 = an old sky
        float skyScale = 1.0f;              // the sky is this much brighter than its colours say
        bool sunUp = true;
        bool classic = false;               // old skies: sun and ambient light are added up as sRGB
    };

    struct WeatherDaylight
    {
        float closed = 0.0f;                // [0..1] how much of the sky is one closed deck of clouds or fog
        float day = 1.0f;                   // share of the region's light that is left under that deck
        float sun = 1.0f;                   // share of the direct sun or moon that is left
        float disc = 1.0f;                  // share of the sun's disc that is seen: its glitter in the water
        float through = 1.0f;               // share of the sun that the map of cloud shadows lets by, over a wide area
        std::array<float, 3> onWhite{};     // light on a white level surface under the deck (linear)
        float fromSky = 1.0f;               // share of onWhite that comes from the sky, not from what is left of the sun
        float ground = 0.2f;                // share of the light that the ground throws back up

        bool operator==(const WeatherDaylight&) const = default;
    };

    // The map of cloud shadows lets this share of the sun through under a full cover, taken over a wide area.
    constexpr float kCloudMapSunMean = 0.49f;
    // How bright an evenly grey sky is, as a share of a white level surface below it: this at the horizon, and
    // that much more straight up. Together they light the surface with exactly 1.
    constexpr float kOvercastHorizon = 0.50f;
    constexpr float kOvercastRise = 0.75f;
    constexpr float kHorizonUp = 0.025f; // z of the direction in which the client takes the sky's colour at the horizon

    namespace daylight_detail
    {
        inline float mix(float a, float b, float t) noexcept { return a + (b - a) * t; }

        inline float step01(float lo, float hi, float x) noexcept
        {
            const float t = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }

        inline float ranged(float v, float lo, float hi, float otherwise) noexcept
        {
            return std::isfinite(v) ? std::clamp(v, lo, hi) : otherwise;
        }

        inline float toLinear(float c) noexcept
        {
            if (!(c > 0.0f)) return 0.0f;
            return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }

        inline float toSrgb(float c) noexcept
        {
            if (!(c > 0.0f)) return 0.0f;
            return (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
        }

        inline float luminance(const std::array<float, 3>& c) noexcept
        {
            return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        }

        inline float middle(const std::array<float, 3>& c) noexcept // lightness as the shaders' sky dome has it
        {
            return 0.5f * (std::min({c[0], c[1], c[2]}) + std::max({c[0], c[1], c[2]}));
        }
    }

    inline float overcastDome(float up) noexcept
    {
        return kOvercastHorizon + kOvercastRise * std::clamp(up, 0.0f, 1.0f);
    }

    // Light on a white level surface out in the open (linear), as PSLitOpaqueMain works it out.
    // sun: share of the direct sun that is left. through: share that the cloud map lets through.
    // skyRgb: what the sky alone gives, when the caller wants something else than the region's own (classic: linear too).
    inline std::array<float, 3> lightOnWhite(
        const RegionLight& r,
        float sun = 1.0f,
        float through = 1.0f,
        const std::array<float, 3>* skyRgb = nullptr) noexcept
    {
        using namespace daylight_detail;
        const float up = std::clamp(r.lightUp, 0.0f, 1.0f);
        const float air = r.densityMultiplier * std::max(r.maxY, 1.0f);
        const float aboveHorizon = 1.0f / std::max(r.lightNormY, 1.0e-6f);

        std::array<float, 3> sunlit{};      // sRGB so far
        std::array<float, 3> sky{};         // sRGB so far
        for (std::size_t c = 0u; c < 3u; ++c)
        {
            const float thickness = (r.blueDensity[c] + r.hazeDensity * 0.25f) * air;
            sunlit[c] = r.sunRgb[c] * std::exp(-std::min(thickness * aboveHorizon, 80.0f));
            const float ambient = r.ambientRgb[c] + (1.0f - r.ambientRgb[c]) * (r.cloudShadow * 0.5f);
            sky[c] = std::pow(std::max(ambient, 0.0f), 0.9f) * 0.57f * (1.0f - 0.25f * up * up);
        }

        std::array<float, 3> out{};
        if (r.classic)
        {
            const float faced = toSrgb(std::min(std::pow(up, 1.2f), through));
            const float left = std::pow(std::max(sun, 0.0f), 1.0f / 2.2f);
            for (std::size_t c = 0u; c < 3u; ++c)
            {
                const float ambient = skyRgb ? toSrgb((*skyRgb)[c] / 1.1f) : sky[c] * r.ambientScale * 0.9f;
                out[c] = 1.1f * toLinear(ambient + faced * sunlit[c] * r.sunScale * left * (1.35f * 0.7f));
            }
            return out;
        }

        for (float& c : sky) c = toLinear(c);
        const float grey = luminance(sky) * r.ambientScale;
        std::array<float, 3> sunLinear{};
        for (std::size_t c = 0u; c < 3u; ++c) sunLinear[c] = toLinear(sunlit[c]) * r.sunScale;
        float fromSky = grey;
        const float probes = std::clamp(r.probeAmbiance, 0.0f, 4.0f);
        if (!skyRgb && probes > 0.0f && r.densityMultiplier > 0.0f && (r.sunScale + r.ambientScale) > 0.0f)
        {
            // Newer skies light the surfaces with the sky dome itself.
            const float blue = std::max(middle(r.blueDensity), 0.0f);
            const float haze = std::fabs(r.hazeDensity);
            const float both = std::max(blue + haze, 1.0e-5f);
            const float blueShare = std::clamp(blue * 1.12f, 0.0f, 1.5f) * (blue / both);
            const float hazeShare = 0.19f * (haze / both);
            const float offAxis = 1.0f / std::max(0.42f + std::max(r.lightNormY, 0.0f), 1.0e-4f);
            std::array<float, 3> sunAside{};
            for (std::size_t c = 0u; c < 3u; ++c)
            {
                sunAside[c] = std::max(r.sunRgb[c], 0.0f) *
                    std::exp(-std::min((r.blueDensity[c] + r.hazeDensity * 0.25f) * air * offAxis, 80.0f));
            }
            const float sunL = middle(sunAside);
            const float ambientL = 0.35f * middle({std::max(r.ambientRgb[0], 0.0f), std::max(r.ambientRgb[1], 0.0f),
                                                   std::max(r.ambientRgb[2], 0.0f)});
            const float through42 = std::exp(-std::clamp(both * air / 0.42f, 0.0f, 12.0f));
            const float glow = r.sunUp ? 0.72f : 0.0f;
            const float above = (blueShare * (sunL + ambientL) + hazeShare * (sunL * glow + ambientL)) * (1.0f - through42);
            const float sunBelow = sunL * (1.0f - r.cloudShadow);
            const float ambientBelow = ambientL + std::max(0.0f, 1.0f - ambientL) * (r.cloudShadow * 0.5f);
            const float below = blueShare * (sunBelow + ambientBelow) + hazeShare * (sunBelow * glow + ambientBelow);
            const float dome = std::clamp(2.0f * mix(above, below, 1.0f - std::sqrt(std::sqrt(through42))), 0.0f, 5.0f);
            fromSky = mix(grey, toLinear(dome) * r.skyScale * probes, std::min(probes, 1.0f));
        }
        for (std::size_t c = 0u; c < 3u; ++c)
        {
            out[c] = (skyRgb ? (*skyRgb)[c] : fromSky) + sunLinear[c] * (up * std::min(sun, 1.0f) * through);
        }
        return out;
    }

    // The fog that lies above a height: its optical thickness straight up. It thins out as the fog itself is drawn.
    inline float fogAbove(float extinction, float baseZ, float scaleHeight, float z) noexcept
    {
        const float above = std::max(z - baseZ, 0.0f) / std::max(scaleHeight, 0.5f);
        const float thick = extinction * scaleHeight * std::exp(-std::min(above, 80.0f));
        return daylight_detail::ranged(thick, 0.0f, 50.0f, 0.0f);
    }

    // coverage, darkness and sunlight: cloud cover, how dark the clouds are and what the weather leaves of the
    // sun's colour, all three as the weather has them right now. snow: how much snow lies on the ground.
    // fog: how much of it is above the place that the light is for (fogAbove).
    inline WeatherDaylight weatherDaylight(
        float coverage, float darkness, float sunlight, float snow, float fog, const RegionLight& region) noexcept
    {
        using namespace daylight_detail;
        WeatherDaylight out{};
        const float cover = ranged(coverage, 0.0f, 1.0f, 0.0f);
        const float clouds = step01(0.55f, 0.92f, cover);
        // Thick fog is a deck of its own: white all around, with little left of the sun. Haze is not.
        const float over = ranged(fog, 0.0f, 50.0f, 0.0f);
        const float fogged = step01(0.15f, 0.85f, 1.0f - std::exp(-over / 0.6f));
        const float sunInFog = mix(1.0f, std::exp(-over / std::clamp(region.lightUp, 0.15f, 1.0f)), fogged);
        out.closed = 1.0f - (1.0f - clouds) * (1.0f - fogged);
        out.day = 1.0f - 0.55f * ranged(darkness, 0.0f, 1.0f, 0.0f);
        out.disc = (1.0f - step01(0.40f, 0.90f, cover)) * sunInFog;
        out.through = mix(1.0f, kCloudMapSunMean, clouds);
        // The weather's own number is meant for sRGB colours: 0.18 of a colour is 0.023 of the light.
        out.sun = mix(1.0f, std::pow(ranged(sunlight, 0.0f, 1.0f, 1.0f), 2.2f), clouds) * sunInFog;
        out.ground = mix(0.20f, 0.65f, ranged(snow, 0.0f, 1.0f, 0.0f));

        const std::array<float, 3> clear = lightOnWhite(region);
        const float light = luminance(clear);
        // Clouds spread all colours alike: half of what is special about the region's light is left.
        constexpr std::array<float, 3> kCloudGrey = {0.970f, 1.003f, 1.040f};
        for (std::size_t c = 0u; c < 3u; ++c)
        {
            out.onWhite[c] = out.day * mix(clear[c], light * kCloudGrey[c], 0.5f);
        }

        // What is left of the sun comes on top of the light from the sky. Take that much away from the sky.
        const float wanted = luminance(out.onWhite);
        if (wanted > 1.0e-6f)
        {
            constexpr std::array<float, 3> kDark{};
            const float sunOnly = luminance(lightOnWhite(region, out.sun, out.through, &kDark));
            const float share = region.classic
                ? 1.1f * toLinear(toSrgb(wanted / 1.1f) - toSrgb(sunOnly / 1.1f)) / wanted
                : 1.0f - sunOnly / wanted;
            out.fromSky = std::clamp(share, 0.25f, 1.0f);
        }
        return out;
    }

    // What the weather does to the multiplier of the sun that the surface shaders have. Old skies use it on sRGB.
    inline float sunScaleUnder(const WeatherDaylight& light, bool classic) noexcept
    {
        return classic ? std::pow(std::max(light.sun, 0.0f), 1.0f / 2.2f) : light.sun;
    }

    // And what is still to be taken away where the sun of an old sky is used as linear light.
    inline float linearSunLeft(const WeatherDaylight& light, bool classic) noexcept
    {
        return classic ? std::pow(std::max(light.sun, 0.0f), 1.0f - 1.0f / 2.2f) : 1.0f;
    }

    // The light on something small and white in the air under the deck, such as snow or spray: the mean of all its
    // sides (linear). A level surface gets more, because it only sees the sky.
    inline std::array<float, 3> lightInAir(const WeatherDaylight& light) noexcept
    {
        const float share = 0.44f * light.fromSky + 0.40f * (1.0f - light.fromSky) + 0.50f * light.ground;
        return {light.onWhite[0] * share, light.onWhite[1] * share, light.onWhite[2] * share};
    }

    // The light in the weather's fog (linear) is the light of the sky at the horizon, so that far things fade into the sky.
    // Under closed clouds it is lit from all sides, also from the ground, and gets a little more: 0.55 of a white surface.
    // horizonSrgb: skyColourUnder just above the horizon, skyScale: the same as there.
    inline std::array<float, 3> lightInFog(
        const WeatherDaylight& light, const std::array<float, 3>& horizonSrgb, float skyScale) noexcept
    {
        using namespace daylight_detail;
        constexpr float kFogOfWhite = 0.55f;
        const float scale = ranged(skyScale, 0.05f, 100.0f, 1.0f);
        std::array<float, 3> out{};
        for (std::size_t c = 0u; c < 3u; ++c)
        {
            out[c] = toLinear(ranged(horizonSrgb[c], 0.0f, 5.0f, 0.0f)) * scale +
                light.onWhite[c] * ((kFogOfWhite - overcastDome(kHorizonUp)) * light.closed);
        }
        return out;
    }

    // Share of its own colour that the water keeps. The region sets that colour for its own light.
    inline float waterColourShare(const WeatherDaylight& light) noexcept
    {
        return 1.0f + (light.day - 1.0f) * light.closed;
    }

    // The pictures that the client takes of its surroundings (reflection probes) light the rooms and are mirrored in
    // things, so they have to be taken again when the weather has changed the light: soon when it is much, and once
    // more when the light has come to rest, so that a room does not keep a little of the weather before.
    class ProbeLightWatch
    {
    public:
        bool outdated(const WeatherDaylight& light, double nowSec) noexcept
        {
            const Light now = of(light);
            if (apart(now, mSeen) > 0.004f)
            {
                mSeen = now;
                mMovedAt = nowSec;
            }
            const float off = apart(now, mTaken);
            return off > 0.15f || (off > 0.02f && nowSec - mMovedAt >= 1.0);
        }

        void take(const WeatherDaylight& light) noexcept { mTaken = of(light); }

    private:
        using Light = std::array<float, 3>; // shares of the sun and of the brightness that are left, and how grey it is

        static Light of(const WeatherDaylight& light) noexcept
        {
            return {light.sun, waterColourShare(light), light.closed};
        }

        static float apart(const Light& a, const Light& b) noexcept
        {
            return std::max({std::fabs(a[0] - b[0]), std::fabs(a[1] - b[1]), std::fabs(a[2] - b[2])});
        }

        Light mTaken{1.0f, 1.0f, 0.0f};
        Light mSeen{1.0f, 1.0f, 0.0f};
        double mMovedAt = 0.0;
    };

    // A colour of the sky (sRGB, times two, as the sky shaders have it) with the closed deck in front of it.
    // up: z of the direction, skyScale: the sky is this much brighter than its colours say.
    inline std::array<float, 3> skyColourUnder(
        const WeatherDaylight& light, const std::array<float, 3>& srgb, float up, float skyScale) noexcept
    {
        using namespace daylight_detail;
        if (light.closed <= 0.0f) return srgb;
        std::array<float, 3> out{};
        for (std::size_t c = 0u; c < 3u; ++c)
        {
            const float deck = light.onWhite[c] * overcastDome(up) / std::max(skyScale, 0.05f);
            out[c] = std::clamp(toSrgb(mix(toLinear(srgb[c]), deck, light.closed)), 0.0f, 5.0f);
        }
        return out;
    }
}

#endif // FIREDODO_WEATHER_DAYLIGHT_H
