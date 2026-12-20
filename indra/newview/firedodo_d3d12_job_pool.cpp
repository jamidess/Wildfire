// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_job_pool.cpp
 * @brief Lock-free work-stealing JobPool implementation with adaptive spin-then-WaitOnAddress
 *        and Windows P-core / anti-power-throttling worker configuration.
 */

#include "firedodo_d3d12_job_pool_internal.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cwchar>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#endif

namespace firedodo_d3d12_cutover
{
    namespace
    {
        thread_local bool tInJobPoolWorkerTask = false;
        thread_local bool tInJobPoolActiveTask = false;

        constexpr std::uint64_t kEpochShift = 32u;
        constexpr std::uint64_t kEpochIncrement = std::uint64_t{1u} << kEpochShift;
        constexpr std::uint64_t kActiveMask = 0xFFFFFFFFull;
        constexpr double kAdaptiveSpinUs = 50.0;

#ifdef _WIN32
        using PfnWaitOnAddress = BOOL(WINAPI*)(
            volatile VOID* Address,
            PVOID CompareAddress,
            SIZE_T AddressSize,
            DWORD dwMilliseconds);
        using PfnWakeByAddressSingle = VOID(WINAPI*)(PVOID Address);
        using PfnWakeByAddressAll = VOID(WINAPI*)(PVOID Address);

        // Windows 10 RS3+ ThreadPowerThrottling ABI (safe under _WIN32_WINNT=0x0601).
        constexpr ULONG kThreadPowerThrottlingClass = 3u;
        constexpr ULONG kThreadPowerThrottlingCurrentVersion = 1u;
        constexpr ULONG kThreadPowerThrottlingExecutionSpeed = 0x1u;

        struct FiredodoThreadPowerThrottlingState
        {
            ULONG Version;
            ULONG ControlMask;
            ULONG StateMask;
        };

        using PfnSetThreadInformation = BOOL(WINAPI*)(
            HANDLE hThread,
            ULONG ThreadInformationClass,
            LPVOID ThreadInformation,
            DWORD ThreadInformationSize);
        using PfnSetThreadDescription = HRESULT(WINAPI*)(
            HANDLE hThread,
            PCWSTR lpThreadDescription);

        struct Win32SyncApi
        {
            PfnWaitOnAddress waitOnAddress = nullptr;
            PfnWakeByAddressSingle wakeSingle = nullptr;
            PfnWakeByAddressAll wakeAll = nullptr;
            PfnSetThreadInformation setThreadInfo = nullptr;
            PfnSetThreadDescription setThreadDesc = nullptr;
            double qpcTicksPerUs = 10.0;

            Win32SyncApi() noexcept
            {
                LARGE_INTEGER freq{};
                if (::QueryPerformanceFrequency(&freq) && freq.QuadPart > 0)
                {
                    qpcTicksPerUs = static_cast<double>(freq.QuadPart) / 1000000.0;
                }

                HMODULE synchMod = ::GetModuleHandleW(L"api-ms-win-core-synch-l1-2-0.dll");
                if (!synchMod)
                {
                    synchMod = ::GetModuleHandleW(L"kernelbase.dll");
                }
                if (!synchMod)
                {
                    synchMod = ::LoadLibraryW(L"kernelbase.dll");
                }
                if (synchMod)
                {
                    waitOnAddress = reinterpret_cast<PfnWaitOnAddress>(
                        ::GetProcAddress(synchMod, "WaitOnAddress"));
                    wakeSingle = reinterpret_cast<PfnWakeByAddressSingle>(
                        ::GetProcAddress(synchMod, "WakeByAddressSingle"));
                    wakeAll = reinterpret_cast<PfnWakeByAddressAll>(
                        ::GetProcAddress(synchMod, "WakeByAddressAll"));
                    if (!waitOnAddress || !wakeSingle || !wakeAll)
                    {
                        waitOnAddress = nullptr;
                        wakeSingle = nullptr;
                        wakeAll = nullptr;
                    }
                }

                if (HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll"))
                {
                    setThreadInfo = reinterpret_cast<PfnSetThreadInformation>(
                        ::GetProcAddress(kernel32, "SetThreadInformation"));
                    setThreadDesc = reinterpret_cast<PfnSetThreadDescription>(
                        ::GetProcAddress(kernel32, "SetThreadDescription"));
                }
            }
        };

