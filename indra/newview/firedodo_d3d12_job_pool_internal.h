// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_job_pool_internal.h
 * @brief Lock-free work-stealing job pool for Direct Native D3D12 Stage1 and CPU offload.
 *
 * Internal header (excluded from FIREDODO_VIEWER_HEADER_ABI_ID per scripts/firedodo_source_id.py).
 * Isolates all Win32 synchronization, WaitOnAddress resolution, and worker thread tuning
 * inside firedodo_d3d12_job_pool.cpp so callers pay zero OS/mutex header overhead.
 */

#ifndef FIREDODO_D3D12_JOB_POOL_INTERNAL_H
#define FIREDODO_D3D12_JOB_POOL_INTERNAL_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace firedodo_d3d12_cutover
{
    enum class JobPoolPhase : std::uint8_t
    {
        Acquire = 0u,
        CallerWork = 1u,
        Exit = 2u
    };

    using JobPoolTaskFn = void (*)(void* ctx, std::size_t idx);
    using JobPoolPhaseCallback = void (*)(void* ctx, JobPoolPhase phase, bool begin) noexcept;

    class FiredodoD3D12JobPool
    {
    public:
        explicit FiredodoD3D12JobPool(std::uint32_t requestedTotalCores = 0u) noexcept;
        ~FiredodoD3D12JobPool() noexcept;

        FiredodoD3D12JobPool(const FiredodoD3D12JobPool&) = delete;
        FiredodoD3D12JobPool& operator=(const FiredodoD3D12JobPool&) = delete;

        std::uint32_t workerCount() const noexcept;
        std::uint32_t backgroundWorkerCount() const noexcept;
        bool isShutdown() const noexcept;
        bool isRunningOnPoolWorker() const noexcept;

        void shutdown() noexcept;

        void parallelForRaw(
            std::size_t count,
            JobPoolTaskFn taskFn,
            void* taskCtx,
            JobPoolPhaseCallback phaseCb = nullptr,
            void* phaseCtx = nullptr) noexcept;

        template <typename Fn>
        void parallelFor(
            std::size_t count,
            Fn&& fn,
            JobPoolPhaseCallback phaseCb = nullptr,
            void* phaseCtx = nullptr) noexcept
        {
            if (count == 0u)
            {
                return;
            }
            using CallableT = typename std::remove_reference<Fn>::type;
            const JobPoolTaskFn thunk = [](void* ctx, std::size_t idx) {
                (*static_cast<CallableT*>(ctx))(idx);
            };
            void* const ctx = const_cast<void*>(static_cast<const void*>(std::addressof(fn)));
            parallelForRaw(count, thunk, ctx, phaseCb, phaseCtx);
        }

        // Lightweight diagnostic counters for unit tests and telemetry.
        std::uint64_t totalJobsExecuted() const noexcept;
        std::uint64_t batchesDispatched() const noexcept;
        std::uint64_t waitOnAddressCalls() const noexcept;
        bool usingWin32WaitOnAddress() const noexcept;
        bool workerTuningApplied() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
} // namespace firedodo_d3d12_cutover

#endif // FIREDODO_D3D12_JOB_POOL_INTERNAL_H
