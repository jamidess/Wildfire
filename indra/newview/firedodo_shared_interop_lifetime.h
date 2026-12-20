// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Allocation-free ownership policy for one shared GL/D3D12 resource generation.
// Queued ownership return permits reuse; it is never CPU retirement evidence.
#pragma once

#include <cstdint>
#include <limits>
#include <utility>

namespace firedodo_bridge
{
enum class SharedInteropRetireResult
{
    Success,
    Pending,
    Failed,
    DeviceRemoved,
    Unknown
};

inline SharedInteropRetireResult sharedInteropFenceCompletion(
    std::uint64_t completed, std::uint64_t target)
{
    constexpr auto maximum = (std::numeric_limits<std::uint64_t>::max)();
    if (completed == maximum) return SharedInteropRetireResult::DeviceRemoved;
    if (!target || target == maximum) return SharedInteropRetireResult::Unknown;
    return completed >= target ? SharedInteropRetireResult::Success
                               : SharedInteropRetireResult::Pending;
}

// Reserve monotonically even on an enqueue failure. Only an accepted signal
// publishes retirement evidence; never reuse a rejected value or reserve MAX.
template<typename Signal>
bool signalSharedInteropFenceValue(std::uint64_t& sequence,
                                  std::uint64_t& accepted, Signal&& signal)
{
    constexpr auto maximum = (std::numeric_limits<std::uint64_t>::max)();
    if (&sequence == &accepted || accepted > sequence || sequence >= maximum - 1)
        return false;
    const auto value = ++sequence;
    if (!static_cast<bool>(std::forward<Signal>(signal)(value))) return false;
    accepted = value;
    return true;
}

class SharedInteropUse;

class SharedInteropLifetime
{
public:
    SharedInteropLifetime() = default;
    SharedInteropLifetime(const SharedInteropLifetime&) = delete;
    SharedInteropLifetime& operator=(const SharedInteropLifetime&) = delete;

    bool canUse() const { return allowsCommands() && !mActive; }
    // Existing helpers may issue commands inside the caller's active scope.
    bool allowsCommands() const { return !mPoisoned && !mRetiring; }
    bool poisoned() const { return mPoisoned; }
    bool retiring() const { return mRetiring; }
    bool active() const { return mActive; }
    bool needsGLRetirement() const { return !mGLRetired; }
    bool needsD3DRetirement() const { return !mD3DRetired; }

    // Call before the external API, including calls whose enqueue outcome may
    // become unknown. Failed calls cannot manufacture a completion proof.
    bool markGLUse()
    {
        if (!allowsCommands()) return false;
        mGLRetired = false;
        return true;
    }

    bool markD3DUse()
    {
        if (!allowsCommands()) return false;
        mD3DRetired = false;
        return true;
    }

    void poison() { mPoisoned = true; }

    // Closing is sticky across every failed/pending retirement attempt.
    // An active producer must unwind before any completion callbacks run.
    bool beginRetirement()
    {
        mRetiring = true;
        return !mActive;
    }

    bool canRelease() const
    {
        return mRetiring && !mActive && mGLRetired && mD3DRetired;
    }

    // The caller must have actually released the generation's owners first.
    // This does not reset any imported fence's monotonically reserved value.
    bool resetAfterRelease()
    {
        if (!canRelease()) return false;
        mPoisoned = mRetiring = false;
        return true;
    }

private:
    friend class SharedInteropUse;
    template<typename D3D, typename GL>
    friend SharedInteropRetireResult retireSharedInterop(
        SharedInteropLifetime&, D3D&&, GL&&);

    bool beginUse()
    {
        if (!canUse()) return false;
        mActive = true;
        return true;
    }

    bool completeUse()
    {
        if (!mActive || !allowsCommands()) return false;
        mActive = false;
        // Preserve both dirty flags: a queued GL wait is not CPU completion.
        return true;
    }

    void abandonUse()
    {
        mPoisoned = true;
        mActive = false;
    }

    bool mActive = false;
    bool mPoisoned = false;
    bool mRetiring = false;
    bool mGLRetired = true;
    bool mD3DRetired = true;
};

class SharedInteropUse
{
public:
    explicit SharedInteropUse(SharedInteropLifetime& owner)
        : mOwner(owner.beginUse() ? &owner : nullptr) {}
    SharedInteropUse(const SharedInteropUse&) = delete;
    SharedInteropUse& operator=(const SharedInteropUse&) = delete;
    SharedInteropUse(SharedInteropUse&&) = delete;
    SharedInteropUse& operator=(SharedInteropUse&&) = delete;
    ~SharedInteropUse() { if (mOwner) mOwner->abandonUse(); }

    explicit operator bool() const { return mOwner != nullptr; }

    // Call only after the required ownership-return dependency was accepted.
    bool complete()
    {
        if (!mOwner || !mOwner->completeUse()) return false;
        mOwner = nullptr;
        return true;
    }

private:
    SharedInteropLifetime* mOwner;
};

// Callbacks perform bounded, backend-specific CPU retirement checks, returning
// the typed outcome. Only Success can be cached. D3D first lets a failed device
// or queue stop cleanup before further GL operations. No callback releases an
// owner; the caller may do so only after this returns Success/canRelease().
template<typename D3D, typename GL>
SharedInteropRetireResult retireSharedInterop(
    SharedInteropLifetime& owner, D3D&& retireD3D, GL&& retireGL)
{
    if (!owner.beginRetirement()) return SharedInteropRetireResult::Pending;
    if (!owner.mD3DRetired)
    {
        const auto result = std::forward<D3D>(retireD3D)();
        if (result != SharedInteropRetireResult::Success) return result;
        owner.mD3DRetired = true;
    }
    if (!owner.mGLRetired)
    {
        const auto result = std::forward<GL>(retireGL)();
        if (result != SharedInteropRetireResult::Success) return result;
        owner.mGLRetired = true;
    }
    return SharedInteropRetireResult::Success;
}
}
