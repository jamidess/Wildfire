// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_dynamic_resolution_internal.h
 * @brief Dynamic resolution: the world is drawn smaller while the graphics card needs longer than the user wants,
 *        and larger again when there is time to spare. The interface always has the size of the window.
 *
 * Only the decisions live here, no graphics calls, so that a test can run them against a made-up graphics card.
 */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace firedodo_d3d12_dynamic_resolution
{
    struct Size
    {
        std::uint32_t w = 0u;
        std::uint32_t h = 0u;
        bool operator==(const Size&) const = default;
        double pixels() const noexcept { return static_cast<double>(w) * static_cast<double>(h); }
    };

    // One step takes 6 % off each side. The upscaler hides a single step, and it is worth 8 to 10 % of the time.
    inline constexpr double kStepRatio = 0.94;
    inline constexpr std::uint32_t kMaxSteps = 16u;

    // The sizes the world may have: step 0 is the quality the user has chosen, the last step the least the upscaler takes.
    struct Ladder
    {
        Size output{};
        std::array<Size, kMaxSteps> steps{};
        std::uint32_t last = 0u; // 0: no room, the world keeps its size
        bool operator==(const Ladder&) const = default;
        const Size& at(std::uint32_t step) const noexcept { return steps[std::min(step, last)]; }
    };

    // An even height near the wanted one, and the width that gives the world the shape of the window.
    inline Size sizeOfHeight(const Size& output, double height) noexcept
    {
        Size size{};
        size.h = std::max(64u, static_cast<std::uint32_t>(std::lround(height * 0.5)) * 2u);
        size.w = std::max(64u, static_cast<std::uint32_t>(std::lround(
            static_cast<double>(size.h) * output.w / std::max(1u, output.h) * 0.5)) * 2u);
        return size;
    }

    // A least size of 0 x 0 means that the upscaler takes only one size.
    inline Ladder makeLadder(const Size& output, const Size& top, const Size& least) noexcept
    {
        Ladder ladder{};
        ladder.output = output;
        ladder.steps[0] = top;
        if (output.w == 0u || output.h == 0u || top.w == 0u || top.h == 0u || least.w == 0u || least.h == 0u) return ladder;
        const auto tooSmall = [&](const Size& size) { return size.w < least.w || size.h < least.h; };
        for (std::uint32_t step = 1u; step < kMaxSteps; ++step)
        {
            Size size = sizeOfHeight(output, top.h * std::pow(kStepRatio, static_cast<double>(step)));
            const bool end = tooSmall(size);
            if (end)
            {
                // The last step is the least size itself, unless that is hardly smaller than the step before it.
                size = sizeOfHeight(output, least.h);
                while (tooSmall(size)) size = sizeOfHeight(output, size.h + 2.0);
                if (size.pixels() > ladder.steps[step - 1u].pixels() * 0.96) break;
            }
            ladder.steps[step] = size;
            ladder.last = step;
            if (end) break;
        }
        return ladder;
    }

    // For upscalers that take any size: half the window each way, a third when the user already draws half of it or less.
    inline Size leastOf(const Size& output, const Size& top, bool thirdAllowed) noexcept
    {
        const double share = thirdAllowed && top.h * 100.0 <= output.h * 52.0 ? 1.0 / 3.0 : 0.5;
        return {static_cast<std::uint32_t>(std::ceil(output.w * share)), static_cast<std::uint32_t>(std::ceil(output.h * share))};
    }

    // The pictures a second to aim at; 0 = not set. The viewer's older tuning of figures and view distance has a target
    // of its own: the higher one counts, so that the two never pull against each other. More than the screen shows or
    // the user's own limit lets through is of no use.
    inline double targetFps(double own, double tuning, double screen, double limit) noexcept
    {
        double fps = std::max(own, tuning);
        if (screen > 0.0) fps = std::min(fps, screen);
        if (limit > 0.0) fps = std::min(fps, limit);
        return std::max(fps, 10.0);
    }

    // Shadows, figures and uploads take the same time at any size. A step down is given less credit than it earns,
    // and a step up is taken to cost more than it does. (Path tracing Full in a room, measured: 0.68.)
    inline constexpr double kPixelShareDown = 0.65;
    inline constexpr double kPixelShareUp = 0.95;

    inline double timeAt(const Ladder& ladder, double ms, std::uint32_t from, std::uint32_t to, double share) noexcept
    {
        return ms * (1.0 - share + share * ladder.at(to).pixels() / std::max(1.0, ladder.at(from).pixels()));
    }

    class Controller
    {
    public:
        struct Frame
        {
            double now = 0.0;             // seconds
            double gpuMs = 0.0;           // of the latest picture the graphics card has finished, 0 = nothing new
            std::uint32_t gpuStep = 0u;   // the step that picture was drawn at
            double targetMs = 0.0;
        };

        // Once for every picture of the world. Returns the step for the picture that begins now.
        std::uint32_t next(const Ladder& ladder, const Frame& in) noexcept
        {
            if (!(ladder == mLadder))
            {
                mLadder = ladder;
                mUpWait = kUpWait;
                mWentUp = -1.0e9;
                change(0u, in.now);
            }
            if (in.now - mLastCall > kPause) clear(); // the window was away or a photo was taken
            mLastCall = in.now;
            if (mLadder.last == 0u || !(in.targetMs > 0.0))
            {
                if (mStep != 0u) change(0u, in.now);
                mShort = false;
                return mStep;
            }
            if (in.gpuStep == mStep && in.gpuMs > 0.0)
            {
                // The first pictures at a new size also pay for the change.
                if (mSkip > 0u) --mSkip;
                else
                {
                    mTimes[mNext] = in.gpuMs;
                    mNext = (mNext + 1u) % kKept;
                    mCount = std::min(mCount + 1u, kKept);
                }
            }
            const double since = in.now - mChanged;
            const double soon = percentile(kSoon, 0.5);
            const double steady = percentile(kSteady, 0.5);
            if (mCount >= kSteady) mShort = steady > in.targetMs && mStep < mLadder.last;
            if (mStep < mLadder.last && since >= kDownWait)
            {
                // Far too slow counts when none of the latest pictures made it: a few slow ones together are chance.
                const bool wayOver = mCount >= kSoon && soon > in.targetMs * 1.30 && percentile(kSoon, 0.0) > in.targetMs;
                const bool over = mCount >= kSteady && steady > in.targetMs * 1.02;
                if (wayOver || over)
                {
                    const double ms = wayOver ? soon : steady;
                    std::uint32_t to = mStep + 1u;
                    while (to < mLadder.last && to < mStep + kMostDown &&
                           timeAt(mLadder, ms, mStep, to, kPixelShareDown) > in.targetMs * 0.97) ++to;
                    // It went up a moment ago and that was too much: wait longer before trying again.
                    if (in.now - mWentUp < kTooEarly) mUpWait = std::min(mUpWait * 2.0, kUpWaitMost);
                    change(to, in.now);
                    mShort = to < mLadder.last;
                    return mStep;
                }
            }
            if (in.now - mWentUp > kHeld && mUpWait > kUpWait && mWentUp > -1.0e8) mUpWait = kUpWait;
            if (mStep > 0u && since >= mUpWait && mCount >= kKept)
            {
                const double calm = percentile(kKept, 0.5);
                if (percentile(kKept, 0.9) <= in.targetMs &&
                    timeAt(mLadder, calm, mStep, mStep - 1u, kPixelShareUp) <= in.targetMs * 0.96)
                {
                    const bool two = mStep > 1u &&
                        timeAt(mLadder, calm, mStep, mStep - 2u, kPixelShareUp) <= in.targetMs * 0.80;
                    mWentUp = in.now;
                    change(mStep - (two ? 2u : 1u), in.now);
                }
            }
            return mStep;
        }

        std::uint32_t step() const noexcept { return mStep; }
        const Ladder& ladder() const noexcept { return mLadder; }
        // The graphics card is too slow right now, but the world can still be drawn smaller. Others wait meanwhile.
        bool hasMoreToGive() const noexcept { return mShort; }
        double medianMs() const noexcept { return percentile(kSteady, 0.5); }

    private:
        static constexpr std::uint32_t kKept = 24u;   // pictures looked at before a step up
        static constexpr std::uint32_t kSteady = 15u; // and before a step down
        static constexpr std::uint32_t kSoon = 5u;    // when it is far too slow
        static constexpr std::uint32_t kMostDown = 3u;
        static constexpr double kDownWait = 0.20, kUpWait = 1.0, kUpWaitMost = 16.0; // seconds
        static constexpr double kTooEarly = 5.0, kHeld = 12.0, kPause = 1.5;

        void clear() noexcept
        {
            mCount = 0u;
            mNext = 0u;
        }
        void change(std::uint32_t to, double now) noexcept
        {
            mStep = to;
            mChanged = now;
            mSkip = 2u;
            mShort = false;
            clear();
        }
        // Of the latest pictures: 0.5 is the middle one, 0.9 one of the slowest.
        double percentile(std::uint32_t latest, double part) const noexcept
        {
            const std::uint32_t n = std::min(latest, mCount);
            if (n == 0u) return 0.0;
            std::array<double, kKept> sorted{};
            for (std::uint32_t i = 0u; i < n; ++i) sorted[i] = mTimes[(mNext + kKept - 1u - i) % kKept];
            std::sort(sorted.begin(), sorted.begin() + n);
            return sorted[std::min(n - 1u, static_cast<std::uint32_t>(part * n))];
        }

        Ladder mLadder{};
        std::array<double, kKept> mTimes{};
        std::uint32_t mCount = 0u, mNext = 0u, mSkip = 0u, mStep = 0u;
        double mChanged = -1.0e9, mWentUp = -1.0e9, mLastCall = -1.0e9, mUpWait = kUpWait;
        bool mShort = false;
    };

    // What the renderer remembers from one picture to the next. Three pictures are on their way at a time.
    class WorldSize
    {
    public:
        static constexpr std::uint32_t kNotOurs = 0xffffffffu; // a picture whose size somebody else has chosen

        // The size of the picture that begins now. A target of 0 means that the user has it off.
        Size choose(const Size& output, const Size& top, const Size& least, double targetMs, double now) noexcept
        {
            const bool on = targetMs > 0.0;
            const Ladder ladder = makeLadder(output, top, on && !mOneSize ? least : Size{});
            const std::uint32_t before = mController.step();
            const std::uint32_t step = mController.next(ladder, {now, mGpuMs, mGpuStep, targetMs});
            mGpuMs = 0.0;
            mStep = on ? step : kNotOurs;
            mRoom = on && ladder.last > 0u;
            mCanShrink = mController.hasMoreToGive();
            mIsShrunk = step > 0u;
            if (on && step != before) ++mChanges;
            return ladder.at(step);
        }
        // A photo has a size of its own for a moment. The start screen and a world without an upscaler have one too, and
        // then nobody may go on waiting for a change that never comes.
        void leaveAlone(bool photo) noexcept
        {
            mStep = kNotOurs;
            mRoom = false;
            if (!photo) mCanShrink = mIsShrunk = false;
        }
        // The size cannot be changed on this computer after all: from now on the world has the one the user has chosen.
        void giveUp() noexcept { mOneSize = true; mRoom = false; }

        // The graphics card is done with the picture that was drawn in this slot before.
        void finished(std::uint32_t slot, double gpuMs) noexcept
        {
            mGpuMs = gpuMs;
            mGpuStep = mSlots[slot % mSlots.size()];
        }
        void begins(std::uint32_t slot) noexcept { mSlots[slot % mSlots.size()] = mStep; }

        bool room() const noexcept { return mRoom; } // the world may change its size from one picture to the next
        // The viewer's older tuning of figures and view distance waits: before it lowers them while the world can still be
        // drawn smaller, and before it raises them until the world has the quality the user has chosen.
        bool actsFirst(bool lowering) const noexcept { return lowering ? mCanShrink : mIsShrunk; }
        std::uint64_t changes() const noexcept { return mChanges; }
        const Controller& controller() const noexcept { return mController; }

    private:
        Controller mController{};
        std::array<std::uint32_t, 3> mSlots{kNotOurs, kNotOurs, kNotOurs};
        double mGpuMs = 0.0;
        std::uint32_t mGpuStep = kNotOurs, mStep = kNotOurs;
        std::uint64_t mChanges = 0u;
        bool mRoom = false, mOneSize = false, mCanShrink = false, mIsShrunk = false;
    };
}
