// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable failure injection for the production shared-interop lifetime policy.
// No Windows, graphics API, process, device or viewer is created.
#include <cstdint>
#include <limits>
#include <utility>
// Reproduce the Windows-header macro boundary without including Windows APIs.
#define max(left, right) shared_interop_test_windows_max_macro_must_not_expand(left, right)
#include "../firedodo_shared_interop_lifetime.h"
#undef max

#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace
{
using firedodo_bridge::SharedInteropLifetime;
using firedodo_bridge::SharedInteropRetireResult;
using firedodo_bridge::SharedInteropUse;
using firedodo_bridge::retireSharedInterop;
using firedodo_bridge::sharedInteropFenceCompletion;
using firedodo_bridge::signalSharedInteropFenceValue;
using Result = SharedInteropRetireResult;

unsigned checks = 0;

void require(bool condition, const char* message)
{
    ++checks;
    if (!condition) throw std::runtime_error(message);
}

struct FakeBackend
{
    bool ownersAlive = true;
    bool pendingGL = false;
    bool pendingD3D = false;
    unsigned glCopies = 0;
    unsigned submits = 0;
    unsigned d3dRetireCalls = 0;
    unsigned glRetireCalls = 0;
    unsigned releases = 0;
    std::vector<std::string> events;

    bool copyGL(SharedInteropLifetime& owner)
    {
        if (!owner.markGLUse()) return false;
        require(ownersAlive, "GL copy reached a released generation");
        pendingGL = true;
        ++glCopies;
        events.emplace_back("GL-copy");
        return true;
    }

    bool submitD3D(SharedInteropLifetime& owner)
    {
        if (!owner.markD3DUse()) return false;
        require(ownersAlive, "D3D submission reached a released generation");
        pendingD3D = true;
        ++submits;
        events.emplace_back("D3D-submit");
        return true;
    }

    Result retireD3D(Result result)
    {
        require(ownersAlive, "D3D retirement ran after resource release");
        ++d3dRetireCalls;
        events.emplace_back("D3D-retire");
        if (result == Result::Success) pendingD3D = false;
        return result;
    }

    Result retireGL(Result result)
    {
        require(ownersAlive, "GL retirement ran after resource release");
        ++glRetireCalls;
        events.emplace_back("GL-retire");
        if (result == Result::Success) pendingGL = false;
        return result;
    }

    Result retireAndRelease(SharedInteropLifetime& owner, Result d3dResult, Result glResult)
    {
        const auto result = retireSharedInterop(owner,
            [&]() { return retireD3D(d3dResult); },
            [&]() { return retireGL(glResult); });
        if (result == Result::Success)
        {
            require(owner.canRelease(), "Retirement returned success without a release certificate");
            require(!pendingGL && !pendingD3D, "Release reached GPU-referenced fake resources");
            require(ownersAlive, "Generation released twice");
            ownersAlive = false;
            ++releases;
            events.emplace_back("release");
        }
        return result;
    }
};

void successfulFrame(SharedInteropLifetime& owner, FakeBackend& backend)
{
    SharedInteropUse use(owner);
    require(static_cast<bool>(use), "A reusable generation rejected the frame");
    require(!owner.canUse() && owner.allowsCommands(), "Active producer does not exclude a second producer");
    require(backend.copyGL(owner), "Active frame could not enqueue its GL copy");
    require(backend.submitD3D(owner), "Active frame could not enqueue D3D work");
    // Simulated accepted D3D signal + GL wait, deliberately not CPU completion.
    backend.events.emplace_back("ownership-return-queued");
    require(use.complete(), "Accepted ownership return did not complete the frame transaction");
}

void emptyGeneration()
{
    SharedInteropLifetime owner;
    FakeBackend backend;
    require(owner.canUse(), "Fresh generation is not usable");
    require(backend.retireAndRelease(owner, Result::Failed, Result::Failed) == Result::Success,
        "Unused generation unnecessarily requires a graphics completion callback");
    require(backend.d3dRetireCalls == 0 && backend.glRetireCalls == 0 && backend.releases == 1,
        "Unused generation touched a backend before release");
    require(!owner.canUse() && owner.retiring(), "Successful retirement reopened an unreleased generation");
    require(owner.resetAfterRelease() && owner.canUse(), "Released generation did not reset explicitly");
}

void normalFramesDoNotRetire()
{
    SharedInteropLifetime owner;
    FakeBackend backend;
    for (unsigned frame = 0; frame < 4; ++frame)
    {
        successfulFrame(owner, backend);
        require(owner.canUse() && !owner.poisoned(), "Successful frame blocked the next frame");
        require(owner.needsGLRetirement() && owner.needsD3DRetirement(),
            "Queued ownership return was promoted to CPU completion");
    }
    require(backend.glCopies == 4 && backend.submits == 4,
        "Normal frame work was skipped");
    require(backend.d3dRetireCalls == 0 && backend.glRetireCalls == 0 && backend.releases == 0,
        "Normal frame cycle introduced retirement waits or releases");
    require(!owner.canRelease() && !owner.resetAfterRelease(), "Dirty normal generation could reset before closing");
    require(backend.retireAndRelease(owner, Result::Success, Result::Success) == Result::Success,
        "Known complete generation could not retire");
    const auto n = backend.events.size();
    require(n >= 3 && backend.events[n - 3] == "D3D-retire" &&
        backend.events[n - 2] == "GL-retire" && backend.events[n - 1] == "release",
        "Release did not follow both completion callbacks");
}

void d3dFailuresRetainEveryOwner()
{
    for (const auto failure : {Result::Pending, Result::Failed, Result::DeviceRemoved, Result::Unknown})
    {
        SharedInteropLifetime owner;
        FakeBackend backend;
        successfulFrame(owner, backend);
        require(backend.retireAndRelease(owner, failure, Result::Success) == failure,
            "D3D non-completion was converted to successful retirement");
        require(backend.ownersAlive && backend.releases == 0 && backend.glRetireCalls == 0,
            "GL cleanup or release proceeded after unproven D3D retirement");
        require(owner.retiring() && !owner.canUse() && !owner.canRelease() && !owner.resetAfterRelease(),
            "Failed retirement allowed reuse, release or generation reset");
        const auto before = backend.glCopies;
        require(!backend.copyGL(owner) && backend.glCopies == before,
            "A GL overwrite reached a generation whose retirement is pending");
        {
            SharedInteropUse rejected(owner);
            require(!rejected, "A closing generation accepted a new transaction");
        }
        require(backend.retireAndRelease(owner, Result::Success, Result::Success) == Result::Success &&
            backend.releases == 1, "A later complete proof did not allow the retained owners to retire");
    }
}

void glFailuresCacheOnlyTheD3DProof()
{
    for (const auto failure : {Result::Pending, Result::Failed, Result::DeviceRemoved, Result::Unknown})
    {
        SharedInteropLifetime owner;
        FakeBackend backend;
        successfulFrame(owner, backend);
        require(backend.retireAndRelease(owner, Result::Success, failure) == failure,
            "GL non-completion was converted to successful retirement");
        require(backend.ownersAlive && backend.releases == 0 &&
            backend.d3dRetireCalls == 1 && backend.glRetireCalls == 1,
            "Partial retirement failed to preserve all generation owners");
        require(!owner.needsD3DRetirement() && owner.needsGLRetirement() && !owner.canRelease(),
            "Partial retirement cached the wrong completion proof");
        require(backend.retireAndRelease(owner, Result::Failed, Result::Success) == Result::Success &&
            backend.d3dRetireCalls == 1 && backend.glRetireCalls == 2 && backend.releases == 1,
            "Retry lost the completed D3D proof or repeated the wrong callback");
    }
}

void retirementDuringUseCannotRelease()
{
    SharedInteropLifetime owner;
    FakeBackend backend;
    {
        SharedInteropUse use(owner);
        require(static_cast<bool>(use) && backend.copyGL(owner) && backend.submitD3D(owner),
            "Active-retirement fixture failed to start");
        require(backend.retireAndRelease(owner, Result::Success, Result::Success) == Result::Pending,
            "Active producer was retired while still holding its transaction");
        require(backend.d3dRetireCalls == 0 && backend.glRetireCalls == 0 && backend.releases == 0,
            "Active retirement invoked completion or cleanup callbacks");
        require(!use.complete(), "A closing producer accepted normal ownership completion");
    }
    require(!owner.active() && owner.poisoned() && owner.retiring(),
        "Unwound active producer did not preserve a closed, poisoned generation");
    require(backend.retireAndRelease(owner, Result::Success, Result::Success) == Result::Success,
        "Unwound producer prevented eventual safe retirement");
}

void refusedScopeDoesNotPoisonTheOuterProducer()
{
    SharedInteropLifetime owner;
    FakeBackend backend;
    SharedInteropUse outer(owner);
    require(static_cast<bool>(outer), "Outer producer did not start");
    {
        SharedInteropUse rejected(owner);
        require(!rejected, "Nested producer was accepted");
    }
    require(owner.active() && !owner.poisoned() && owner.allowsCommands(),
        "Rejected constructor poisoned or abandoned the real producer");
    require(backend.copyGL(owner) && backend.submitD3D(owner) && outer.complete(),
        "Rejected constructor interfered with valid producer work");
    require(!outer.complete() && owner.canUse() && !owner.poisoned(),
        "Repeated completion damaged a successful generation");
}

enum class FailureStage
{
    BeforeCommands, AfterGLCopy, AfterQueueWait, AfterExecute, WorkSignal, EgressSignal, BeforeGLReturn
};

void abandonedFrame(SharedInteropLifetime& owner, FakeBackend& backend, FailureStage failure)
{
    SharedInteropUse use(owner);
    require(static_cast<bool>(use), "Failure fixture could not start producer");
    if (failure == FailureStage::BeforeCommands) return;
    require(backend.copyGL(owner), "Failure fixture could not copy GL inputs");
    if (failure == FailureStage::AfterGLCopy) return;
    // A queue Wait itself consumes shared objects, so it is marked before enqueue.
    require(owner.markD3DUse(), "Failure fixture could not mark D3D queue dependency");
    backend.pendingD3D = true;
    if (failure == FailureStage::AfterQueueWait) return;
    require(backend.submitD3D(owner), "Failure fixture could not submit work");
    if (failure == FailureStage::AfterExecute) return;
    backend.events.emplace_back("work-signal-attempt");
    if (failure == FailureStage::WorkSignal) return;
    backend.events.emplace_back("egress-signal-attempt");
    if (failure == FailureStage::EgressSignal) return;
    backend.events.emplace_back("GL-return-not-accepted");
}

void earlyReturnsPreventTheNextGLCopy()
{
    for (const auto failure : {FailureStage::BeforeCommands, FailureStage::AfterGLCopy,
         FailureStage::AfterQueueWait, FailureStage::AfterExecute, FailureStage::WorkSignal,
         FailureStage::EgressSignal, FailureStage::BeforeGLReturn})
    {
        SharedInteropLifetime owner;
        FakeBackend backend;
        abandonedFrame(owner, backend, failure);
        require(owner.poisoned() && !owner.active() && !owner.canUse() && !owner.allowsCommands(),
            "An early return left the affected generation reusable");
        const auto previousCopies = backend.glCopies;
        {
            SharedInteropUse next(owner);
            require(!next, "Following frame accepted an abandoned shared generation");
        }
        require(!backend.copyGL(owner) && backend.glCopies == previousCopies,
            "Following frame overwrote inputs before ownership recovery");
        require(!owner.resetAfterRelease(), "Poison was cleared without an ordered release");
        if (owner.needsD3DRetirement() || owner.needsGLRetirement())
        {
            require(backend.retireAndRelease(owner, Result::Success, Result::Success) == Result::Success,
                "Poisoned resource generation could not be explicitly retired");
            require(owner.resetAfterRelease() && owner.canUse() && !owner.poisoned(),
                "Released generation failed to start a fresh lifetime");
        }
    }
}

void successfulResetCannotReuseStaleProofs()
{
    SharedInteropLifetime owner;
    FakeBackend backend;
    successfulFrame(owner, backend);
    require(backend.retireAndRelease(owner, Result::Success, Result::Success) == Result::Success &&
        owner.resetAfterRelease(), "First generation failed to retire");
    backend.ownersAlive = true; // New resource objects now belong to this generation.
    {
        SharedInteropUse use(owner);
        require(static_cast<bool>(use) && backend.copyGL(owner), "Fresh generation could not use its new GL resource");
        require(use.complete(), "GL-only ownership fixture could not complete");
    }
    require(owner.needsGLRetirement() && !owner.needsD3DRetirement(),
        "New resource use inherited an old GL completion proof");
    const auto previousD3DCalls = backend.d3dRetireCalls;
    require(backend.retireAndRelease(owner, Result::Failed, Result::Pending) == Result::Pending,
        "New GL work was released using stale prior-generation proof");
    require(backend.ownersAlive && backend.d3dRetireCalls == previousD3DCalls,
        "Unused D3D backend was called or dirty new GL owners were released");
}

void callbackExceptionRetainsTheGeneration()
{
    SharedInteropLifetime owner;
    FakeBackend backend;
    successfulFrame(owner, backend);
    bool caught = false;
    try
    {
        (void)retireSharedInterop(owner,
            []() -> Result { throw std::runtime_error("injected backend exception"); },
            [&]() { return backend.retireGL(Result::Success); });
    }
    catch (const std::runtime_error&) { caught = true; }
    require(caught && owner.retiring() && !owner.canUse() && !owner.canRelease(),
        "Exceptional backend allowed reuse or release");
    require(backend.ownersAlive && backend.glRetireCalls == 0 && backend.releases == 0,
        "Exceptional D3D backend reached GL retirement or owner cleanup");
}

void numericCompletionIsNotInvented()
{
    constexpr auto maximum = (std::numeric_limits<std::uint64_t>::max)();
    require(sharedInteropFenceCompletion(0, 1) == Result::Pending,
        "An initial zero completion satisfied future work");
    require(sharedInteropFenceCompletion(8, 9) == Result::Pending &&
        sharedInteropFenceCompletion(9, 9) == Result::Success &&
        sharedInteropFenceCompletion(10, 9) == Result::Success,
        "Fence retirement did not use the inclusive target boundary");
    require(sharedInteropFenceCompletion(0, 0) == Result::Unknown &&
        sharedInteropFenceCompletion(10, 0) == Result::Unknown &&
        sharedInteropFenceCompletion(10, maximum) == Result::Unknown,
        "An unaccepted or reserved target manufactured completion evidence");
    require(sharedInteropFenceCompletion(maximum, 1) == Result::DeviceRemoved &&
        sharedInteropFenceCompletion(maximum, 0) == Result::DeviceRemoved &&
        sharedInteropFenceCompletion(maximum, maximum) == Result::DeviceRemoved,
        "Device removal was promoted to successful retirement or ordinary unknown");
    constexpr std::uint64_t beyondDoublePrecision = (std::uint64_t{1} << 53) + 1;
    require(sharedInteropFenceCompletion(beyondDoublePrecision - 1, beyondDoublePrecision) == Result::Pending &&
        sharedInteropFenceCompletion(beyondDoublePrecision, beyondDoublePrecision) == Result::Success,
        "Fence classification lost integer precision above the double mantissa");
}

void signalReservationDoesNotPublishFailure()
{
    std::uint64_t sequence = 0, accepted = 0;
    std::vector<std::uint64_t> attempted;
    require(!signalSharedInteropFenceValue(sequence, accepted, [&](std::uint64_t value)
        { attempted.push_back(value); return false; }), "Injected Signal failure was hidden");
    require(sequence == 1 && accepted == 0 && attempted == std::vector<std::uint64_t>{1},
        "Rejected signal was published as an accepted retirement target");
    require(signalSharedInteropFenceValue(sequence, accepted, [&](std::uint64_t value)
        { attempted.push_back(value); return true; }), "Signal retry did not reserve a fresh value");
    require(sequence == 2 && accepted == 2 && attempted == std::vector<std::uint64_t>({1, 2}),
        "Signal retry reused a rejected value or failed to publish acceptance");
    require(!signalSharedInteropFenceValue(sequence, accepted, [&](std::uint64_t value)
        { attempted.push_back(value); return false; }) && sequence == 3 && accepted == 2,
        "Later rejected signal discarded the last known accepted target");
    require(sharedInteropFenceCompletion(2, sequence) == Result::Pending &&
        sharedInteropFenceCompletion(2, accepted) == Result::Success,
        "Reservation and accepted target were treated as identical evidence");
}

void invalidSignalStateNeverCallsBackend()
{
    constexpr auto maximum = (std::numeric_limits<std::uint64_t>::max)();
    unsigned callbacks = 0;
    auto callback = [&](std::uint64_t) { ++callbacks; return true; };
    std::uint64_t sequence = maximum - 2, accepted = maximum - 3;
    require(signalSharedInteropFenceValue(sequence, accepted, callback) &&
        sequence == maximum - 1 && accepted == maximum - 1 && callbacks == 1,
        "The final non-reserved fence value was rejected");
    require(!signalSharedInteropFenceValue(sequence, accepted, callback) && callbacks == 1 &&
        sequence == maximum - 1, "UINT64_MAX was reserved or wraparound reached the backend");
    sequence = maximum;
    require(!signalSharedInteropFenceValue(sequence, accepted, callback) && callbacks == 1 && sequence == maximum,
        "An exhausted sequence wrapped into new signals");
    sequence = 4;
    accepted = 5;
    require(!signalSharedInteropFenceValue(sequence, accepted, callback) && callbacks == 1 && sequence == 4,
        "Corrupt accepted-target state reached the backend");
    sequence = 7;
    require(!signalSharedInteropFenceValue(sequence, sequence, callback) && callbacks == 1 && sequence == 7,
        "Aliased reservation and accepted state reached the backend");
}

struct TestCase { const char* name; void (*run)(); };

std::string jsonQuote(const std::string& value)
{
    std::string result = "\"";
    for (const unsigned char ch : value)
    {
        if (ch == '\\' || ch == '"') result.push_back('\\');
        if (ch >= 32) result.push_back(static_cast<char>(ch));
    }
    return result + '"';
}
}

