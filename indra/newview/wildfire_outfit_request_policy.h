// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_outfit_request_policy.h
 * @brief When to ask a simulator to go through the avatars once more, because some of them lack their outfit.
 *
 * On arrival a simulator goes through the avatars in line and sends what they wear: those in the picture first, the
 * nearest before the others. In a full club it stops after about sixty of them, in the middle of somebody's outfit if
 * need be, and never goes on. The rest stay in the plain body for the whole visit, also when the camera comes close.
 * It is the number that counts, not the distance: with 51 avatars even those 108 m away got their outfits.
 *
 * The one thing that helps is to have it begin again (HTTP DELETE on the region's "InterestList") while the camera is
 * with those who lack something, because then they are first in line. One club, 15 visits in December 2026:
 * - begun again: 169 of 484 avatars got their outfits later, 154 of them with the camera within 14 m,
 * - never begun again: 1 of 86, although 58 of them were seen from within 14 m.
 * The outfits then come from the camera outwards: after 6 s at 4 m, after 15 s at 7 m, after 28 s at 11 m.
 *
 * Asking at the wrong time does harm, because the simulator drops the rest of the line. Rounds 40-44 asked by the clock,
 * 38 s after arrival, and each request was sent six times over (see LLViewerRegion::requestDelCapability). The line was
 * never finished, and half the club stayed undressed. So we ask only for those the simulator has already passed over.
 *
 * No viewer code in here, so that test_wildfire_outfit_requests.py can run it.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace wildfire_outfit_requests
{
    inline constexpr double kWithoutNewPieceSec = 25.0; // before somebody counts as passed over and not just as late
    inline constexpr double kStoppedSec = 10.0;         // nobody has got anything: the simulator is not sending any more
    inline constexpr double kLookedAtSec = 2.0;         // the camera is staying and not just passing by
    inline constexpr std::size_t kSurePlaces = 40u;     // so many are sure to get their turn (about sixty do)
    inline constexpr double kWholeLineSec = 55.0;       // to go through the whole line takes 38 to 54 s
    inline constexpr double kAllServedSec = 20.0;       // between two requests, even when the first is done sooner
    inline constexpr std::uint32_t kTries = 2u;         // for each avatar
    inline constexpr std::uint32_t kInVain = 3u;        // so many requests in a row that dressed nobody ...
    inline constexpr double kPauseSec = 600.0;          // ... and we leave the simulator alone for a while

    // Another avatar in the region, as it is right now.
    struct Avatar
    {
        std::uint64_t key = 0u;       // from its id
        float meters = 0.f;           // from the camera
        bool inPicture = false;
        std::uint32_t announced = 0u; // pieces in the simulator's list of what it wears
        std::uint32_t missing = 0u;   // of these, never sent to us
        double waitedSec = 0.0;       // since a piece came, or the list changed

        bool dressed() const noexcept { return announced > 0u && missing == 0u; }
    };

    // Whether an avatar at (x, y, z) from the camera is in the picture, or nearly. forward has length 1; heightAngle is
    // the picture's in radians and aspect its width through its height.
    inline bool inPicture(float x, float y, float z, const float (&forward)[3], float heightAngle, float aspect) noexcept
    {
        const float meters = std::sqrt(x * x + y * y + z * z);
        if (meters < 1.f) return true;
        const float corner = std::atan(std::tan(heightAngle * 0.5f) * std::sqrt(1.f + aspect * aspect));
        const float off = std::acos(std::clamp((x * forward[0] + y * forward[1] + z * forward[2]) / meters, -1.f, 1.f));
        return off <= corner + std::atan(1.f / meters);
    }

    enum class Answer : std::uint8_t
    {
        Nothing,
        AskNow,  // lastAsked() holds those it is for
        LastDone // lastAsked() tells who got something: everybody, or the simulator has had time for the whole line
    };

    // One region, for as long as there are avatars in it.
    class Visit
    {
    public:
        // Somebody the last request was made for.
        struct Asked
        {
            std::uint64_t key = 0u;
            std::size_t place = 0u; // in line, from 1
            float meters = 0.f;
            std::uint32_t missing = 0u;
            double servedSec = -1.0; // after the request; -1 = not yet
            bool gone = false;       // left the region
        };

        // Call about once a second with every other avatar in the region.
        Answer look(double nowSec, std::vector<Avatar>& avatars)
        {
            // The simulator's own order, as far as we know it.
            std::sort(avatars.begin(), avatars.end(), [](const Avatar& a, const Avatar& b) {
                return a.inPicture != b.inPicture ? a.inPicture : a.meters < b.meters;
            });
            noteServed(nowSec, avatars);
            if (mWaiting && (allServed() || nowSec - mAskedSec >= kWholeLineSec))
            {
                mWaiting = false;
                if (served() > 0u) mInVain = 0u;
                else if (!allServed()) ++mInVain; // somebody is still here and has not got anything
                return Answer::LastDone;
            }

            // The simulator has come past as many places as it has dressed avatars, however fast it is. Those further
            // back may still get their turn, unless it has stopped.
            const auto dressed = static_cast<std::size_t>(
                std::count_if(avatars.begin(), avatars.end(), [](const Avatar& a) { return a.dressed(); }));
            const bool stopped =
                std::all_of(avatars.begin(), avatars.end(), [](const Avatar& a) { return a.waitedSec >= kStoppedSec; });
            const std::size_t places = std::min({avatars.size(), kSurePlaces, stopped ? kSurePlaces : dressed});
            std::vector<Asked> wanted;
            for (std::size_t i = 0u; i < places && avatars[i].inPicture; ++i)
            {
                const Avatar& a = avatars[i];
                if (a.missing == 0u || a.waitedSec < kWithoutNewPieceSec) continue;
                const auto tries = mTries.find(a.key);
                if (tries != mTries.end() && tries->second >= kTries) continue;
                wanted.push_back({a.key, i + 1u, a.meters, a.missing});
            }
            if (wanted.empty())
            {
                mWantedSinceSec = -1.0;
                return Answer::Nothing;
            }
            if (mWantedSinceSec < 0.0) mWantedSinceSec = nowSec;
            if (nowSec - mWantedSinceSec < kLookedAtSec) return Answer::Nothing;
            if (mWaiting || (mRequests > 0u && nowSec - mAskedSec < gapSec())) return Answer::Nothing;

            for (const Asked& a : wanted) ++mTries[a.key];
            mAsked = std::move(wanted);
            mAskedSec = nowSec;
            mWantedSinceSec = -1.0;
            mWaiting = true;
            ++mRequests;
            return Answer::AskNow;
        }

        const std::vector<Asked>& lastAsked() const noexcept { return mAsked; }
        std::uint32_t requests() const noexcept { return mRequests; }
        std::size_t served() const noexcept
        {
            return static_cast<std::size_t>(
                std::count_if(mAsked.begin(), mAsked.end(), [](const Asked& a) { return a.servedSec >= 0.0; }));
        }

    private:
        bool allServed() const noexcept
        {
            return std::all_of(mAsked.begin(), mAsked.end(), [](const Asked& a) { return a.gone || a.servedSec >= 0.0; });
        }

        double gapSec() const noexcept { return mInVain >= kInVain ? kPauseSec : kAllServedSec; }

        void noteServed(double nowSec, const std::vector<Avatar>& avatars)
        {
            for (Asked& asked : mAsked)
            {
                if (asked.servedSec >= 0.0) continue;
                const auto now = std::find_if(avatars.begin(), avatars.end(), [&](const Avatar& a) { return a.key == asked.key; });
                asked.gone = now == avatars.end();
                if (!asked.gone && now->dressed()) asked.servedSec = nowSec - mAskedSec;
            }
        }

        double mWantedSinceSec = -1.0;
        double mAskedSec = 0.0;
        std::uint32_t mRequests = 0u;
        std::uint32_t mInVain = 0u;
        bool mWaiting = false; // for the last request to be carried out
        std::vector<Asked> mAsked;
        std::unordered_map<std::uint64_t, std::uint32_t> mTries;
    };
}
