// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)

// Roofs further away than the fine map around the camera reaches (32 m). Only the light under the clouds asks for them:
// a room 50 m away is as dark as the same room nearby, and does not get darker as one walks up to it.
//
// The map holds heights in the region, half a metre apart, for the 4 x 4 squares of 64 m around the camera. A place
// always has the same spot in it, and the spots start over every 256 m, as regions do, so nothing has to move when the
// camera does or when it crosses a region border. One square at a time is drawn from above. What is out of view then is
// kept from before (CSWeatherRoofsAround).
//
// Nothing here needs the viewer or the graphics card, so the tests run exactly what the client runs.

#ifndef FIREDODO_WEATHER_ROOFS_H
#define FIREDODO_WEATHER_ROOFS_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace firedodo_weather
{
    constexpr int kRoofSquareM = 64;
    constexpr int kRoofSquareTexels = 128;
    constexpr int kRoofsAroundTexels = 4 * kRoofSquareTexels;

    struct RoofSquare
    {
        int slot = -1;              // its spot in the map, 0..15. -1: there is nothing to draw
        std::array<int, 2> place{}; // which square of the region it is, counted from the south-west corner
        bool isNew = false;         // the spot holds another square now, one 256 m away or none at all

        std::array<float, 2> cornerM() const noexcept
        {
            return {static_cast<float>(place[0] * kRoofSquareM), static_cast<float>(place[1] * kRoofSquareM)};
        }
        std::array<int, 2> cornerTexel() const noexcept
        {
            return {(slot & 3) * kRoofSquareTexels, (slot >> 2) * kRoofSquareTexels};
        }
    };

    class RoofsAround
    {
    public:
        // The square to draw now: one that is missing, else the next in turn when there is time for that. The squares
        // reach at least 96 m from the camera to every side.
        RoofSquare due(float cameraX, float cameraY, bool haveTime) const noexcept
        {
            const int firstX = static_cast<int>(std::floor((cameraX - 96.0f) / static_cast<float>(kRoofSquareM)));
            const int firstY = static_cast<int>(std::floor((cameraY - 96.0f) / static_cast<float>(kRoofSquareM)));
            RoofSquare inTurn;
            for (int k = 0; k < 16; ++k)
            {
                const int slot = (mNext + k) & 15;
                RoofSquare square;
                square.slot = slot;
                square.place = {firstX + (((slot & 3) - firstX) & 3), firstY + (((slot >> 2) - firstY) & 3)};
                square.isNew = ((mHave >> slot) & 1u) == 0u || mPlace[static_cast<std::size_t>(slot)] != square.place;
                if (square.isNew)
                {
                    return square;
                }
                if (k == 0 && haveTime)
                {
                    inTurn = square;
                }
            }
            return inTurn;
        }

        void drawn(const RoofSquare& square) noexcept
        {
            mPlace[static_cast<std::size_t>(square.slot)] = square.place;
            mHave |= 1u << square.slot;
            mNext = (square.slot + 1) & 15;
        }

        // Every spot has been drawn since the last clear()
        bool complete() const noexcept { return mHave == 0xFFFFu; }

        void clear() noexcept { *this = RoofsAround{}; }

        // Places are counted from another region now, this far away [m]
        void moveRegion(float shiftX, float shiftY) noexcept
        {
            for (auto& place : mPlace)
            {
                place[0] -= static_cast<int>(std::lround(shiftX / static_cast<float>(kRoofSquareM)));
                place[1] -= static_cast<int>(std::lround(shiftY / static_cast<float>(kRoofSquareM)));
            }
        }

    private:
        std::array<std::array<int, 2>, 16> mPlace{};
        unsigned mHave = 0u; // a bit for each spot
        int mNext = 0;
    };

    // Whether something belongs in the map of the roofs nearby also when it is out of view. Else it rains indoors, and the
    // light of the clouds gets in, until one has looked up. It has to be wide enough for a roof and near, over the camera.
    // low and high: the corners of its box. All three places are x, y and z.
    inline bool isRoofOverhead(const float* low, const float* high, const float* camera) noexcept
    {
        const auto away = [&](int axis) noexcept {
            return std::max({low[axis] - camera[axis], camera[axis] - high[axis], 0.0f});
        };
        return high[0] - low[0] >= 1.5f && high[1] - low[1] >= 1.5f &&
            away(0) * away(0) + away(1) * away(1) <= 24.0f * 24.0f &&
            high[2] >= camera[2] && low[2] <= camera[2] + 60.0f;
    }

    // The matrix (row by row) of a picture from straight above, with north up. Its middle and its top are counted from
    // where the vertices are counted from. The depth is 0 at the top and 1 rangeM below it.
    inline std::array<float, 16> seenFromAbove(
        float middleX, float middleY, float topZ, float halfSpanM, float rangeM) noexcept
    {
        const float across = 1.0f / halfSpanM;
        const float down = 1.0f / rangeM;
        return {across, 0.0f, 0.0f, -middleX * across,
                0.0f, across, 0.0f, -middleY * across,
                0.0f, 0.0f, -down, topZ * down,
                0.0f, 0.0f, 0.0f, 1.0f};
    }
}

#endif // FIREDODO_WEATHER_ROOFS_H
