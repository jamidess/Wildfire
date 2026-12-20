// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstdint>
#include <limits>

namespace firedodo_native
{
enum class NativeOnceKind { Grass, Simple };
enum class NativeOnceResult { Inactive, Pending, Submitted, Failed };
struct RetainedOnceKey
{
    std::uint64_t requestId = 0, ownerId = 0, deviceEpoch = 0;
    NativeOnceKind kind = NativeOnceKind::Grass;
    bool valid() const noexcept
    {
        constexpr auto invalid = (std::numeric_limits<std::uint64_t>::max)();
        return requestId && requestId != invalid && ownerId && ownerId != invalid &&
            deviceEpoch && deviceEpoch != invalid &&
            (kind == NativeOnceKind::Grass || kind == NativeOnceKind::Simple);
    }
    friend bool operator==(RetainedOnceKey a, RetainedOnceKey b) noexcept
    { return a.requestId == b.requestId && a.ownerId == b.ownerId && a.deviceEpoch == b.deviceEpoch && a.kind == b.kind; }
    friend bool operator!=(RetainedOnceKey a, RetainedOnceKey b) noexcept { return !(a == b); }
};
enum class NativeOnceCheck { Ready, Inactive, InvalidRequest, WrongRequest, StaleEpoch, Expired, ReversedFrame };

// Pure request guard. Wrong callers cannot replace the owner or extend its
// initial outer deadline. Deadline remains meaningful after GPU submission;
// expiration is cancellation intent, NEVER permission to release GPU owners.
class NativeOnceClock
{
    RetainedOnceKey mKey{};
    std::uint64_t mStart = 0, mLast = 0, mDeadline = 0;
    bool mActive = false;
public:
    static constexpr std::uint64_t maxFrames = 120;
    NativeOnceCheck arm(RetainedOnceKey key, std::uint64_t start, std::uint64_t frame,
        std::uint64_t deadline) noexcept
    {
        constexpr auto invalid = (std::numeric_limits<std::uint64_t>::max)();
        if (mActive || !key.valid() || start == invalid || frame == invalid || deadline == invalid ||
            deadline <= start || deadline - start > maxFrames || frame < start || frame >= deadline)
            return NativeOnceCheck::InvalidRequest;
        mKey = key; mStart = start; mLast = frame; mDeadline = deadline; mActive = true; return NativeOnceCheck::Ready;
    }
    NativeOnceCheck inspect(RetainedOnceKey key, std::uint64_t epoch, std::uint64_t frame) const noexcept
    {
        if (!mActive) return NativeOnceCheck::Inactive;
        if (key != mKey) return NativeOnceCheck::WrongRequest;
        constexpr auto invalid = (std::numeric_limits<std::uint64_t>::max)();
        if (!epoch || epoch == invalid || epoch != mKey.deviceEpoch) return NativeOnceCheck::StaleEpoch;
        if (frame == invalid || frame < mStart || frame < mLast) return NativeOnceCheck::ReversedFrame;
        if (frame >= mDeadline) return NativeOnceCheck::Expired;
        return NativeOnceCheck::Ready;
    }
    NativeOnceCheck advance(RetainedOnceKey key, std::uint64_t epoch, std::uint64_t frame) noexcept
    {
        const auto checked = inspect(key, epoch, frame);
        if (checked == NativeOnceCheck::Ready) mLast = frame;
        return checked;
    }
    RetainedOnceKey key() const noexcept { return mKey; }
    std::uint64_t start() const noexcept { return mStart; }
    std::uint64_t lastFrame() const noexcept { return mLast; }
    std::uint64_t deadline() const noexcept { return mDeadline; }
};
}
