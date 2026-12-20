// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_render_packet_internal.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

namespace firedodo_frame_pacing
{
    inline std::atomic<double> sLastWaitableMs{0.0};
    inline std::atomic<double> sLastPresentMs{0.0};
    inline std::atomic<double> sLastReflexSleepMs{0.0};
} // namespace firedodo_frame_pacing

class FiredodoRenderThread
{
public:
    static constexpr std::size_t kRingSlots = FiredodoRenderFrameRing::kSlotCount;
    using ExecuteCallback = std::function<bool(FiredodoRenderFramePacket&)>;

    FiredodoRenderThread() = default;
    ~FiredodoRenderThread()
    {
        shutdown();
    }

    FiredodoRenderThread(const FiredodoRenderThread&) = delete;
    FiredodoRenderThread& operator=(const FiredodoRenderThread&) = delete;

    void setExecutor(ExecuteCallback cb)
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mExecutor = static_cast<ExecuteCallback&&>(cb);
    }

    bool ensureStarted()
    {
        std::unique_lock<std::mutex> lock(mMutex);
        if (mRunning)
        {
            return true;
        }
        mStopRequested = false;
        mWorker = std::thread(&FiredodoRenderThread::workerLoop, this);
        mRunning = true;
        mCvStarted.wait(lock, [this]() noexcept { return mWorkerLoopEntered; });
        return true;
    }

    FiredodoRenderFramePacket* acquireWriteSlot()
    {
        std::unique_lock<std::mutex> lock(mMutex);
        if (!mRunning || mStopRequested)
        {
            return nullptr;
        }
        mCvSpaceAvailable.wait(lock, [this]() noexcept {
            return mStopRequested || mInflightCount < kRingSlots;
        });
        if (mStopRequested)
        {
            return nullptr;
        }
        const std::size_t slotIdx = mWriteCursor % kRingSlots;
        FiredodoRenderFramePacket& pkt = mRing.slots[slotIdx];
        pkt.beginReuse(static_cast<std::uint32_t>(slotIdx));
        return &pkt;
    }

    std::uint64_t submitWriteSlot(FiredodoRenderFramePacket* pkt)
    {
        if (!pkt)
        {
            return 0u;
        }
        std::uint64_t assignedId = 0u;
        bool needSyncWait = false;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (!mRunning || mStopRequested)
            {
                return 0u;
            }
            assignedId = ++mSubmittedSeq;
            pkt->frameId = assignedId;
            pkt->valid = true;
            needSyncWait = pkt->synchronousWait;
            const std::size_t slotIdx = static_cast<std::size_t>(pkt->slotIndex % kRingSlots);
            mSlotOccupied[slotIdx] = true;
            mWriteCursor = (mWriteCursor + 1u) % kRingSlots;
            ++mInflightCount;
            mSubmittedCountAtomic.store(mSubmittedSeq, std::memory_order_release);
        }
        mCvWorkAvailable.notify_one();
        if (needSyncWait)
        {
            waitForFrame(assignedId);
        }
        return assignedId;
    }

    void waitForFrame(std::uint64_t frameId)
    {
        if (frameId == 0u)
        {
            return;
        }
        if (isOnRenderThread())
        {
            return;
        }
        std::unique_lock<std::mutex> lock(mMutex);
        mCvFrameCompleted.wait(lock, [this, frameId]() noexcept {
            return mCompletedSeq >= frameId || (!mRunning && mInflightCount == 0u);
        });
    }

    void flush()
    {
        if (isOnRenderThread())
        {
            return;
        }
        std::unique_lock<std::mutex> lock(mMutex);
        ++mFlushCount;
        const std::uint64_t target = mSubmittedSeq;
        if (target == 0u || (mCompletedSeq >= target && mInflightCount == 0u))
        {
            return;
        }
        mCvFrameCompleted.wait(lock, [this, target]() noexcept {
            return (mCompletedSeq >= target && mInflightCount == 0u) ||
                   (!mRunning && mInflightCount == 0u);
        });
    }

    void shutdown()
    {
        std::thread toJoin;
        {
            std::unique_lock<std::mutex> lock(mMutex);
            if (!mRunning && !mWorker.joinable())
            {
                return;
            }
            mStopRequested = true;
            mCvWorkAvailable.notify_all();
            mCvSpaceAvailable.notify_all();
            toJoin = std::move(mWorker);
        }
        if (toJoin.joinable())
        {
            if (toJoin.get_id() != std::this_thread::get_id())
            {
                toJoin.join();
            }
            else
            {
                toJoin.detach();
            }
        }
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mRunning = false;
            mWorkerLoopEntered = false;
            mWorkerThreadId = std::thread::id{};
            mInflightCount = 0u;
            mWriteCursor = 0u;
            mReadCursor = 0u;
            mSlotOccupied.fill(false);
        }
        mCvFrameCompleted.notify_all();
        mCvSpaceAvailable.notify_all();
    }

    bool isRunning() const noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return mRunning;
    }

    bool isOnRenderThread() const noexcept
    {
        const std::thread::id cur = std::this_thread::get_id();
        std::lock_guard<std::mutex> lock(mMutex);
        return mRunning && mWorkerLoopEntered && cur == mWorkerThreadId;
    }

    std::thread::id workerThreadId() const noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return mWorkerThreadId;
    }

    std::uint64_t submittedCount() const noexcept
    {
        return mSubmittedCountAtomic.load(std::memory_order_acquire);
    }

    std::uint64_t completedCount() const noexcept
    {
        return mCompletedCountAtomic.load(std::memory_order_acquire);
    }

    std::size_t inflightCount() const noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return mInflightCount;
    }

    std::uint64_t flushCount() const noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return mFlushCount;
    }

