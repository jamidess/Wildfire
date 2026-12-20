// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace firedodo_step2a_raw
{
enum class Stage
{
    AssetLookup,
    DiskCandidateProbe,
    GpuRouteClassify,
    GpuOwnedCopy,
    GpuQueue,
    CpuOwnedCopy,
    CpuQueue,
    InlineCpuClassify,
    InlineCpuEncode,
    InlineDiskWrite,
    Count
};

inline constexpr std::array stageNames{
    "assetLookup", "diskCandidateProbe", "gpuRouteClassify", "gpuOwnedCopy", "gpuQueue",
    "cpuOwnedCopy", "cpuQueue", "inlineCpuClassify", "inlineCpuEncode", "inlineDiskWrite"};

struct StageWork
{
    std::uint64_t ns = 0;
    std::uint64_t bytes = 0;
    std::uint32_t calls = 0;
    std::uint32_t inserted = 0;
    std::uint32_t replaced = 0;
    std::uint32_t kept = 0;
    std::uint32_t reusedAllocations = 0;
};

using Work = std::array<StageWork, static_cast<std::size_t>(Stage::Count)>;
inline thread_local Work* active = nullptr;

struct Pending
{
    const void* state = nullptr;
    std::uint64_t serial = 0;
    std::uint32_t viewerFrame = 0;
    std::uint32_t attempts = 0;
    std::uint64_t bytes = 0;
    Work work{};
};
inline thread_local Pending pending;

class ScopedOffer
{
public:
    explicit ScopedOffer(Work* work) noexcept : mPrevious(active)
    {
        if (work) active = work;
    }
    ~ScopedOffer() { if (active != mPrevious) active = mPrevious; }
private:
    Work* mPrevious;
};

class Span
{
public:
    explicit Span(Stage stage) noexcept
        : mWork(active ? &(*active)[static_cast<std::size_t>(stage)] : nullptr)
    {
        if (mWork)
        {
            ++mWork->calls;
            mStart = Clock::now();
        }
    }
    ~Span() { finish(); }

    void finish() noexcept
    {
        if (mWork)
        {
            const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - mStart);
            mWork->ns += static_cast<std::uint64_t>(elapsed.count());
            mWork = nullptr;
        }
    }
    void copied(std::uint64_t bytes) noexcept { if (mWork) mWork->bytes += bytes; }
    void inserted() noexcept { if (mWork) ++mWork->inserted; }
    void replaced() noexcept { if (mWork) ++mWork->replaced; }
    void kept() noexcept { if (mWork) ++mWork->kept; }
    void reusedAllocation() noexcept { if (mWork) ++mWork->reusedAllocations; }

private:
    using Clock = std::chrono::steady_clock;
    StageWork* mWork;
    Clock::time_point mStart{};
};
}
