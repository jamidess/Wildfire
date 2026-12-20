// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable policy proof only. Actual bridge staging is a separate extraction.
#include "../firedodo_native_cache_close_retry.h"

#include <array>
#include <cstdio>
#include <limits>
#include <type_traits>

using namespace firedodo_native;
namespace
{
unsigned checks = 0, failures = 0;
void require(bool condition, const char* message)
{
    ++checks;
    if (!condition) { ++failures; std::fprintf(stderr, "FAIL: %s\n", message); }
}
struct Fixture
{
    CacheCloseRetry policy{};
    CacheCloseIdentity owner{0x1000, 1, 10, 0x2000, 0x3000};
    CacheCloseOutcome outcome = CacheCloseOutcome::Pending;
    unsigned closes = 0, destroys = 0, invalidTouches = 0;
    bool alive = true, consumedBeforeDestroy = true;

    CacheCloseStep tick(std::uint64_t frame) noexcept
    {
        return policy.maintain(owner, frame,
            [this](const CacheCloseIdentity& actual) noexcept {
                ++closes;
                if (!alive || !owner.same(actual)) ++invalidTouches;
                return outcome;
            },
            [this](const CacheCloseIdentity& actual) noexcept {
                if (!alive || !owner.same(actual)) ++invalidTouches;
                consumedBeforeDestroy = consumedBeforeDestroy && policy.state == CacheCloseRetryState::Closed;
                ++destroys; alive = false;
            });
    }
    void arm() noexcept
    {
        require(policy.observeClose(owner, CacheCloseOutcome::Pending) == CacheCloseStep::Pending,
            "authorized synchronous Pending result adopts the exact owner");
    }
};

void ordinaryCompletion()
{
    Fixture f;
    require(f.policy.state == CacheCloseRetryState::Idle && f.policy.token.stageSerial == 0 &&
        !f.policy.maintenanceSeen, "value initialization is inert POD state");
    require(f.tick(0) == CacheCloseStep::NoWork && f.closes == 0 && f.destroys == 0,
        "unarmed maintenance does not touch even a present cache");
    f.arm();
    require(f.policy.token.stageSerial == 1 && f.policy.token.identity.same(f.owner), "first stage records exact owner");
    f.arm();
    require(f.policy.token.stageSerial == 1, "same pending owner does not mint another stage");
    require(f.tick(0) == CacheCloseStep::Pending && f.closes == 1, "frame zero admits first bounded close");
    require(f.tick(0) == CacheCloseStep::SameFrame && f.closes == 1, "same-frame retry invokes no callback");
    require(f.tick(1) == CacheCloseStep::Pending && f.closes == 2, "next frame makes one more close attempt");
    f.outcome = CacheCloseOutcome::Complete;
    require(f.tick(1) == CacheCloseStep::SameFrame && f.destroys == 0, "outcome change cannot bypass same-frame budget");
    require(f.tick(2) == CacheCloseStep::DeleteAllowed && f.closes == 3 && f.destroys == 1,
        "only Complete consumes and deletes exactly once");
    require(f.consumedBeforeDestroy && f.invalidTouches == 0 && f.policy.state == CacheCloseRetryState::Closed,
        "completion is consumed before destructor and exact owner is touched");
    for (std::uint64_t frame = 2; frame < 6; ++frame)
        require(f.tick(frame) == CacheCloseStep::NoWork, "closed maintenance is inert without touching deleted cache");
    require(f.closes == 3 && f.destroys == 1 && f.invalidTouches == 0, "no post-delete callbacks");
    require(f.policy.observeClose(f.owner, CacheCloseOutcome::Complete) == CacheCloseStep::NoWork &&
        f.policy.observeClose(f.owner, CacheCloseOutcome::Pending) == CacheCloseStep::NoWork,
        "duplicate old synchronous results cannot delete or resurrect the owner");
}

void terminalFailures()
{
    for (const auto bad : {CacheCloseOutcome::Failed, static_cast<CacheCloseOutcome>(255)})
    {
        Fixture f; f.arm(); f.outcome = bad;
        require(f.tick(7) == CacheCloseStep::PoisonRetained && f.policy.state == CacheCloseRetryState::PoisonRetained,
            "failed or unknown outcome is terminal retention");
        for (std::uint64_t frame = 8; frame < 12; ++frame)
            require(f.tick(frame) == CacheCloseStep::PoisonRetained, "poison is never retried");
        auto next = f.owner; ++next.installSerial;
        require(f.policy.observeClose(next, CacheCloseOutcome::Complete) == CacheCloseStep::PoisonRetained &&
            f.closes == 1 && f.destroys == 0 && f.alive, "new metadata cannot hide the retained poisoned owner");
    }
    Fixture synchronous;
    require(synchronous.policy.observeClose(synchronous.owner, CacheCloseOutcome::Failed) == CacheCloseStep::PoisonRetained,
        "an initial failed synchronous close is recorded without a pending tick");
    require(synchronous.tick(0) == CacheCloseStep::PoisonRetained && synchronous.closes == 0,
        "synchronous failure does not schedule an automatic retry");
}

void freshness()
{
    for (unsigned field = 0; field != 5; ++field)
    {
        Fixture f; f.arm(); const auto original = f.owner;
        if (field == 0) ++f.owner.cache;
        if (field == 1) ++f.owner.installSerial;
        if (field == 2) ++f.owner.backendEpoch;
        if (field == 3) ++f.owner.device;
        if (field == 4) ++f.owner.queue;
        require(f.tick(0) == CacheCloseStep::StaleRetained && f.policy.state == CacheCloseRetryState::StaleRetained,
            "every identity component is checked before dereference");
        require(f.closes == 0 && f.destroys == 0 && f.policy.token.identity.same(original),
            "mismatch retains old token and never touches old or new owner");
        require(f.policy.observeClose(f.owner, CacheCloseOutcome::Pending) == CacheCloseStep::StaleRetained &&
            f.tick(1) == CacheCloseStep::StaleRetained, "stale owner cannot silently rearm");
    }
    Fixture sameFrame; sameFrame.arm(); sameFrame.tick(9); ++sameFrame.owner.installSerial;
    require(sameFrame.tick(9) == CacheCloseStep::StaleRetained && sameFrame.closes == 1,
        "freshness is checked even before same-frame early return");
    Fixture synchronous; synchronous.arm(); auto replacement = synchronous.owner; ++replacement.installSerial;
    require(synchronous.policy.observeClose(replacement, CacheCloseOutcome::Complete) == CacheCloseStep::StaleRetained,
        "a different synchronous owner cannot consume the pending old token");
}

void invalidIdentities()
{
    const auto max64 = (std::numeric_limits<std::uint64_t>::max)();
    const auto maxPointer = (std::numeric_limits<std::uintptr_t>::max)();
    for (unsigned field = 0; field != 5; ++field) for (unsigned sentinel = 0; sentinel != 2; ++sentinel)
    {
        Fixture f;
        if (field == 0) f.owner.cache = sentinel ? maxPointer : 0;
        if (field == 1) f.owner.installSerial = sentinel ? max64 : 0;
        if (field == 2) f.owner.backendEpoch = sentinel ? max64 : 0;
        if (field == 3) f.owner.device = sentinel ? maxPointer : 0;
        if (field == 4) f.owner.queue = sentinel ? maxPointer : 0;
        require(!f.owner.valid(), "zero and reserved maximum identity components are invalid");
        require(f.policy.observeClose(f.owner, CacheCloseOutcome::Pending) == CacheCloseStep::StaleRetained &&
            f.policy.token.stageSerial == 0, "invalid owner never receives an active stage");
        require(f.tick(1) == CacheCloseStep::StaleRetained && f.closes == 0 && f.destroys == 0,
            "invalid token produces zero callbacks");
    }
    Fixture missing; missing.arm(); missing.owner = {};
    require(missing.tick(0) == CacheCloseStep::StaleRetained && missing.closes == 0,
        "unexpected missing current cache retains stale token without dereferencing it");
}

void synchronousWinnerAndNewOwner()
{
    Fixture f; f.arm(); f.tick(4);
    const auto first = f.owner;
    require(f.policy.observeClose(first, CacheCloseOutcome::Complete) == CacheCloseStep::DeleteAllowed &&
        f.policy.state == CacheCloseRetryState::Closed, "second synchronous shutdown consumes pending stage first");
    ++f.destroys; f.alive = false;
    require(f.tick(4) == CacheCloseStep::NoWork && f.tick(5) == CacheCloseStep::NoWork &&
        f.closes == 1 && f.destroys == 1, "later frame maintenance cannot delete synchronous winner again");
    f.owner.installSerial = 2; f.alive = true; f.arm();
    require(f.policy.token.stageSerial == 2 && f.policy.token.identity.cache == first.cache,
        "explicit fresh install serial distinguishes same-address replacement after Closed");
    require(f.tick(4) == CacheCloseStep::SameFrame && f.closes == 1,
        "new stage does not bypass same-frame maintenance budget");
    f.outcome = CacheCloseOutcome::Complete;
    require(f.tick(6) == CacheCloseStep::DeleteAllowed && f.closes == 2 && f.destroys == 2 && f.invalidTouches == 0,
        "new installed owner can complete independently exactly once");
    for (unsigned mode = 0; mode != 3; ++mode)
    {
        Fixture stale; stale.owner.installSerial = 4;
        require(stale.policy.observeClose(stale.owner, CacheCloseOutcome::Complete) == CacheCloseStep::DeleteAllowed,
            "initial complete synchronous close may retire without maintenance");
        if (mode == 0) --stale.owner.installSerial;
        if (mode == 1) ++stale.owner.cache;
        if (mode == 2) ++stale.owner.backendEpoch;
        require(stale.policy.observeClose(stale.owner, CacheCloseOutcome::Pending) == CacheCloseStep::StaleRetained,
            "lower serial or same serial with changed owner cannot rearm Closed");
    }
}

void stageExhaustionAndCorruption()
{
    Fixture f;
    require(f.policy.observeClose(f.owner, CacheCloseOutcome::Complete) == CacheCloseStep::DeleteAllowed,
        "set up closed owner for bounded stage exhaustion");
    f.policy.token.stageSerial = (std::numeric_limits<std::uint64_t>::max)() - 1;
    ++f.owner.installSerial;
    require(f.policy.observeClose(f.owner, CacheCloseOutcome::Pending) == CacheCloseStep::PoisonRetained &&
        f.policy.token.stageSerial == (std::numeric_limits<std::uint64_t>::max)() - 1,
        "stage serial exhaustion never wraps or issues reserved maximum");
    require(f.tick(0) == CacheCloseStep::PoisonRetained && f.closes == 0, "exhausted stage cannot execute");
    for (const auto invalid : {std::uint64_t(0), (std::numeric_limits<std::uint64_t>::max)()})
    {
        Fixture broken; broken.arm(); broken.policy.token.stageSerial = invalid;
        require(broken.tick(0) == CacheCloseStep::StaleRetained && broken.closes == 0,
            "malformed pending stage never invokes callback");
    }
}

void guardedStageModel()
{
    // This proves the policy's inert unarmed behavior, not actual bridge order.
    // The separate source-extracted test must verify every real earlier guard.
    for (unsigned failedGuard = 0; failedGuard != 12; ++failedGuard)
    {
        Fixture f;
        bool reached = true;
        for (unsigned guard = 0; guard != 12; ++guard) if (guard == failedGuard) { reached = false; break; }
        if (reached) f.arm();
        require(f.tick(1) == CacheCloseStep::NoWork && f.policy.state == CacheCloseRetryState::Idle &&
            f.closes == 0 && f.destroys == 0, "earlier modeled guard failure leaves maintenance unarmed");
    }
}
}

int main()
{
    static_assert(std::is_trivial<CacheCloseRetry>::value && std::is_trivially_destructible<CacheCloseRetry>::value,
        "policy has no runtime construction or destruction callbacks");
    static_assert(sizeof(CacheCloseRetry) <= 96, "metadata stays fixed and bounded");
    ordinaryCompletion(); terminalFailures(); freshness(); invalidIdentities();
    synchronousWinnerAndNewOwner(); stageExhaustionAndCorruption(); guardedStageModel();
    std::printf("{\"schema\":\"firedodo-cache-close-retry-cpu-v1\",\"checks\":%u,\"failures\":%u}\n", checks, failures);
    return failures ? 1 : 0;
}
