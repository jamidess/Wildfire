// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_framegen_submission.h"

#include <algorithm>
#include <cstdio>
#include <string_view>

namespace
{
enum class Result { eOk, eError };
enum class Status { eOk, eError };
enum class Mode { eOn, eOff };
enum class Flags { eNone, eRetainResourcesWhenOff };

struct Options
{
    Mode mode = Mode::eOn;
    Flags flags = Flags::eNone;
};

struct State
{
    Status status = Status::eOk;
    std::uint32_t numFramesActuallyPresented = 0u;
};

struct Plan
{
    int consts = 42;
    int submittedTags[4]{ 4, 5, 6, 7 };
    std::uint32_t submittedTagCount = 4u;
    Options opts;
};

struct Vendor
{
    Result constants = Result::eOk;
    Result tags = Result::eOk;
    Result options = Result::eOk;
    Result getState = Result::eOk;
    Status status = Status::eOk;
    std::uint32_t presented = 0u;
    bool tokenAvailable = true;
    bool payloadsOk = true;
    unsigned constantsCalls = 0u;
    unsigned frameTagCalls = 0u;
    unsigned legacyTagCalls = 0u;
    unsigned onCalls = 0u;
    unsigned offCalls = 0u;
    unsigned stateCalls = 0u;
};

Vendor vendor;

Result setConstants(const int& constants, const std::uint32_t& token, const int& viewport)
{
    ++vendor.constantsCalls;
    vendor.payloadsOk &= constants == 42 && token != 0u && viewport == 0;
    return vendor.constants;
}

Result setLegacyTags(const int& viewport, const int* tags, std::uint32_t count, void* cmd)
{
    ++vendor.legacyTagCalls;
    const Plan plan;
    vendor.payloadsOk &= viewport == 0 && !cmd && count == plan.submittedTagCount &&
        std::equal(tags, tags + count, plan.submittedTags);
    return vendor.tags;
}

Result setFrameTags(const std::uint32_t& token, const int& viewport,
                    const int* tags, std::uint32_t count, void* cmd)
{
    ++vendor.frameTagCalls;
    const Plan plan;
    vendor.payloadsOk &= token != 0u && viewport == 0 && !cmd && count == plan.submittedTagCount &&
        std::equal(tags, tags + count, plan.submittedTags);
    return vendor.tags;
}

Result setOptions(const int& viewport, const Options& opts)
{
    vendor.payloadsOk &= viewport == 0;
    if (opts.mode == Mode::eOff)
    {
        ++vendor.offCalls;
        vendor.payloadsOk &= opts.flags == Flags::eRetainResourcesWhenOff;
        return Result::eOk;
    }
    ++vendor.onCalls;
    return vendor.options;
}

Result getState(const int& viewport, State& state, const Options* opts)
{
    ++vendor.stateCalls;
    vendor.payloadsOk &= viewport == 0 && opts && opts->mode == Mode::eOn;
    state.status = vendor.status;
    state.numFramesActuallyPresented = vendor.presented;
    return vendor.getState;
}

struct Runtime
{
    bool initialized = true;
    bool dlssGActive = false;
    std::uint32_t lastFrameIndex = 0u;
    decltype(&setConstants) slSetConstants = setConstants;
    decltype(&setFrameTags) slSetTagForFrame = setFrameTags;
    decltype(&setLegacyTags) slSetTag = setLegacyTags;
    decltype(&setOptions) slDLSSGSetOptions = setOptions;
    decltype(&getState) slDLSSGGetState = getState;

    std::uint32_t* ensureFrameToken(std::uint32_t frameIndex)
    {
        if (vendor.tokenAvailable)
        {
            lastFrameIndex = frameIndex;
        }
        return lastFrameIndex != 0u ? &lastFrameIndex : nullptr;
    }
};

struct Fixture
{
    Fixture() { vendor = {}; }

    bool submit(std::uint64_t appPresents, std::uint32_t sdkReported)
    {
        vendor.presented = sdkReported;
        return firedodo_native::submitFrameGen<State>(runtime, 0, Plan{}, ++frameIndex, appPresents,
            measurements, generated, sessionFailed);
    }

    void disable() { firedodo_native::disableFrameGen<Options>(runtime, 0, measurements); }