        const Win32SyncApi& win32SyncApi() noexcept
        {
            static const Win32SyncApi sApi;
            return sApi;
        }

        inline std::int64_t queryNowTicks() noexcept
        {
            LARGE_INTEGER now{};
            ::QueryPerformanceCounter(&now);
            return static_cast<std::int64_t>(now.QuadPart);
        }

        inline void cpuRelax() noexcept
        {
            _mm_pause();
        }
#else
        inline std::int64_t queryNowTicks() noexcept { return 0; }
        inline void cpuRelax() noexcept {}
#endif

        inline void invokeSafe(JobPoolTaskFn fn, void* ctx, std::size_t idx) noexcept
        {
            if (!fn)
            {
                return;
            }
            try
            {
                fn(ctx, idx);
            }
            catch (...)
            {
            }
        }

        struct PhaseScope
        {
            JobPoolPhaseCallback cb = nullptr;
            void* ctx = nullptr;
            JobPoolPhase phase = JobPoolPhase::Acquire;
            bool active = false;

            PhaseScope(JobPoolPhaseCallback inCb, void* inCtx, JobPoolPhase inPhase) noexcept
                : cb(inCb)
                , ctx(inCtx)
                , phase(inPhase)
                , active(inCb != nullptr)
            {
                if (active)
                {
                    cb(ctx, phase, true);
                }
            }

            void finish() noexcept
            {
                if (active)
                {
                    active = false;
                    cb(ctx, phase, false);
                }
            }

            ~PhaseScope() noexcept
            {
                finish();
            }
        };

        struct WorkerTaskScope
        {
            bool prevWorker = false;
            bool prevActive = false;
            WorkerTaskScope() noexcept
                : prevWorker(tInJobPoolWorkerTask)
                , prevActive(tInJobPoolActiveTask)
            {
                tInJobPoolWorkerTask = true;
                tInJobPoolActiveTask = true;
            }
            ~WorkerTaskScope() noexcept
            {
                tInJobPoolWorkerTask = prevWorker;
                tInJobPoolActiveTask = prevActive;
            }
        };

        struct CallerTaskScope
        {
            bool prevActive = false;
            CallerTaskScope() noexcept
                : prevActive(tInJobPoolActiveTask)
            {
                tInJobPoolActiveTask = true;
            }
            ~CallerTaskScope() noexcept
            {
                tInJobPoolActiveTask = prevActive;
            }
        };
    } // namespace

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // Intentional cache-line padding for lock-free atomics
#endif
    struct FiredodoD3D12JobPool::Impl
    {
        // Packed 64-bit dispatch state:
        //   bits 63..32: epoch (ODD = batch open for workers to enter; EVEN = closed/idle)
        //   bits 31..0 : activeClaimedWorkers (workers currently inside the batch)
        // Only the caller (holding mCallerLock) modifies the upper 32-bit epoch.
        // Workers CAS +1 on the low 32 bits ONLY while epoch is ODD, guaranteeing zero
        // use-after-return on caller-stack task context without ever waiting on idle workers.
        alignas(64) std::atomic<std::uint64_t> mDispatchState{0u};
        alignas(64) std::atomic<std::uint32_t> mNextChunk{0u};
        alignas(64) std::atomic<std::uint32_t> mWakeSeq{0u};
        alignas(64) std::atomic<std::uint32_t> mSleepingWorkers{0u};
        alignas(64) std::atomic<std::uint32_t> mCallerLock{0u};
        alignas(64) std::atomic<std::uint32_t> mWaitingCallers{0u};
        alignas(64) std::atomic<bool> mShutdownRequested{false};

        // Batch fields written ONLY while mCallerLock == 1 and mDispatchState has EVEN epoch & 0 active workers.
        JobPoolTaskFn mTaskFn = nullptr;
        void* mTaskCtx = nullptr;
        std::size_t mTaskBaseOffset = 0u;
        std::uint32_t mTaskCount = 0u;

        // Diagnostic counters.
        std::atomic<std::uint64_t> mTotalJobsExecuted{0u};
        std::atomic<std::uint64_t> mBatchesDispatched{0u};
        std::atomic<std::uint64_t> mWaitOnAddressCalls{0u};
        std::atomic<bool> mWorkerTuningApplied{false};

