// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"

#include <array>
#include <chrono>
#include <cstddef>

namespace firedodo_display_geometry
{
    using Clock = std::chrono::steady_clock;

    inline U64 elapsedNs(Clock::time_point start) noexcept
    {
        return static_cast<U64>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
    }

    struct Queues
    {
        std::size_t create = 0;
        std::size_t partition = 0;
        std::size_t drawables = 0;
        std::size_t groups = 0;
    };

    struct Interval
    {
        U32 calls = 0;
        U64 wallNs = 0;
    };

    struct Sample
    {
        U32 viewerFrame = 0;
        bool rebuildRequested = false;
        Queues start, afterGeometry;
        Interval create, partition, geometry, queue, pools;
        Interval avatar, terrain, parcel, other;
        std::size_t queueStart = 0, queueEnd = 0;
        U32 poolVisits = 0, poolsRemoved = 0;
        U32 avatarDirtyUpdates = 0, terrainDirtyUpdates = 0;
    };

    struct ClassicUv1Work
    {
        Interval readyUv;
        Interval exclusiveMatrix;
        Interval overwrite;
        U64 vertices = 0;
        U32 writeBindFailures = 0;
    };

    enum class ClassicUv1Rebuild { Full, UvOnly, Partial, Count };

    struct ClassicUv1Phase
    {
        using Rebuilds = std::array<ClassicUv1Work, static_cast<std::size_t>(ClassicUv1Rebuild::Count)>;
        Rebuilds unrigged, rigged;

        ClassicUv1Work& select(bool weighted, ClassicUv1Rebuild rebuild) noexcept
        {
            return (weighted ? rigged : unrigged)[static_cast<std::size_t>(rebuild)];
        }
    };

    inline thread_local ClassicUv1Phase* currentClassicUv1 = nullptr;

    // A null scope also disarms an enclosing display invocation.
    class ScopedClassicUv1
    {
    public:
        explicit ScopedClassicUv1(ClassicUv1Phase* sample) noexcept : mPrevious(currentClassicUv1)
        {
            if (sample != mPrevious) currentClassicUv1 = sample;
        }

        ~ScopedClassicUv1()
        {
            if (currentClassicUv1 != mPrevious) currentClassicUv1 = mPrevious;
        }

        ScopedClassicUv1(const ScopedClassicUv1&) = delete;
        ScopedClassicUv1& operator=(const ScopedClassicUv1&) = delete;

    private:
        ClassicUv1Phase* mPrevious;
    };

    inline void recordClassicUv1Interval(Interval& interval, Clock::time_point start) noexcept
    {
        interval.wallNs += elapsedNs(start);
        ++interval.calls;
    }

    // Set only across the actual virtual queue call, never around direct updates.
    inline thread_local Sample* currentQueue = nullptr;

    template<typename Work>
    void measure(Sample* sample, Interval Sample::*section, Work&& work)
    {
        if (!sample)
        {
            work();
            return;
        }
        auto& interval = sample->*section;
        const auto start = Clock::now();
        work();
        interval.wallNs += elapsedNs(start);
        ++interval.calls;
    }
}
