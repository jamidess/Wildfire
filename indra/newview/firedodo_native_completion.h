// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable completion evidence. This contract owns no GPU objects and performs
// no waits. Its owner must supply observations from the exact registered fence.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
inline constexpr std::uint64_t completionInvalidValue =
    std::numeric_limits<std::uint64_t>::max();

enum class QueueKind : std::uint8_t { Copy, Direct, Compute };

struct TimelineKey
{
    std::uint64_t deviceEpoch = 0;
    std::uint64_t identity = 0;
    QueueKind kind = QueueKind::Copy;

    bool valid() const noexcept
    {
        return deviceEpoch && deviceEpoch != completionInvalidValue &&
            identity && identity != completionInvalidValue &&
            static_cast<unsigned>(kind) <= static_cast<unsigned>(QueueKind::Compute);
    }
    bool operator==(const TimelineKey& other) const noexcept
    {
        return deviceEpoch == other.deviceEpoch && identity == other.identity && kind == other.kind;
    }
    bool operator!=(const TimelineKey& other) const noexcept { return !(*this == other); }
};

struct CompletionPoint
{
    TimelineKey timeline{};
    std::uint64_t value = 0;

    bool valid() const noexcept
    {
        return timeline.valid() && value && value != completionInvalidValue;
    }
};

enum class CompletionCheck
{
    Ready, InvalidArgument, EpochMismatch, IdentityConflict, UnknownTimeline,
    CapacityExceeded, SubmissionRegression, ObservationRegression, BeyondSubmitted, Poisoned
};

enum class CompletionStatus { Complete, Pending, Invalid, Poisoned };

// A conjunction of requirements, not an interchangeable scalar fence value.
// Identity is unique within an epoch; reusing it for a different queue kind is
// rejected. Only two requirements on the exact same timeline may be coalesced.
class CompletionSet
{
public:
    static constexpr std::size_t capacity = 8;

    std::size_t size() const noexcept { return mSize; }
    bool empty() const noexcept { return mSize == 0; }
    const CompletionPoint* point(std::size_t index) const noexcept
    {
        return index < mSize ? &mPoints[index] : nullptr;
    }

    CompletionCheck add(CompletionPoint required) noexcept
    {
        if (!required.valid()) return CompletionCheck::InvalidArgument;
        if (mSize && required.timeline.deviceEpoch != mPoints[0].timeline.deviceEpoch)
            return CompletionCheck::EpochMismatch;
        for (std::size_t i = 0; i < mSize; ++i)
        {
            auto& current = mPoints[i];
            if (current.timeline == required.timeline)
            {
                if (required.value > current.value) current.value = required.value;
                return CompletionCheck::Ready;
            }
            if (current.timeline.identity == required.timeline.identity)
                return CompletionCheck::IdentityConflict;
        }
        if (mSize == capacity) return CompletionCheck::CapacityExceeded;
        mPoints[mSize++] = required;
        return CompletionCheck::Ready;
    }

    // Failure leaves this set unchanged, including existing coalesced values.
    CompletionCheck merge(const CompletionSet& other) noexcept
    {
        CompletionSet candidate = *this;
        for (std::size_t i = 0; i < other.mSize; ++i)
        {
            const auto result = candidate.add(other.mPoints[i]);
            if (result != CompletionCheck::Ready) return result;
        }
        *this = candidate;
        return CompletionCheck::Ready;
    }

private:
    std::array<CompletionPoint, capacity> mPoints{};
    std::size_t mSize = 0;
};

// One immutable device epoch. Create a new owner for a new epoch; never reset
// poison to turn uncertain old work into permission to release its resources.
// Rejected observations do not advance any watermark. Previously accepted
// evidence remains valid unless poison() invalidates the entire owner.
class CompletionProgress
{
public:
    static constexpr std::size_t capacity = CompletionSet::capacity;

    explicit CompletionProgress(std::uint64_t deviceEpoch) noexcept
        : mDeviceEpoch(deviceEpoch),
          mPoisoned(!deviceEpoch || deviceEpoch == completionInvalidValue) {}
    CompletionProgress(const CompletionProgress&) = delete;
    CompletionProgress& operator=(const CompletionProgress&) = delete;

    std::uint64_t deviceEpoch() const noexcept { return mDeviceEpoch; }
    std::size_t size() const noexcept { return mSize; }
    bool poisoned() const noexcept { return mPoisoned; }
    void poison() noexcept { mPoisoned = true; }