        // Fallback synchronization if WaitOnAddress is unavailable.
        std::mutex mFallbackMutex;
        std::condition_variable mFallbackWakeCv;
        std::condition_variable mFallbackDoneCv;
        std::condition_variable mFallbackCallerCv;

        std::uint32_t mTotalCores = 1u;
        std::uint32_t mNumWorkers = 0u;
        std::vector<std::thread> mWorkers;

        bool hasWaitOnAddress() const noexcept
        {
#ifdef _WIN32
            return win32SyncApi().waitOnAddress != nullptr;
#else
            return false;
#endif
        }

        void waitAddress32(std::atomic<std::uint32_t>& target, std::uint32_t expected, std::condition_variable& fallbackCv) noexcept
        {
#ifdef _WIN32
            const auto& api = win32SyncApi();
            if (api.waitOnAddress)
            {
                mWaitOnAddressCalls.fetch_add(1u, std::memory_order_relaxed);
                api.waitOnAddress(&target, &expected, sizeof(expected), INFINITE);
                return;
            }
#endif
            std::unique_lock<std::mutex> lk(mFallbackMutex);
            if (target.load(std::memory_order_acquire) == expected)
            {
                fallbackCv.wait(lk);
            }
        }

        void waitAddress64(std::atomic<std::uint64_t>& target, std::uint64_t expected, std::condition_variable& fallbackCv) noexcept
        {
#ifdef _WIN32
            const auto& api = win32SyncApi();
            if (api.waitOnAddress)
            {
                mWaitOnAddressCalls.fetch_add(1u, std::memory_order_relaxed);
                api.waitOnAddress(&target, &expected, sizeof(expected), INFINITE);
                return;
            }
#endif
            std::unique_lock<std::mutex> lk(mFallbackMutex);
            if (target.load(std::memory_order_acquire) == expected)
            {
                fallbackCv.wait(lk);
            }
        }

        void wakeAddressSingle(void* address, std::condition_variable& fallbackCv) noexcept
        {
#ifdef _WIN32
            const auto& api = win32SyncApi();
            if (api.wakeSingle)
            {
                api.wakeSingle(address);
                return;
            }
#endif
            {
                std::lock_guard<std::mutex> lk(mFallbackMutex);
            }
            fallbackCv.notify_one();
        }

        void wakeAddressAll(void* address, std::condition_variable& fallbackCv) noexcept
        {
#ifdef _WIN32
            const auto& api = win32SyncApi();
            if (api.wakeAll)
            {
                api.wakeAll(address);
                return;
            }
#endif
            {
                std::lock_guard<std::mutex> lk(mFallbackMutex);
            }
            fallbackCv.notify_all();
        }

        void acquireCallerLock() noexcept
        {
            std::uint32_t expected = 0u;
            if (mCallerLock.compare_exchange_strong(
                    expected, 1u, std::memory_order_acquire, std::memory_order_relaxed))
            {
                return;
            }

            // Brief spin before parking on WaitOnAddress.
            for (std::uint32_t spin = 0u; spin < 256u; ++spin)
            {
                cpuRelax();
                expected = 0u;
                if (mCallerLock.compare_exchange_weak(
                        expected, 1u, std::memory_order_acquire, std::memory_order_relaxed))
                {
                    return;
                }
            }

            mWaitingCallers.fetch_add(1u, std::memory_order_seq_cst);
            while (true)
            {
                expected = 0u;
                if (mCallerLock.compare_exchange_strong(
                        expected, 1u, std::memory_order_acquire, std::memory_order_relaxed))
                {
                    mWaitingCallers.fetch_sub(1u, std::memory_order_release);
                    return;
                }
                waitAddress32(mCallerLock, 1u, mFallbackCallerCv);
            }
        }

        void releaseCallerLock() noexcept
        {
            mCallerLock.store(0u, std::memory_order_seq_cst);
            if (mWaitingCallers.load(std::memory_order_seq_cst) != 0u)
            {
                wakeAddressSingle(&mCallerLock, mFallbackCallerCv);
            }
        }