int main()
{
    static_assert(!std::is_copy_constructible<SharedInteropLifetime>::value, "A generation cannot be duplicated");
    static_assert(!std::is_copy_constructible<SharedInteropUse>::value, "An active lease cannot be duplicated");
    static_assert(!std::is_move_constructible<SharedInteropUse>::value, "An active lease cannot be silently moved");
    const TestCase cases[] = {
        {"unused-generation-no-backend-work", emptyGeneration},
        {"normal-cycles-no-cpu-retirement", normalFramesDoNotRetire},
        {"d3d-pending-failed-removed-unknown-retain-all", d3dFailuresRetainEveryOwner},
        {"gl-pending-failed-removed-unknown-cache-d3d-only", glFailuresCacheOnlyTheD3DProof},
        {"active-retirement-waits-for-producer-unwind", retirementDuringUseCannotRelease},
        {"rejected-scope-preserves-real-producer", refusedScopeDoesNotPoisonTheOuterProducer},
        {"failure-stages-block-next-gl-overwrite", earlyReturnsPreventTheNextGLCopy},
        {"new-generation-invalidates-old-completion", successfulResetCannotReuseStaleProofs},
        {"exceptional-retirement-retains-owners", callbackExceptionRetainsTheGeneration},
        {"numeric-completion-device-removal-and-exact-boundaries", numericCompletionIsNotInvented},
        {"signal-reservation-never-publishes-failure", signalReservationDoesNotPublishFailure},
        {"signal-overflow-corrupt-or-aliased-state-before-backend", invalidSignalStateNeverCallsBackend}
    };
    unsigned failures = 0;
    std::cout << "{\"schema\":\"firedodo-shared-interop-lifetime-portable-tests-v1\",\"cases\":[";
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        if (i) std::cout << ',';
        std::string failure;
        try { cases[i].run(); }
        catch (const std::exception& error) { failure = error.what(); ++failures; }
        catch (...) { failure = "unexpected exception"; ++failures; }
        std::cout << "{\"name\":" << jsonQuote(cases[i].name) << ",\"passed\":" <<
            (failure.empty() ? "true" : "false") << ",\"failure\":" << jsonQuote(failure) << '}';
    }
    std::cout << "],\"caseCount\":" << sizeof(cases) / sizeof(cases[0]) <<
        ",\"checks\":" << checks << ",\"failures\":" << failures <<
        ",\"allPassed\":" << (failures ? "false" : "true") <<
        ",\"gpuOrViewerAccessed\":false,\"traceStartedOrStopped\":false}\n";
    return failures ? 1 : 0;
}