    CompletionCheck registerTimeline(TimelineKey timeline) noexcept
    {
        const auto context = validateContext(timeline);
        if (context != CompletionCheck::Ready) return context;
        for (std::size_t i = 0; i < mSize; ++i)
        {
            if (mTimelines[i].key == timeline) return CompletionCheck::Ready;
            if (mTimelines[i].key.identity == timeline.identity)
                return CompletionCheck::IdentityConflict;
        }
        if (mSize == capacity) return CompletionCheck::CapacityExceeded;
        mTimelines[mSize++] = {timeline, 0, 0};
        return CompletionCheck::Ready;
    }

    // Record only a real submission/signal reservation belonging to this
    // timeline. If execution or signaling becomes uncertain, poison the owner.
    CompletionCheck recordSubmission(CompletionPoint submitted) noexcept
    {
        const auto context = validateContext(submitted.timeline);
        if (context != CompletionCheck::Ready) return context;
        if (!submitted.valid()) return CompletionCheck::InvalidArgument;
        auto* timeline = find(submitted.timeline);
        if (!timeline) return CompletionCheck::UnknownTimeline;
        if (submitted.value <= timeline->submitted) return CompletionCheck::SubmissionRegression;
        timeline->submitted = submitted.value;
        return CompletionCheck::Ready;
    }

    // Zero is a valid initial completed watermark, but cannot be a required or
    // submitted point. UINT64_MAX is device-removed evidence, never completion.
    CompletionCheck observe(TimelineKey key, std::uint64_t completed) noexcept
    {
        const auto context = validateContext(key);
        if (context != CompletionCheck::Ready) return context;
        auto* timeline = find(key);
        if (!timeline) return CompletionCheck::UnknownTimeline;
        if (completed == completionInvalidValue)
        {
            poison();
            return CompletionCheck::Poisoned;
        }
        if (completed < timeline->completed) return CompletionCheck::ObservationRegression;
        if (completed > timeline->submitted) return CompletionCheck::BeyondSubmitted;
        timeline->completed = completed;
        return CompletionCheck::Ready;
    }

    CompletionCheck inspect(TimelineKey key, std::uint64_t& submitted,
        std::uint64_t& completed) const noexcept
    {
        submitted = completed = 0;
        const auto context = validateContext(key);
        if (context != CompletionCheck::Ready) return context;
        const auto* timeline = find(key);
        if (!timeline) return CompletionCheck::UnknownTimeline;
        submitted = timeline->submitted;
        completed = timeline->completed;
        return CompletionCheck::Ready;
    }

    CompletionStatus status(const CompletionSet& required) const noexcept
    {
        if (mPoisoned) return CompletionStatus::Poisoned;
        bool pending = false;
        for (std::size_t i = 0; i < required.size(); ++i)
        {
            const auto& point = *required.point(i);
            if (!point.valid() || point.timeline.deviceEpoch != mDeviceEpoch)
                return CompletionStatus::Invalid;
            const auto* timeline = find(point.timeline);
            if (!timeline || point.value > timeline->submitted) return CompletionStatus::Invalid;
            if (point.value > timeline->completed) pending = true;
        }
        // An empty set explicitly means no GPU dependencies, not unknown work.
        return pending ? CompletionStatus::Pending : CompletionStatus::Complete;
    }

    bool isComplete(const CompletionSet& required) const noexcept
    {
        return status(required) == CompletionStatus::Complete;
    }

private:
    struct TimelineProgress
    {
        TimelineKey key{};
        std::uint64_t submitted = 0;
        std::uint64_t completed = 0;
    };

    CompletionCheck validateContext(TimelineKey key) const noexcept
    {
        if (mPoisoned) return CompletionCheck::Poisoned;
        if (!key.valid()) return CompletionCheck::InvalidArgument;
        if (key.deviceEpoch != mDeviceEpoch) return CompletionCheck::EpochMismatch;
        return CompletionCheck::Ready;
    }
    const TimelineProgress* find(TimelineKey key) const noexcept
    {
        for (std::size_t i = 0; i < mSize; ++i)
            if (mTimelines[i].key == key) return &mTimelines[i];
        return nullptr;
    }
    TimelineProgress* find(TimelineKey key) noexcept
    {
        return const_cast<TimelineProgress*>(static_cast<const CompletionProgress*>(this)->find(key));
    }

    const std::uint64_t mDeviceEpoch;
    std::array<TimelineProgress, capacity> mTimelines{};
    std::size_t mSize = 0;
    bool mPoisoned = false;
};
}