        void configureWorkerThreadOsHints(std::uint32_t workerIndex) noexcept
        {
#ifdef _WIN32
            HANDLE currentThread = ::GetCurrentThread();
            bool tuned = false;
            if (::SetThreadPriority(currentThread, THREAD_PRIORITY_ABOVE_NORMAL) != FALSE)
            {
                tuned = true;
            }

            const auto& api = win32SyncApi();
            if (api.setThreadInfo)
            {
                FiredodoThreadPowerThrottlingState throttling{};
                throttling.Version = kThreadPowerThrottlingCurrentVersion;
                throttling.ControlMask = kThreadPowerThrottlingExecutionSpeed;
                throttling.StateMask = 0u; // Explicitly disable EcoQoS / E-core power throttling
                if (api.setThreadInfo(
                        currentThread,
                        kThreadPowerThrottlingClass,
                        &throttling,
                        sizeof(throttling)) != FALSE)
                {
                    tuned = true;
                }
            }
            if (api.setThreadDesc)
            {
                wchar_t nameBuf[48]{};
                std::swprintf(nameBuf, 48, L"FiredodoJobPoolWorker-%u", workerIndex);
                (void)api.setThreadDesc(currentThread, nameBuf);
            }
            if (tuned)
            {
                mWorkerTuningApplied.store(true, std::memory_order_relaxed);
            }
#else
            (void)workerIndex;
#endif
        }

        void workerLoop(std::uint32_t workerIndex) noexcept
        {
            configureWorkerThreadOsHints(workerIndex);
            std::uint32_t lastEnteredEpoch = 0u;
#ifdef _WIN32
            const std::int64_t spinBudgetTicks = static_cast<std::int64_t>(
                std::max(1.0, win32SyncApi().qpcTicksPerUs * kAdaptiveSpinUs));
#else
            const std::int64_t spinBudgetTicks = 0;
#endif

            while (!mShutdownRequested.load(std::memory_order_acquire))
            {
                std::uint64_t state = mDispatchState.load(std::memory_order_acquire);
                std::uint32_t epoch = static_cast<std::uint32_t>(state >> kEpochShift);

                if ((epoch & 1u) == 0u)
                {
                    // Closed epoch observed; reset lastEnteredEpoch to prevent wraparound collisions.
                    lastEnteredEpoch = 0u;
                }

                if ((epoch & 1u) == 1u && epoch != lastEnteredEpoch)
                {
                    bool entered = false;
                    while (true)
                    {
                        epoch = static_cast<std::uint32_t>(state >> kEpochShift);
                        if ((epoch & 1u) == 0u || epoch == lastEnteredEpoch)
                        {
                            break;
                        }
                        if (mDispatchState.compare_exchange_weak(
                                state,
                                state + 1ull,
                                std::memory_order_acq_rel,
                                std::memory_order_acquire))
                        {
                            lastEnteredEpoch = epoch;
                            entered = true;
                            break;
                        }
                    }

                    if (entered)
                    {
                        const JobPoolTaskFn localFn = mTaskFn;
                        const std::size_t localBase = mTaskBaseOffset;
                        void* const localCtx = mTaskCtx;
                        const std::uint32_t localCount = mTaskCount;

                        {
                            WorkerTaskScope scope;
                            while (true)
                            {
                                const std::uint32_t idx =
                                    mNextChunk.fetch_add(1u, std::memory_order_relaxed);
                                if (idx >= localCount)
                                {
                                    break;
                                }
                                invokeSafe(localFn, localCtx, localBase + static_cast<std::size_t>(idx));
                            }
                        }

                        const std::uint64_t after =
                            mDispatchState.fetch_sub(1ull, std::memory_order_acq_rel) - 1ull;
                        if (((after >> kEpochShift) & 1ull) == 0ull && (after & kActiveMask) == 0ull)
                        {
                            wakeAddressAll(&mDispatchState, mFallbackDoneCv);
                        }
                        continue;
                    }
                }

                // Adaptive short spin (~50 us) to absorb rapid consecutive Stage1 dispatches
                // with zero kernel transitions.
                bool wokeDuringSpin = false;
                const std::int64_t spinStart = queryNowTicks();
                for (std::uint32_t iter = 0u; iter < 4096u; ++iter)
                {
                    if (mShutdownRequested.load(std::memory_order_acquire))
                    {
                        wokeDuringSpin = true;
                        break;
                    }
                    const std::uint64_t cur = mDispatchState.load(std::memory_order_acquire);
                    const std::uint32_t curEpoch = static_cast<std::uint32_t>(cur >> kEpochShift);
                    if ((curEpoch & 1u) == 0u)
                    {
                        lastEnteredEpoch = 0u;
                    }
                    else if (curEpoch != lastEnteredEpoch)
                    {
                        wokeDuringSpin = true;
                        break;
                    }
                    cpuRelax();
                    if ((iter & 31u) == 31u)
                    {
#ifdef _WIN32
                        if ((queryNowTicks() - spinStart) >= spinBudgetTicks)
                        {
                            break;
                        }
#else
                        if (iter >= 256u)
                        {
                            break;
                        }
#endif
                    }
                }
                if (wokeDuringSpin)
                {
                    continue;
                }

                // Transition to kernel wait via WaitOnAddress with Dekker seq_cst double-check.
                const std::uint32_t observedSeq = mWakeSeq.load(std::memory_order_seq_cst);
                mSleepingWorkers.fetch_add(1u, std::memory_order_seq_cst);

                const bool stopNow = mShutdownRequested.load(std::memory_order_seq_cst);
                const std::uint32_t seqNow = mWakeSeq.load(std::memory_order_seq_cst);
                const std::uint64_t stateNow = mDispatchState.load(std::memory_order_acquire);
                const std::uint32_t epochNow = static_cast<std::uint32_t>(stateNow >> kEpochShift);
                const bool workReady = ((epochNow & 1u) == 1u) && (epochNow != lastEnteredEpoch);

                if (stopNow || seqNow != observedSeq || workReady)
                {
                    mSleepingWorkers.fetch_sub(1u, std::memory_order_release);
                    continue;
                }

                waitAddress32(mWakeSeq, observedSeq, mFallbackWakeCv);
                mSleepingWorkers.fetch_sub(1u, std::memory_order_release);
            }
        }

