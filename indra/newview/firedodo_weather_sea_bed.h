// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)

// The bed of the sea where it is made of things: a beach of mesh, a harbour, a reef, the floor of a boat house. The
// ground of the region says nothing about them. Waves that do not know them dig their troughs into the sand of such a
// beach, and there is no water to be seen there. Many of these beaches fade out into the sea with a texture that lets one
// see through more and more: they count from where they hide the water, or, above it, from where they hide the waves.
//
// The map holds a height for every metre, for the 8 x 8 squares of 128 m around the camera: that is as far as the waves
// go. A place always has the same spot in it, and the spots start over every 1024 m, counted over the whole grid of
// regions. So nothing has to move when the camera does or when it crosses a region border. One square for each picture
// is drawn from straight above (CSSeaBedSquare), and then the ground is raised to the things (CSSeaLand).
//
// Nothing here needs the viewer or the graphics card, so the tests run exactly what the client runs.

#ifndef FIREDODO_WEATHER_SEA_BED_H
#define FIREDODO_WEATHER_SEA_BED_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace firedodo_weather
{
    constexpr int kSeaBedSquareM = 128;
    constexpr int kSeaBedM = 8 * kSeaBedSquareM;
    // The picture of a square reaches 2 m further to every side: what is narrow is found by looking at what is around it.
    constexpr int kSeaBedPictureM = kSeaBedSquareM + 4;

    // What is seen from above begins here, counted from the resting water (m). A bridge, a roof or the crown of a tree
    // does not stop the waves, a beach and a low quay do. It ends where no wave feels the bed.
    constexpr float kSeaBedTopM = 2.0f;
    constexpr float kSeaBedRangeM = 8.0f;

    struct SeaBedSquare
    {
        int slot = -1;              // its spot in the map, 0..63. -1: there is nothing to draw
        std::array<int, 2> place{}; // which square it is, counted over the whole grid of regions
        bool isNew = false;         // nobody has looked at this place yet
        bool holdsThings = false;   // there are heights of it in the map

        // Its south-west corner in the map
        std::array<int, 2> cornerInMap() const noexcept
        {
            return {(slot & 7) * kSeaBedSquareM, (slot >> 3) * kSeaBedSquareM};
        }
    };

    class SeaBedAround
    {
    public:
        // The south-western of the squares around the camera. They reach at least 448 m from it to every side.
        static std::array<int, 2> firstPlace(double cameraX, double cameraY) noexcept
        {
            const auto at = [](double camera) noexcept {
                return static_cast<int>(std::floor((camera - 448.0) / static_cast<double>(kSeaBedSquareM)));
            };
            return {at(cameraX), at(cameraY)};
        }

        // The square to draw now. Only things in view are there to be drawn, so what cannot be seen has to wait. First come
        // the places that nobody has looked at, then those that have waited the longest: twice as far away, twice as long.
        template <class IsSeen>
        SeaBedSquare due(double cameraX, double cameraY, std::uint64_t now, const IsSeen& isSeen) const noexcept
        {
            const std::array<int, 2> first = firstPlace(cameraX, cameraY);
            SeaBedSquare best;
            double bestHurry = 0.0;
            for (int slot = 0; slot < 64; ++slot)
            {
                const SeaBedSquare square = squareAt(slot, first);
                const double dx = (square.place[0] + 0.5) * kSeaBedSquareM - cameraX;
                const double dy = (square.place[1] + 0.5) * kSeaBedSquareM - cameraY;
                const std::uint64_t drawnAt = mSpots[static_cast<std::size_t>(slot)].drawnAt;
                const double waited = square.isNew ? 1.0e12 : static_cast<double>(now - drawnAt);
                const double hurry = waited / (64.0 + std::sqrt(dx * dx + dy * dy));
                if (hurry > bestHurry && isSeen(square.place))
                {
                    best = square;
                    bestHurry = hurry;
                }
            }
            return best;
        }

        // anyThing: there was something to draw in it
        void drawn(const SeaBedSquare& square, std::uint64_t now, bool anyThing) noexcept
        {
            mSpots[static_cast<std::size_t>(square.slot)] = {square.place, now, true, anyThing || square.holdsThings};
        }

        // A bit for each spot that holds heights of the place that lies there now. The others say nothing.
        std::uint64_t holding(double cameraX, double cameraY) const noexcept
        {
            const std::array<int, 2> first = firstPlace(cameraX, cameraY);
            std::uint64_t bits = 0u;
            for (int slot = 0; slot < 64; ++slot)
            {
                bits |= static_cast<std::uint64_t>(squareAt(slot, first).holdsThings ? 1u : 0u) << slot;
            }
            return bits;
        }

        void clear() noexcept { *this = SeaBedAround{}; }

    private:
        struct Spot
        {
            std::array<int, 2> place{};
            std::uint64_t drawnAt = 0u; // the number of that picture
            bool lookedAt = false;
            bool holdsThings = false;
        };

        SeaBedSquare squareAt(int slot, const std::array<int, 2>& first) const noexcept
        {
            const Spot& spot = mSpots[static_cast<std::size_t>(slot)];
            SeaBedSquare square;
            square.slot = slot;
            square.place = {first[0] + (((slot & 7) - first[0]) & 7), first[1] + (((slot >> 3) - first[1]) & 7)};
            square.isNew = !spot.lookedAt || spot.place != square.place;
            square.holdsThings = !square.isNew && spot.holdsThings;
            return square;
        }

        std::array<Spot, 64> mSpots{};
    };

    // Whether something can stop the waves by its size and height. What is narrower than 3 m does not: waves go around
    // posts and under a footbridge, and CSSeaBedSquare takes away what else is narrow. half: half its width, depth and
    // height. fromWater: how high its middle lies above the resting water (m).
    inline bool canStopWaves(const std::array<float, 3>& half, float fromWater) noexcept
    {
        return std::min(half[0], half[1]) >= 1.4f && fromWater - half[2] < kSeaBedTopM &&
            fromWater + half[2] > kSeaBedTopM - kSeaBedRangeM;
    }

    // Whether any part of a box can be in the picture. matrix: row by row, for places counted from the camera.
    inline bool isBoxInPicture(
        const std::array<float, 16>& matrix, const std::array<float, 3>& low, const std::array<float, 3>& high) noexcept
    {
        unsigned outside = 31u; // to the left, to the right, below, above and behind
        for (unsigned corner = 0u; corner < 8u; ++corner)
        {
            const std::array<float, 3> at = {
                (corner & 1u) ? high[0] : low[0], (corner & 2u) ? high[1] : low[1], (corner & 4u) ? high[2] : low[2]};
            const auto row = [&](std::size_t r) noexcept {
                return matrix[4u * r] * at[0] + matrix[4u * r + 1u] * at[1] + matrix[4u * r + 2u] * at[2] + matrix[4u * r + 3u];
            };
            const float x = row(0u), y = row(1u), w = row(3u);
            outside &= (x < -w ? 1u : 0u) | (x > w ? 2u : 0u) | (y < -w ? 4u : 0u) | (y > w ? 8u : 0u) | (w <= 0.0f ? 16u : 0u);
        }
        return outside == 0u;
    }
}

#endif // FIREDODO_WEATHER_SEA_BED_H