private:
    void workerLoop()
    {
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mWorkerThreadId = std::this_thread::get_id();
            mWorkerLoopEntered = true;
        }
        mCvStarted.notify_all();

        for (;;)
        {
            FiredodoRenderFramePacket* pkt = nullptr;
            ExecuteCallback execCopy;
            std::size_t slotIdx = 0u;
            {
                std::unique_lock<std::mutex> lock(mMutex);
                mCvWorkAvailable.wait(lock, [this]() noexcept {
                    return mInflightCount > 0u || mStopRequested;
                });
                if (mInflightCount == 0u && mStopRequested)
                {
                    break;
                }
                slotIdx = mReadCursor % kRingSlots;
                if (!mSlotOccupied[slotIdx])
                {
                    continue;
                }
                pkt = &mRing.slots[slotIdx];
                execCopy = mExecutor;
            }

            bool ok = false;
            if (pkt && execCopy)
            {
                try
                {
                    ok = execCopy(*pkt);
                }
                catch (...)
                {
                    ok = false;
                }
            }
            if (pkt)
            {
                pkt->executionSucceeded = ok;
            }

            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (pkt && pkt->frameId > mCompletedSeq)
                {
                    mCompletedSeq = pkt->frameId;
                }
                mCompletedCountAtomic.store(mCompletedSeq, std::memory_order_release);
                mSlotOccupied[slotIdx] = false;
                mReadCursor = (mReadCursor + 1u) % kRingSlots;
                if (mInflightCount > 0u)
                {
                    --mInflightCount;
                }
            }
            mCvFrameCompleted.notify_all();
            mCvSpaceAvailable.notify_one();
        }
    }

    mutable std::mutex mMutex;
    std::condition_variable mCvStarted;
    std::condition_variable mCvWorkAvailable;
    std::condition_variable mCvSpaceAvailable;
    std::condition_variable mCvFrameCompleted;

    std::thread mWorker;
    std::thread::id mWorkerThreadId{};
    bool mRunning = false;
    bool mWorkerLoopEntered = false;
    bool mStopRequested = false;

    FiredodoRenderFrameRing mRing{};
    std::array<bool, kRingSlots> mSlotOccupied{};
    std::size_t mWriteCursor = 0u;
    std::size_t mReadCursor = 0u;
    std::size_t mInflightCount = 0u;
    std::uint64_t mSubmittedSeq = 0u;
    std::uint64_t mCompletedSeq = 0u;
    std::uint64_t mFlushCount = 0u;
    std::atomic<std::uint64_t> mSubmittedCountAtomic{0u};
    std::atomic<std::uint64_t> mCompletedCountAtomic{0u};
    ExecuteCallback mExecutor;
};