        void runSingleChunkBatch(
            std::size_t baseOffset,
            std::uint32_t chunkCount,
            JobPoolTaskFn taskFn,
            void* taskCtx,
            JobPoolPhaseCallback phaseCb,
            void* phaseCtx) noexcept
        {
            PhaseScope acquireScope(phaseCb, phaseCtx, JobPoolPhase::Acquire);
            acquireCallerLock();

            if (mShutdownRequested.load(std::memory_order_acquire) || mNumWorkers == 0u)
            {
                releaseCallerLock();
                acquireScope.finish();
                PhaseScope workScope(phaseCb, phaseCtx, JobPoolPhase::CallerWork);
                for (std::uint32_t i = 0u; i < chunkCount; ++i)
                {
                    invokeSafe(taskFn, taskCtx, baseOffset + static_cast<std::size_t>(i));
                }
                workScope.finish();
                mTotalJobsExecuted.fetch_add(chunkCount, std::memory_order_relaxed);
                return;
            }

            // Publish batch while epoch is EVEN and activeClaimedWorkers == 0.
            mTaskFn = taskFn;
            mTaskCtx = taskCtx;
            mTaskBaseOffset = baseOffset;
            mTaskCount = chunkCount;
            mNextChunk.store(0u, std::memory_order_relaxed);

            const std::uint64_t prevState = mDispatchState.load(std::memory_order_relaxed);
            const std::uint32_t openEpoch = static_cast<std::uint32_t>(prevState >> kEpochShift) + 1u;
            mDispatchState.store(
                static_cast<std::uint64_t>(openEpoch) << kEpochShift,
                std::memory_order_release);
            mWakeSeq.fetch_add(1u, std::memory_order_seq_cst);

            const std::uint32_t sleeping = mSleepingWorkers.load(std::memory_order_seq_cst);
            if (sleeping > 0u)
            {
                const std::uint32_t neededHelpers = chunkCount - 1u;
                if (neededHelpers >= mNumWorkers)
                {
                    wakeAddressAll(&mWakeSeq, mFallbackWakeCv);
                }
                else
                {
                    const std::uint32_t wakeCount = std::min(sleeping, neededHelpers);
                    for (std::uint32_t wi = 0u; wi < wakeCount; ++wi)
                    {
                        wakeAddressSingle(&mWakeSeq, mFallbackWakeCv);
                    }
                }
            }
            mBatchesDispatched.fetch_add(1u, std::memory_order_relaxed);
            acquireScope.finish();

            // Calling thread actively steals chunks alongside workers.
            // CallerTaskScope ensures nested parallelFor() calls on the main thread
            // fall back inline instead of re-acquiring mCallerLock.
            {
                PhaseScope workScope(phaseCb, phaseCtx, JobPoolPhase::CallerWork);
                CallerTaskScope callerScope;
                while (true)
                {
                    const std::uint32_t idx = mNextChunk.fetch_add(1u, std::memory_order_relaxed);
                    if (idx >= chunkCount)
                    {
                        break;
                    }
                    invokeSafe(taskFn, taskCtx, baseOffset + static_cast<std::size_t>(idx));
                }
            }

            // Atomically close the batch (ODD -> EVEN) and read the exact count of workers
            // that entered before close. Idle or preempted workers that never entered are NOT waited on.
            {
                PhaseScope exitScope(phaseCb, phaseCtx, JobPoolPhase::Exit);
                std::uint64_t state =
                    mDispatchState.fetch_add(kEpochIncrement, std::memory_order_acq_rel) + kEpochIncrement;

                if ((state & kActiveMask) != 0ull)
                {
#ifdef _WIN32
                    const std::int64_t spinBudgetTicks = static_cast<std::int64_t>(
                        std::max(1.0, win32SyncApi().qpcTicksPerUs * kAdaptiveSpinUs));
#else
                    const std::int64_t spinBudgetTicks = 0;
#endif
                    const std::int64_t spinStart = queryNowTicks();
                    std::uint32_t spinIter = 0u;
                    while ((state & kActiveMask) != 0ull)
                    {
                        cpuRelax();
                        state = mDispatchState.load(std::memory_order_acquire);
                        if ((state & kActiveMask) == 0ull)
                        {
                            break;
                        }
                        if ((++spinIter & 31u) == 0u)
                        {
#ifdef _WIN32
                            if ((queryNowTicks() - spinStart) >= spinBudgetTicks)
                            {
                                break;
                            }
#else
                            if (spinIter >= 256u)
                            {
                                break;
                            }
#endif
                        }
                    }

                    while ((state & kActiveMask) != 0ull)
                    {
                        waitAddress64(mDispatchState, state, mFallbackDoneCv);
                        state = mDispatchState.load(std::memory_order_acquire);
                    }
                }

                mTaskFn = nullptr;
                mTaskCtx = nullptr;
                mTaskBaseOffset = 0u;
                mTaskCount = 0u;
                releaseCallerLock();
            }

            mTotalJobsExecuted.fetch_add(chunkCount, std::memory_order_relaxed);
        }

