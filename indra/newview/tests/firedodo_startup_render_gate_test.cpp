// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_startup_render_gate.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>

struct FakeClock
{
    using duration = std::chrono::nanoseconds;
    using time_point = std::chrono::time_point<FakeClock, duration>;
};

static void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

int main()
{
    try
    {
        using Gate = firedodo_startup::RenderGate<FakeClock>;
        using Time = FakeClock::time_point;
        using Nanoseconds = FakeClock::duration;
        Gate gate;
        require(gate.shouldRender(Time{}), "First visible startup frame must render immediately.");
        require(!gate.shouldRender(Time{}), "Repeated progress updates cannot present again at the same time.");
        require(!gate.shouldRender(Time(Nanoseconds(16666666))), "Fractional frame period cannot round below 60 Hz.");
        require(gate.shouldRender(Time(Nanoseconds(16666667))), "A frame is due at the first safe boundary.");

        gate.reset();
        unsigned rendered = 0;
        std::int64_t previous = -1;
        for (std::int64_t nanoseconds = 0; nanoseconds < 1000000000; nanoseconds += 10000)
        {
            if (gate.shouldRender(Time(Nanoseconds(nanoseconds))))
            {
                require(previous < 0 || nanoseconds - previous >= 16666667,
                    "Dense startup requests must never shorten the minimum presentation interval.");
                previous = nanoseconds;
                ++rendered;
            }
        }
        require(rendered == 60, "100,000 startup requests in one second must produce exactly 60 images.");

        const Time resumed(Nanoseconds(60000000000));
        require(gate.shouldRender(resumed), "A long graphics stall must not defer the first resumed frame.");
        for (unsigned i = 0; i < 100; ++i)
            require(!gate.shouldRender(resumed), "Resuming after a stall must not enqueue a catch-up burst.");
        gate.reset();
        require(gate.shouldRender(resumed), "Restoring a hidden window or starting a new login presents immediately.");

        // A film asks for an image for each refresh of a faster screen, and the usual limit is back when it has ended.
        const auto after = [&](std::int64_t nanoseconds) { return resumed + Nanoseconds(nanoseconds); };
        const Nanoseconds film(5000000);
        require(!gate.shouldRender(after(4999999), film), "A film's images have a limit too.");
        require(gate.shouldRender(after(5000000), film), "A film's next image does not wait for the 60 Hz boundary.");
        require(gate.shouldRender(after(12000000), film), "Nor does the one after it.");
        require(!gate.shouldRender(after(28666666)), "Without the film the 60 Hz boundary holds again.");
        require(gate.shouldRender(after(28666667)), "It is counted from the film's last image.");

        std::cout << "StartupRenderGate PASS: immediate first frame, safe 60 Hz boundary, dense progress requests, stall recovery, reset, films.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "StartupRenderGate FAIL: " << error.what() << "\n";
        return 1;
    }
}
