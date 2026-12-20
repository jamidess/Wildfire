// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_frame_work_queue.h"

#include <cstdlib>
#include <cstdint>
#include <iostream>
#include <memory>
#include <vector>

namespace
{
void check(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}
}

int main()
{
    using firedodo_frame_work::processQueue;

    // A burst of completed mesh downloads must not all rebuild in one frame.
    std::list<int> queue;
    for (int i = 0; i < 1000; ++i) queue.push_back(i);
    int elapsed = 0;
    int next = 0;
    while (!queue.empty())
    {
        elapsed = 0;
        const auto count = processQueue(queue, [&](int value)
        {
            check(value == next++, "deferred work stays in FIFO order");
            elapsed += 2;
            return true;
        }, [&] { return elapsed >= 5; });
        check(count <= 3, "a frame stops after the item crossing its budget");
    }
    check(next == 1000, "all deferred work eventually completes");

    // An expensive, incomplete drawable cannot keep later ready drawables stuck.
    queue = {1, 2, 3};
    std::vector<int> visited;
    processQueue(queue, [&](int value)
    {
        visited.push_back(value);
        return value != 1;
    }, [] { return true; });
    check(queue == std::list<int>({2, 3, 1}), "incomplete work rotates without being dropped");
    processQueue(queue, [&](int value)
    {
        visited.push_back(value);
        return value != 1;
    }, [] { return false; });
    check(visited == std::vector<int>({1, 2, 3, 1}), "retries do not starve ready work or spin");
    check(queue == std::list<int>({1}), "incomplete work survives until the next frame");

    // Reentrant enqueues during rebuilding cannot turn a frame into an endless drain.
    queue = {1};
    const auto count = processQueue(queue, [&](int value)
    {
        queue.push_back(value + 1);
        return true;
    }, [] { return false; });
    check(count == 1 && queue == std::list<int>({2}), "new work is deferred to the next frame");

    // Deferred drawables must retain their owning reference while waiting.
    auto item = std::make_shared<int>(42);
    std::weak_ptr<int> lifetime = item;
    std::list<std::shared_ptr<int>> owners{item};
    item.reset();
    processQueue(owners, [](const auto&) { return false; }, [] { return true; });
    check(!lifetime.expired(), "deferred work retains ownership");
    processQueue(owners, [](const auto&) { return true; }, [] { return true; });
    check(lifetime.expired(), "completed work releases ownership");

    queue.clear();
    check(processQueue(queue, [](int) { return true; }, [] { return false; }) == 0,
        "an empty queue does no work");

    // Model a long streaming session with varying budgets, costly items,
    // incomplete rebuilds and new arrivals during processing. Every job must
    // finish exactly once, without losing its owning reference while deferred.
    struct Job
    {
        std::size_t id;
        unsigned attemptsLeft;
        unsigned lastFrame = 0;
    };
    constexpr std::size_t totalJobs = 100000;
    std::uint32_t seed = 0x5eeda11u;
    const auto random = [&]()
    {
        seed = seed * 1664525u + 1013904223u;
        return seed;
    };
    std::list<std::shared_ptr<Job>> pending;
    std::vector<std::weak_ptr<Job>> lifetimes;
    std::vector<bool> finished(totalJobs, false);
    std::size_t enqueued = 0;
    std::size_t completed = 0;
    std::size_t attempts = 0;
    const auto enqueue = [&]()
    {
        auto job = std::make_shared<Job>(Job{enqueued++, 1u + random() % 5u});
        pending.push_back(job);
        lifetimes.push_back(job);
    };
    for (unsigned i = 0; i < 1000; ++i) enqueue();
    unsigned frame = 0;
    while (completed < totalJobs)
    {
        ++frame;
        check(frame < totalJobs * 6, "streaming work cannot stall indefinitely");
        if (pending.empty() && enqueued < totalJobs) enqueue();
        const auto entryCount = pending.size();
        const unsigned budget = frame % 11u == 0 ? 0u : 50u + random() % 151u;
        unsigned elapsedWork = 0;
        const auto visitedCount = processQueue(pending, [&](const auto& job)
        {
            check(job->lastFrame != frame, "no job is retried twice in one frame");
            check(!finished[job->id], "completed work cannot run again");
            job->lastFrame = frame;
            elapsedWork += 1u + random() % 17u;
            ++attempts;
            if (enqueued < totalJobs && random() % 3u == 0) enqueue();
            if (--job->attemptsLeft != 0) return false;
            finished[job->id] = true;
            ++completed;
            return true;
        }, [&] { return elapsedWork >= budget; });
        check(visitedCount > 0 && visitedCount <= entryCount,
            "every frame progresses within its entry work bound");
        check(elapsedWork <= budget + 17u,
            "a budget can overrun by at most one indivisible item");
    }
    check(enqueued == totalJobs && pending.empty(), "all streaming arrivals complete");
    for (const auto& jobLifetime : lifetimes)
        check(jobLifetime.expired(), "completed streaming jobs release ownership");
    std::cout << "Streaming stress PASS: jobs=" << completed << " attempts=" << attempts
              << " frames=" << frame << '\n';
    std::cout << "Frame work queue tests PASS\n";
}