        explicit Impl(std::uint32_t requestedTotalCores) noexcept
        {
            const unsigned hw = std::thread::hardware_concurrency();
            const std::uint32_t desired = (requestedTotalCores != 0u)
                ? std::clamp<std::uint32_t>(requestedTotalCores, 1u, 16u)
                : std::clamp<std::uint32_t>(hw ? static_cast<std::uint32_t>(hw) : 8u, 2u, 12u);
            mTotalCores = desired;
            const std::uint32_t bgThreads = (desired > 1u) ? (desired - 1u) : 0u;

            if (bgThreads == 0u)
            {
                mNumWorkers = 0u;
                return;
            }

            try
            {
                mWorkers.reserve(bgThreads);
                for (std::uint32_t ti = 0u; ti < bgThreads; ++ti)
                {
                    mWorkers.emplace_back([this, ti]() { workerLoop(ti); });
                }
                mNumWorkers = static_cast<std::uint32_t>(mWorkers.size());
            }
            catch (...)
            {
                mShutdownRequested.store(true, std::memory_order_seq_cst);
                mWakeSeq.fetch_add(1u, std::memory_order_seq_cst);
                wakeAddressAll(&mWakeSeq, mFallbackWakeCv);
                for (auto& w : mWorkers)
                {
                    if (w.joinable() && w.get_id() != std::this_thread::get_id())
                    {
                        w.join();
                    }
                }
                mWorkers.clear();
                mNumWorkers = 0u;
                mTotalCores = 1u;
            }
        }

        void shutdown() noexcept
        {
            if (tInJobPoolWorkerTask || tInJobPoolActiveTask)
            {
                return;
            }

            std::vector<std::thread> workersToJoin;
            acquireCallerLock();
            if (!mShutdownRequested.load(std::memory_order_acquire))
            {
                mShutdownRequested.store(true, std::memory_order_seq_cst);
                mNumWorkers = 0u;
                workersToJoin.swap(mWorkers);
                mWakeSeq.fetch_add(1u, std::memory_order_seq_cst);
                wakeAddressAll(&mWakeSeq, mFallbackWakeCv);
            }
            releaseCallerLock();

            for (auto& w : workersToJoin)
            {
                if (w.joinable() && w.get_id() != std::this_thread::get_id())
                {
                    w.join();
                }
            }
        }

