// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_FRAMEGEN_SUBMISSION_H
#define FIREDODO_FRAMEGEN_SUBMISSION_H

#include <cstdint>
#include <optional>

namespace firedodo_native
{
class FrameGenPresentMeasurements
{
public:
    void resetInterval() noexcept
    {
        mAppPresentsAtSample.reset();
        mAvailable = false;
    }
    bool available() const noexcept { return mAvailable; }
    std::uint64_t presentedFrames() const noexcept { return mPresentedFrames; }

    void record(std::uint64_t appPresents, std::optional<std::uint32_t> presented,
                std::uint64_t& generatedFrames) noexcept
    {
        if (!presented)
        {
            resetInterval();
            return;
        }

        // Streamline reports all presentations since the preceding GetState call.
        // Its first sample after a reset has no matching app-present interval.
        const auto previousSample = mAppPresentsAtSample;
        mAppPresentsAtSample = appPresents;
        mAvailable = false;
        if (previousSample && appPresents > *previousSample)
        {
            const auto rendered = appPresents - *previousSample;
            if (*presented >= rendered)
            {
                mAvailable = true;
                mPresentedFrames += *presented;
                generatedFrames += *presented - rendered;
            }
        }
    }

private:
    std::optional<std::uint64_t> mAppPresentsAtSample;
    std::uint64_t mPresentedFrames = 0u;
    bool mAvailable = false;
};

template<class Options, class Runtime, class Viewport>
void disableFrameGen(Runtime& sl, const Viewport& viewport, FrameGenPresentMeasurements& measurements) noexcept
{
    if (sl.initialized && sl.dlssGActive && sl.slDLSSGSetOptions)
    {
        Options opts{};
        opts.mode = decltype(opts.mode)::eOff;
        opts.flags = decltype(opts.flags)::eRetainResourcesWhenOff;
        (void)sl.slDLSSGSetOptions(viewport, opts);
    }
    sl.dlssGActive = false;
    measurements.resetInterval();
}

template<class State, class Runtime, class Viewport, class Plan>
bool submitFrameGen(Runtime& sl, const Viewport& viewport, const Plan& plan,
                    std::uint32_t frameIndex, std::uint64_t appPresents,
                    FrameGenPresentMeasurements& measurements,
                    std::uint64_t& generatedFrames, bool& sessionFailed) noexcept
{
    using Options = decltype(plan.opts);
    using Result = decltype(sl.slDLSSGSetOptions(viewport, plan.opts));
    const auto* token = sl.ensureFrameToken(frameIndex);
    if (!token || sl.lastFrameIndex != frameIndex || !sl.slSetConstants ||
        sl.slSetConstants(plan.consts, *token, viewport) != Result::eOk)
    {
        disableFrameGen<Options>(sl, viewport, measurements);
        return false;
    }

    const bool tagged = sl.slSetTagForFrame
        ? sl.slSetTagForFrame(*token, viewport, plan.submittedTags, plan.submittedTagCount, nullptr) == Result::eOk
        : sl.slSetTag && sl.slSetTag(viewport, plan.submittedTags, plan.submittedTagCount, nullptr) == Result::eOk;
    if (!tagged)
    {
        disableFrameGen<Options>(sl, viewport, measurements);
        return false;
    }

    if (sl.slDLSSGSetOptions(viewport, plan.opts) != Result::eOk)
    {
        disableFrameGen<Options>(sl, viewport, measurements);
        sessionFailed = true;
        return false;
    }

    sessionFailed = false;
    sl.dlssGActive = true;
    std::optional<std::uint32_t> presented;
    State state{};
    if (sl.slDLSSGGetState && sl.slDLSSGGetState(viewport, state, &plan.opts) == Result::eOk)
    {
        if (state.status != decltype(state.status)::eOk)
        {
            disableFrameGen<Options>(sl, viewport, measurements);
            return false;
        }
        presented = state.numFramesActuallyPresented;
    }
    measurements.record(appPresents, presented, generatedFrames);
    return true;
}
}

#endif
