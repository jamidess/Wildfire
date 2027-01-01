// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)

// The constants of the ocean passes and the place of the foam maps. Needs neither the viewer nor the graphics
// card, so the tests drive the ocean shaders with exactly the numbers that the client gives them.

#ifndef FIREDODO_D3D12_WATER_OCEAN_SIM_H
#define FIREDODO_D3D12_WATER_OCEAN_SIM_H

#include "firedodo_weather_sea_state.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace firedodo_d3d12_cutover
{
    // The foam lies in two maps around the camera: a sharp one and one that reaches four times as far.
    constexpr int kOceanFoamTexels = 512;
    constexpr std::array<float, 2> kOceanFoamSpanM = {160.0f, 640.0f};
    // The foam floats with the wind, and its maps float along with it, so it is never smeared out. Its place is
    // counted in metres that start over at 4000. That is a whole number of texels in both maps and of repeats of
    // the foam texture, so nothing jumps when it happens.
    constexpr double kOceanFoamWrapM = 4000.0;
    // The pattern of the white streaks along the wind is 40 m across them and 120 m along. It has to fit into those 4000 m
    // a whole number of times too, so the streaks lie up to a degree beside the wind.
    constexpr double kOceanStreakWideM = 40.0;
    constexpr double kOceanStreakLongTimes = 3.0;
    constexpr float kOceanDepthM = 24.0f;
    constexpr float kOceanFreshFoamLifeSec = 0.95f;
    constexpr float kOceanFoamRaggedness = 0.10f;
    // The spray that a hard wind tears off the crests: veils of mist and drops that live on the graphics card.
    constexpr std::uint32_t kOceanSprayDrops = 4096u;
    constexpr float kOceanSprayLifeSec = 2.4f;      // nothing stays longer in the air
    constexpr float kOceanSprayWindShare = 0.55f;   // how much of the wind there is just above the waves

    // The same layout as OceanConstants in the ocean shaders.
    struct alignas(256) OceanSimConstants
    {
        std::array<float, 4> tileM{};           // xyz = width of the wave tiles (m), w = depth that sets the pace of the waves (m)
        std::array<float, 4> bandEdges{};       // wave numbers where one tile hands over to the next (rad/m)
        std::array<float, 4> windAndTime{};     // xy = where the wind waves go, z = time (s), w = how hard the crests are drawn together
        std::array<float, 4> swellAndHeight{};  // xy = where the old swell goes, z = significant wave height (m), w = trough scale
        std::array<float, 4> spectrum{};        // x = peak of the wind waves (rad/s), y = their gain, zw = the same for the swell
        std::array<float, 4> breaking{};        // x = the surface breaks below this fold, y = width of the limit, z = raggedness, w = lean (m)
        std::array<float, 4> foamLife{};        // xy = share of the fresh and the old foam left after this step, zw = how long they live (s)
        std::array<float, 4> foamMiddle{};      // middle of the near (xy) and the far map (zw) in the resting water (m)
        std::array<float, 4> foamPlace{};       // the same two places counted along with the floating foam (m)
        std::array<std::int32_t, 4> foamShift{};// texels that the near (xy) and the far map (zw) have moved since the last picture
        std::array<float, 4> foamSpan{};        // xy = width of the two maps (m), z = 1 = forget the old foam, w = shore foam strength
        std::array<float, 4> waterAndLand{};    // x = height of the water, y = 1 / width of the near land map (0 = none), zw = its corner
        std::array<float, 4> tileOffset01{};    // where the region lies in the first (xy) and second tile (zw)
        std::array<float, 4> tileOffset2{};     // xy = the same for the third tile, zw = camera
        std::array<float, 4> farLand{};         // xy = corner of the far land map, z = 1 / its width (0 = none)
        std::array<float, 4> sprayStep{};       // xy = what a place in the last region is to be moved by (m), z = length of this step (s), w = wind over the waves (m/s)
    };
    static_assert(sizeof(OceanSimConstants) == 256u);

    struct OceanSimInput
    {
        firedodo_weather::RegionSeaState sea{};
        firedodo_weather::SeaSpectrum spectrum{};
        std::array<float, 2> windDir{1.0f, 0.0f};   // unit vector, where the waves go
        float windMs = 0.0f;
        float timeSec = 0.0f;                       // the clock of the waves, starts over at 14400
        std::array<float, 2> camera{};              // in the region of the camera
        std::array<std::uint32_t, 2> regionOrigin{};// corner of that region on the grid (m)
        float waterZ = 20.0f;
        float shoreFoam = 0.0f;
        // The near and the far map of the land (firedodo_d3d12_water_grid.h): xy = corner, z = 1 / width, 0 = none
        std::array<std::array<float, 3>, 2> land{};
        bool forgetFoam = false;
    };

    // Where the foam is. Kept from one picture to the next.
    struct OceanFoamTrack
    {
        std::array<double, 2> driftM{};
        std::array<std::array<int, 2>, 2> middle{}; // texel in the middle of the near and the far map
        std::array<int, 2> streakAxis{};            // across the streaks: how many patterns fit into kOceanFoamWrapM on each axis
        float streakSeen = 0.0f;                    // 0 = there are no streaks right now, 1 = all of them
        float streakAgeSec = 0.0f;
        float sprayLeftSec = 0.0f;                  // how long there may still be spray in the air
        std::array<std::uint32_t, 2> regionOrigin{};
        float timeSec = 0.0f;
        bool valid = false;
    };

    // What the water shaders need to find the foam that the ocean pass has written.
    struct OceanFoamView
    {
        std::array<float, 4> middle{};
        std::array<float, 2> placeShift{};          // place in the foam = place in the resting water - this, up to 4000 m
        std::array<float, 4> streakAxisAndShift{};  // xy = across the streaks (patterns per metre), zw = place in the pattern - this
        float streakSeen = 0.0f;
        std::uint32_t sprayDrops = 0u;              // how many of kOceanSprayDrops may be in the air
        bool sprayInAir = false;
    };

    inline double oceanWrap(double v, double period) noexcept
    {
        const double r = std::fmod(v, period);
        return (r < 0.0) ? r + period : r;
    }

    inline float oceanOldFoamLifeSec(float windMs) noexcept
    {
        return firedodo_weather::sea_detail::mix(1.8f, 3.6f, std::clamp((windMs - 6.0f) / 12.0f, 0.0f, 1.0f));
    }

    inline std::array<int, 2> oceanStreakAxis(const std::array<float, 2>& windDir) noexcept
    {
        constexpr int along = static_cast<int>(kOceanStreakLongTimes);
        const auto whole = [](float across) noexcept {
            return along * static_cast<int>(std::lround(across * (kOceanFoamWrapM / kOceanStreakWideM / along)));
        };
        return {whole(-windDir[1]), whole(windDir[0])};
    }

    // Moves the foam maps to the camera and fills the constants for one picture.
    inline OceanSimConstants stepOceanSim(OceanFoamTrack& track, const OceanSimInput& in, OceanFoamView& outView) noexcept
    {
        using namespace firedodo_weather;
        double step = static_cast<double>(in.timeSec) - static_cast<double>(track.timeSec);
        if (step < -7200.0) step += 14400.0;
        // Time that runs backwards or leaps is somebody moving the photo timeline: that foam is not from this sea.
        const bool forget = in.forgetFoam || !track.valid || step < -1.0e-3 || step > 2.0;
        const double dt = forget ? 0.0 : std::clamp(step, 0.0, 0.25);
        const double floatMs = 0.03 * std::max(static_cast<double>(in.windMs), 0.0);
        OceanSimConstants out{};
        std::array<double, 2> place{}, shift{};
        for (std::size_t a = 0u; a < 2u; ++a)
        {
            track.driftM[a] = oceanWrap(track.driftM[a] + in.windDir[a] * floatMs * dt, kOceanFoamWrapM);
            place[a] = oceanWrap(
                static_cast<double>(in.camera[a]) + static_cast<double>(in.regionOrigin[a]) - track.driftM[a], kOceanFoamWrapM);
            shift[a] = static_cast<double>(in.camera[a]) - place[a];
            outView.placeShift[a] = static_cast<float>(oceanWrap(shift[a], kOceanFoamWrapM));
            for (std::size_t m = 0u; m < 2u; ++m)
            {
                const double texel = static_cast<double>(kOceanFoamSpanM[m]) / kOceanFoamTexels;
                const int around = static_cast<int>(kOceanFoamWrapM / texel + 0.5);
                const int middle = static_cast<int>(std::floor(place[a] / texel));
                int moved = (middle - track.middle[m][a]) % around;
                if (moved > around / 2) moved -= around;
                if (moved < -around / 2) moved += around;
                track.middle[m][a] = middle;
                out.foamShift[m * 2u + a] = moved;
                out.foamPlace[m * 2u + a] = static_cast<float>(middle * texel);
                out.foamMiddle[m * 2u + a] = static_cast<float>(static_cast<double>(in.camera[a]) + (middle * texel - place[a]));
            }
        }
        outView.middle = out.foamMiddle;

        // When the wind has turned by 15 degrees new streaks take over from the old ones, later on by 4 degrees.
        const std::array<float, 2> axis{static_cast<float>(track.streakAxis[0]), static_cast<float>(track.streakAxis[1])};
        const float beside = std::atan2(
            std::fabs(axis[0] * in.windDir[0] + axis[1] * in.windDir[1]), std::fabs(axis[1] * in.windDir[0] - axis[0] * in.windDir[1]));
        const bool withWind = beside < std::max(0.26f - 0.006f * track.streakAgeSec, 0.07f);
        track.streakSeen = forget ? 1.0f : std::clamp(track.streakSeen + static_cast<float>(dt) * (withWind ? 0.17f : -0.25f), 0.0f, 1.0f);
        track.streakAgeSec += static_cast<float>(dt);
        if (forget || (!withWind && track.streakSeen <= 0.0f))
        {
            track.streakAxis = oceanStreakAxis(in.windDir);
            track.streakAgeSec = 0.0f;
        }
        const double ax = track.streakAxis[0] / kOceanFoamWrapM, ay = track.streakAxis[1] / kOceanFoamWrapM;
        outView.streakAxisAndShift = {
            static_cast<float>(ax), static_cast<float>(ay),
            static_cast<float>(oceanWrap((shift[0] * ay - shift[1] * ax) / kOceanStreakLongTimes, 1.0)),
            static_cast<float>(oceanWrap(shift[0] * ax + shift[1] * ay, 1.0))};
        outView.streakSeen = track.streakSeen;

        outView.sprayDrops = static_cast<std::uint32_t>(std::clamp(in.sea.spray, 0.0f, 1.0f) * kOceanSprayDrops + 0.5f);
        const float sprayLeft = forget ? 0.0f : std::max(track.sprayLeftSec - static_cast<float>(dt), 0.0f);
        track.sprayLeftSec = (outView.sprayDrops > 0u) ? kOceanSprayLifeSec : sprayLeft;
        outView.sprayInAir = track.sprayLeftSec > 0.0f;
        const auto regionMoved = [&](std::size_t a) noexcept {
            return forget ? 0.0f : static_cast<float>(static_cast<double>(track.regionOrigin[a]) - static_cast<double>(in.regionOrigin[a]));
        };
        out.sprayStep = {regionMoved(0u), regionMoved(1u), static_cast<float>(dt), kOceanSprayWindShare * std::max(in.windMs, 0.0f)};
        track.regionOrigin = in.regionOrigin;
        track.timeSec = in.timeSec;
        track.valid = true;

        const float oldLife = oceanOldFoamLifeSec(in.windMs);
        const float swellC = std::cos(kSeaSwellTurnRad), swellS = std::sin(kSeaSwellTurnRad);
        out.tileM = {kSeaTileM[0], kSeaTileM[1], kSeaTileM[2], kOceanDepthM};
        out.bandEdges = kSeaBandEdges;
        out.windAndTime = {in.windDir[0], in.windDir[1], in.timeSec, in.sea.pull};
        out.swellAndHeight = {
            in.windDir[0] * swellC - in.windDir[1] * swellS, in.windDir[0] * swellS + in.windDir[1] * swellC,
            std::max(in.sea.heightM, 1.0e-3f), kSeaTroughScale};
        out.spectrum = {in.spectrum.peakOmega, in.spectrum.windGain, in.spectrum.swellOmega, in.spectrum.swellGain};
        out.breaking = {in.spectrum.breakBelow, in.spectrum.breakWidth, kOceanFoamRaggedness, in.sea.leanM};
        out.foamLife = {
            static_cast<float>(std::exp(-dt / kOceanFreshFoamLifeSec)), static_cast<float>(std::exp(-dt / oldLife)),
            kOceanFreshFoamLifeSec, oldLife};
        out.foamSpan = {kOceanFoamSpanM[0], kOceanFoamSpanM[1], forget ? 1.0f : 0.0f, std::clamp(in.shoreFoam, 0.0f, 1.5f)};
        out.waterAndLand = {in.waterZ, in.land[0][2], in.land[0][0], in.land[0][1]};
        out.farLand = {in.land[1][0], in.land[1][1], in.land[1][2], 0.0f};
        const auto tileAt = [&in](std::size_t axis, std::uint32_t tile) noexcept {
            return static_cast<float>(in.regionOrigin[axis] % tile) / static_cast<float>(tile);
        };
        out.tileOffset01 = {tileAt(0u, 184u), tileAt(1u, 184u), tileAt(0u, 47u), tileAt(1u, 47u)};
        out.tileOffset2 = {tileAt(0u, 11u), tileAt(1u, 11u), in.camera[0], in.camera[1]};
        return out;
    }
} // namespace firedodo_d3d12_cutover

#endif // FIREDODO_D3D12_WATER_OCEAN_SIM_H
