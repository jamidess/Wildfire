// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Owner-thread metadata for one deferred cache close. No GPU/OS dependencies,
// allocation, callbacks at destruction, automatic recovery or backend teardown.
#pragma once

#include <cstdint>
#include <limits>
#include <type_traits>

namespace firedodo_native
{
enum class CacheCloseOutcome : std::uint8_t { Pending, Complete, Failed };
enum class CacheCloseRetryState : std::uint8_t
{
    Idle, Pending, Closed, PoisonRetained, StaleRetained
};
enum class CacheCloseStep : std::uint8_t
{
    NoWork, Pending, DeleteAllowed, PoisonRetained, StaleRetained, SameFrame
};

struct CacheCloseIdentity
{
    std::uintptr_t cache;
    std::uint64_t installSerial, backendEpoch;
    std::uintptr_t device, queue;

    bool valid() const noexcept
    {
        const auto pointerMax = (std::numeric_limits<std::uintptr_t>::max)();
        const auto serialMax = (std::numeric_limits<std::uint64_t>::max)();
        return cache && cache != pointerMax && device && device != pointerMax &&
            queue && queue != pointerMax && installSerial && installSerial != serialMax &&
            backendEpoch && backendEpoch != serialMax;
    }
    bool same(const CacheCloseIdentity& other) const noexcept
    {
        return cache == other.cache && installSerial == other.installSerial &&
            backendEpoch == other.backendEpoch && device == other.device && queue == other.queue;
    }
};

struct CacheCloseToken
{
    CacheCloseIdentity identity;
    std::uint64_t stageSerial;
};

// Value-initialize this strict POD with {}. The caller supplies exact installed
// pointer values and an external monotonically increasing installation serial.
// A pending owner must stay alive. Only the proven shutdown cache stage may
// call observeClose; merely requesting shutdown does not prove earlier owners
// retired. No reset API can hide an uncertain/stale retained owner.
struct CacheCloseRetry
{
    CacheCloseRetryState state;
    CacheCloseToken token;
    std::uint64_t lastMaintenanceFrame;
    bool maintenanceSeen;

private:
    CacheCloseStep retained() const noexcept
    {
        return state == CacheCloseRetryState::StaleRetained ?
            CacheCloseStep::StaleRetained : CacheCloseStep::PoisonRetained;
    }
    bool prepare(const CacheCloseIdentity& identity) noexcept
    {
        if (!identity.valid()) { state = CacheCloseRetryState::StaleRetained; return false; }
        switch (state)
        {
        case CacheCloseRetryState::PoisonRetained:
        case CacheCloseRetryState::StaleRetained:
            return false;
        case CacheCloseRetryState::Pending:
            if (token.identity.valid() && token.stageSerial &&
                token.stageSerial != (std::numeric_limits<std::uint64_t>::max)() &&
                token.identity.same(identity)) return true;
            state = CacheCloseRetryState::StaleRetained; return false;
        case CacheCloseRetryState::Closed:
            if (!token.identity.valid() || !token.stageSerial ||
                identity.installSerial <= token.identity.installSerial)
            { state = CacheCloseRetryState::StaleRetained; return false; }
            break;
        case CacheCloseRetryState::Idle:
            break;
        default:
            state = CacheCloseRetryState::PoisonRetained; return false;
        }
        const auto last = (std::numeric_limits<std::uint64_t>::max)() - 1;
        if (token.stageSerial >= last)
        { state = CacheCloseRetryState::PoisonRetained; return false; }
        token.identity = identity;
        ++token.stageSerial;
        state = CacheCloseRetryState::Pending;
        return true;
    }

public:
    // Maps one already performed synchronous cache-only close. DeleteAllowed
    // must be consumed by deleting/clearing exactly identity, never by repeating
    // close. State becomes Closed BEFORE delete; repeated old results are inert.
    CacheCloseStep observeClose(const CacheCloseIdentity& identity, CacheCloseOutcome outcome) noexcept
    {
        if (state == CacheCloseRetryState::PoisonRetained || state == CacheCloseRetryState::StaleRetained)
            return retained();
        if (state == CacheCloseRetryState::Closed && token.identity.same(identity))
            return CacheCloseStep::NoWork;
        if (!prepare(identity)) return retained();
        switch (outcome)
        {
        case CacheCloseOutcome::Pending: return CacheCloseStep::Pending;
        case CacheCloseOutcome::Complete:
            state = CacheCloseRetryState::Closed; return CacheCloseStep::DeleteAllowed;
        case CacheCloseOutcome::Failed:
        default:
            state = CacheCloseRetryState::PoisonRetained; return CacheCloseStep::PoisonRetained;
        }
    }

    // At most one maintenance close per supplied actual frame. Invoke before
    // loading any local cache pointer and before disabled/closing early returns.
    // Callbacks are owner-thread, noexcept, non-reentrant and may not replace the
    // installed owner. destroy only deletes/clears this exact owner. Neither may
    // wait, drain, retry full backend shutdown, recreate or admit uploads.
    template<class Close, class Destroy>
    CacheCloseStep maintain(const CacheCloseIdentity& current, std::uint64_t frameSerial,
        Close&& close, Destroy&& destroy) noexcept
    {
        static_assert(std::is_nothrow_invocable_r<CacheCloseOutcome, Close&,
            const CacheCloseIdentity&>::value, "close must be a noexcept portable outcome callback");
        static_assert(std::is_nothrow_invocable<Destroy&, const CacheCloseIdentity&>::value &&
            std::is_same<typename std::invoke_result<Destroy&, const CacheCloseIdentity&>::type,
                void>::value, "destroy must be a noexcept void callback");
        if (state == CacheCloseRetryState::Idle || state == CacheCloseRetryState::Closed)
            return CacheCloseStep::NoWork;
        if (state != CacheCloseRetryState::Pending) return retained();
        if (!prepare(current)) return retained();
        if (maintenanceSeen && lastMaintenanceFrame == frameSerial) return CacheCloseStep::SameFrame;
        maintenanceSeen = true;
        lastMaintenanceFrame = frameSerial;
        const auto step = observeClose(current, close(token.identity));
        if (step == CacheCloseStep::DeleteAllowed) destroy(token.identity);
        return step;
    }
};

static_assert(std::is_trivial<CacheCloseIdentity>::value &&
    std::is_standard_layout<CacheCloseIdentity>::value, "identity must stay strict POD");
static_assert(std::is_trivial<CacheCloseToken>::value &&
    std::is_standard_layout<CacheCloseToken>::value, "token must stay strict POD");
static_assert(std::is_trivial<CacheCloseRetry>::value &&
    std::is_standard_layout<CacheCloseRetry>::value, "retry policy must stay strict POD");
}