    Runtime runtime;
    firedodo_native::FrameGenPresentMeasurements measurements;
    std::uint64_t generated = 0u;
    bool sessionFailed = false;
    std::uint32_t frameIndex = 0u;
};

unsigned failures = 0u;

void check(bool result, std::string_view description)
{
    if (!result)
    {
        ++failures;
        std::printf("FAIL %.*s\n", static_cast<int>(description.size()), description.data());
    }
}

void testReportedFrameIntervals()
{
    Fixture test;
    check(test.submit(100u, 99u) && !test.measurements.available() && test.generated == 0u,
        "first sample establishes a baseline and ignores earlier presents");
    check(test.submit(101u, 1u) && test.measurements.available() && test.generated == 0u &&
        test.measurements.presentedFrames() == 1u, "one app frame and one presented frame gives zero generated");
    check(test.submit(102u, 2u) && test.measurements.available() && test.generated == 1u &&
        test.measurements.presentedFrames() == 3u, "one app frame and two presented frames gives one generated");
    check(test.submit(103u, 1u) && test.generated == 1u && test.measurements.presentedFrames() == 4u,
        "dropped interpolation keeps the generated count unchanged");
    check(test.submit(105u, 3u) && test.generated == 2u && test.measurements.presentedFrames() == 7u,
        "a multi-frame sample subtracts all app presents since the prior query");
    check(test.submit(106u, 0u) && !test.measurements.available() && test.generated == 2u &&
        test.measurements.presentedFrames() == 7u, "empty SDK results do not invent presented or generated frames");
    check(vendor.constantsCalls == 6u && vendor.frameTagCalls == 6u && vendor.legacyTagCalls == 0u &&
        vendor.onCalls == 6u && vendor.stateCalls == 6u && vendor.payloadsOk,
        "each frame uses exactly one frame-specific tag submission with its metadata");
}

void testUnavailableMeasurements()
{
    for (int kind = 0; kind < 3; ++kind)
    {
        Fixture test;
        test.submit(0u, 0u);
        test.submit(1u, 2u);
        if (kind == 0) { test.runtime.slDLSSGGetState = nullptr; }
        if (kind == 1) { vendor.getState = Result::eError; }
        if (kind == 2) { vendor.status = Status::eError; }
        const bool runtimeRejected = kind == 2;
        check(test.submit(2u, 9u) == !runtimeRejected && test.runtime.dlssGActive == !runtimeRejected &&
            vendor.offCalls == (runtimeRejected ? 1u : 0u) && !test.measurements.available() &&
            test.generated == 1u && test.measurements.presentedFrames() == 2u,
            "missing measurements preserve totals and invalid runtime status switches FG off");
        test.runtime.slDLSSGGetState = getState;
        vendor.getState = Result::eOk;
        vendor.status = Status::eOk;
        check(test.submit(3u, 9u) && !test.measurements.available() && test.generated == 1u,
            "sampling restarts without attributing an ambiguous interval");
        check(test.submit(4u, 2u) && test.measurements.available() && test.generated == 2u,
            "a valid interval restores the SDK measurement");
    }
}

void testMandatoryCalls()
{
    for (int kind = 0; kind < 6; ++kind)
    {
        Fixture test;
        if (kind == 0) { test.runtime.slSetConstants = nullptr; }
        if (kind == 1) { vendor.constants = Result::eError; }
        if (kind == 2) { test.runtime.slSetTagForFrame = nullptr; test.runtime.slSetTag = nullptr; }
        if (kind == 3) { vendor.tags = Result::eError; }
        if (kind == 4) { test.runtime.slSetTagForFrame = nullptr; vendor.tags = Result::eError; }
        if (kind == 5) { vendor.tokenAvailable = false; }
        check(!test.submit(0u, 2u) && !test.runtime.dlssGActive && !test.measurements.available() &&
            test.generated == 0u && vendor.onCalls == 0u && vendor.stateCalls == 0u,
            "missing or rejected mandatory SDK submission does not turn FG on");
        check(kind != 3 || vendor.legacyTagCalls == 0u, "rejected frame tags cannot silently fall back to legacy tags");
    }

    Fixture test;
    test.runtime.slSetTagForFrame = nullptr;
    check(test.submit(0u, 0u) && vendor.legacyTagCalls == 1u && vendor.payloadsOk,
        "a runtime exposing only the legacy tag callback can submit valid metadata");
    vendor.tokenAvailable = false;
    check(!test.submit(1u, 2u) && !test.runtime.dlssGActive && vendor.offCalls == 1u &&
        test.generated == 0u, "token failure cannot reuse the previous frame token or keep FG active");
}

void testOffAndSwapChainRecreate()
{
    Fixture test;
    test.submit(10u, 0u);
    test.submit(11u, 2u);
    test.disable();
    test.disable();
    check(!test.runtime.dlssGActive && !test.measurements.available() && vendor.offCalls == 1u &&
        test.generated == 1u && test.measurements.presentedFrames() == 2u && vendor.payloadsOk,
        "Off applies once, clears SDK measurement availability and preserves confirmed totals");
    check(test.submit(30u, 12u) && !test.measurements.available() && test.generated == 1u,
        "new swapchain starts a new sampling interval");
    check(test.submit(31u, 2u) && test.measurements.available() && test.generated == 2u,
        "new swapchain resumes confirmed measurements after a complete interval");
    vendor.options = Result::eError;
    check(!test.submit(32u, 2u) && !test.runtime.dlssGActive && test.sessionFailed &&
        !test.measurements.available() && vendor.offCalls == 2u && test.generated == 2u,
        "failed options disable previously active FG while preserving confirmed totals");
}
}

int main()
{
    testReportedFrameIntervals();
    testUnavailableMeasurements();
    testMandatoryCalls();
    testOffAndSwapChainRecreate();
    if (failures)
    {
        std::printf("Frame Generation CPU submission: FAIL (%u checks)\n", failures);
        return 1;
    }
    std::puts("Frame Generation CPU submission: PASS");
    return 0;
}