        ~Impl() noexcept
        {
            shutdown();
        }
    };
#ifdef _MSC_VER
#pragma warning(pop)
#endif

    FiredodoD3D12JobPool::FiredodoD3D12JobPool(std::uint32_t requestedTotalCores) noexcept
        : mImpl(std::make_unique<Impl>(requestedTotalCores))
    {
    }

    FiredodoD3D12JobPool::~FiredodoD3D12JobPool() noexcept
    {
        if (mImpl)
        {
            mImpl->shutdown();
        }
    }

    std::uint32_t FiredodoD3D12JobPool::workerCount() const noexcept
    {
        return mImpl ? mImpl->mTotalCores : 1u;
    }

    std::uint32_t FiredodoD3D12JobPool::backgroundWorkerCount() const noexcept
    {
        return mImpl ? mImpl->mNumWorkers : 0u;
    }

    bool FiredodoD3D12JobPool::isShutdown() const noexcept
    {
        return !mImpl || mImpl->mShutdownRequested.load(std::memory_order_acquire);
    }

    bool FiredodoD3D12JobPool::isRunningOnPoolWorker() const noexcept
    {
        return tInJobPoolWorkerTask;
    }

    void FiredodoD3D12JobPool::shutdown() noexcept
    {
        if (mImpl)
        {
            mImpl->shutdown();
        }
    }

    void FiredodoD3D12JobPool::parallelForRaw(
        std::size_t count,
        JobPoolTaskFn taskFn,
        void* taskCtx,
        JobPoolPhaseCallback phaseCb,
        void* phaseCtx) noexcept
    {
        if (count == 0u || !taskFn)
        {
            return;
        }
        if (!mImpl || count == 1u || tInJobPoolWorkerTask || tInJobPoolActiveTask ||
            mImpl->mShutdownRequested.load(std::memory_order_acquire) ||
            mImpl->mNumWorkers == 0u)
        {
            PhaseScope workScope(phaseCb, phaseCtx, JobPoolPhase::CallerWork);
            CallerTaskScope callerScope;
            for (std::size_t i = 0u; i < count; ++i)
            {
                invokeSafe(taskFn, taskCtx, i);
            }
            workScope.finish();
            if (mImpl)
            {
                mImpl->mTotalJobsExecuted.fetch_add(count, std::memory_order_relaxed);
            }
            return;
        }

        // Partition into uint32_t-sized slices (single batch for all practical counts <= 2^31).
        constexpr std::size_t kMaxBatchChunks = 0x7FFFFFFFu;
        std::size_t offset = 0u;
        while (offset < count)
        {
            const std::size_t rem = count - offset;
            const std::uint32_t slice = static_cast<std::uint32_t>(std::min(rem, kMaxBatchChunks));
            mImpl->runSingleChunkBatch(offset, slice, taskFn, taskCtx, phaseCb, phaseCtx);
            offset += static_cast<std::size_t>(slice);
        }
    }

    std::uint64_t FiredodoD3D12JobPool::totalJobsExecuted() const noexcept
    {
        return mImpl ? mImpl->mTotalJobsExecuted.load(std::memory_order_relaxed) : 0u;
    }

    std::uint64_t FiredodoD3D12JobPool::batchesDispatched() const noexcept
    {
        return mImpl ? mImpl->mBatchesDispatched.load(std::memory_order_relaxed) : 0u;
    }

    std::uint64_t FiredodoD3D12JobPool::waitOnAddressCalls() const noexcept
    {
        return mImpl ? mImpl->mWaitOnAddressCalls.load(std::memory_order_relaxed) : 0u;
    }

    bool FiredodoD3D12JobPool::usingWin32WaitOnAddress() const noexcept
    {
        return mImpl && mImpl->hasWaitOnAddress();
    }

    bool FiredodoD3D12JobPool::workerTuningApplied() const noexcept
    {
        return mImpl && mImpl->mWorkerTuningApplied.load(std::memory_order_relaxed);
    }
} // namespace firedodo_d3d12_cutover
