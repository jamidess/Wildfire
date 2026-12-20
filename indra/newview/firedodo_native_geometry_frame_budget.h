// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable admission metadata only. This policy proves no GPU completion.
// Keep exactly one instance in each cache installation, bind it once, and
// consume BEFORE attempting work. There is intentionally no refund/reset API.
#pragma once
#include <cstdint>
#include <limits>

namespace firedodo_native
{
enum class GeometryFrameBudgetCheck { Ready, PollOnly, InvalidIdentity, NotConfigured };

struct GeometryFrameBudgetPermit
{
    bool admissionAllowed = false;
    std::uint32_t frame = 0;
    unsigned maximumJobs = 0;
    std::uint64_t maximumPayloadBytes = 0;
};

class GeometryFrameBudget
{
    std::uint64_t mEpoch = 0, mInstallationUid = 0;
    std::uint32_t mLastFrame = 0;
    bool mConfigured = false, mHasFrame = false;

    static bool validIdentity(std::uint64_t value) noexcept
    { return value && value != (std::numeric_limits<std::uint64_t>::max)(); }
public:
    GeometryFrameBudgetCheck configure(std::uint64_t epoch, std::uint64_t installationUid) noexcept
    {
        // Rebinding could restore already consumed quota in the same cache.
        if (mConfigured || !validIdentity(epoch) || !validIdentity(installationUid))
            return GeometryFrameBudgetCheck::InvalidIdentity;
        mEpoch = epoch; mInstallationUid = installationUid; mConfigured = true;
        return GeometryFrameBudgetCheck::Ready;
    }

    GeometryFrameBudgetCheck consume(std::uint64_t epoch, std::uint64_t installationUid,
        std::uint32_t rawFrame, unsigned maximumJobs, std::uint64_t maximumPayloadBytes,
        GeometryFrameBudgetPermit& output) noexcept
    {
        output = {}; output.frame = rawFrame;
        if (!mConfigured) return GeometryFrameBudgetCheck::NotConfigured;
        if (!validIdentity(epoch) || !validIdentity(installationUid) ||
            epoch != mEpoch || installationUid != mInstallationUid)
            return GeometryFrameBudgetCheck::InvalidIdentity;
        // LLFrameTimer supplies a raw U32. UINT32_MAX is an ordinary frame;
        // forward modulo distance includes MAX -> 0, excludes half-range ties.
        const auto delta = static_cast<std::uint32_t>(rawFrame - mLastFrame);
        if (mHasFrame && (!delta || delta >= 0x80000000u))
            return GeometryFrameBudgetCheck::PollOnly;
        mLastFrame = rawFrame; mHasFrame = true;
        // A deliberately passive first call also consumes this frame. A later
        // larger cap, ordinary OOM or failed pump must not restore its quota.
        if (!maximumJobs || !maximumPayloadBytes) return GeometryFrameBudgetCheck::PollOnly;
        output.admissionAllowed = true; output.maximumJobs = maximumJobs;
        output.maximumPayloadBytes = maximumPayloadBytes;
        return GeometryFrameBudgetCheck::Ready;
    }

    bool configured() const noexcept { return mConfigured; }
    std::uint64_t epoch() const noexcept { return mEpoch; }
    std::uint64_t installationUid() const noexcept { return mInstallationUid; }
    bool hasFrame() const noexcept { return mHasFrame; }
    std::uint32_t lastFrame() const noexcept { return mLastFrame; }
};
}
