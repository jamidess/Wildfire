// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_reserved_arena_internal.h
 * @brief Paket D2 (ARCH C2 + Gap G5/G6): D3D12 Reserved Tiled Buffer Arena backed by
 *        incremental 16/32 MiB ID3D12Heap chunks via UpdateTileMappings.
 *
 * Eliminates 2x peak VRAM spikes and full-buffer CopyBufferRegion copies during rigged
 * bind/index/skinned arena growth and shrink while preserving 100% clean fallback to
 * committed buffers when tiledResourcesTier == 0 or FIREDODO_D3D12_RESERVED_RIGGED_ARENA=0.
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <d3d12.h>
#endif

#include "firedodo_d3d12_residency_guard_internal.h"

namespace firedodo_d3d12_reserved_arena
{
    inline constexpr std::uint64_t kTileBytes = 65536ull; // D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT
    inline constexpr std::uint64_t kMinChunkBytes = 1024ull * 1024ull; // 1 MiB (16 tiles)
    inline constexpr std::uint64_t kLargeArenaChunkBytes = 32ull * 1024ull * 1024ull; // 32 MiB (512 tiles)
    inline constexpr std::uint64_t kMediumArenaChunkBytes = 16ull * 1024ull * 1024ull; // 16 MiB (256 tiles)
    inline constexpr std::uint64_t kMaxVirtualBufferBytes = 2048ull * 1024ull * 1024ull - kTileBytes;
    // Round 57 (Gap G5/G6 + ARCH C2 part 2): Reserved Tiled Static Arena virtual caps (fit in U32).
    // Covers full kMaxStaticArenaVerts (32M * 36 B = 1.07 GiB) and kMaxStaticArenaIndices (128M * 4 B = 488 MiB).
    inline constexpr std::uint64_t kStaticVbVirtualCapBytes = 1152ull * 1024ull * 1024ull; // 1152 MiB
    inline constexpr std::uint64_t kStaticIbVirtualCapBytes = 512ull * 1024ull * 1024ull;  // 512 MiB

    [[nodiscard]] inline std::uint64_t alignUpTileBytes(std::uint64_t bytes) noexcept
    {
        if (bytes == 0u) return 0u;
        const std::uint64_t aligned = (bytes + (kTileBytes - 1ull)) & ~(kTileBytes - 1ull);
        return (aligned < bytes) ? kMaxVirtualBufferBytes : std::min<std::uint64_t>(aligned, kMaxVirtualBufferBytes);
    }

    [[nodiscard]] inline std::uint64_t normalizeChunkBytes(std::uint64_t chunkBytes) noexcept
    {
        return alignUpTileBytes(std::max<std::uint64_t>(chunkBytes, kMinChunkBytes));
    }

    [[nodiscard]] inline std::uint32_t computeCommittedChunksForBytes(
        std::uint64_t wantBytes,
        std::uint64_t virtualCapBytes,
        std::uint64_t chunkBytes) noexcept
    {
        if (wantBytes == 0u || virtualCapBytes == 0u)
        {
            return 0u;
        }
        const std::uint64_t normChunk = normalizeChunkBytes(chunkBytes);
        const std::uint64_t clampedWant = std::min<std::uint64_t>(alignUpTileBytes(wantBytes), virtualCapBytes);
        const std::uint64_t chunks = (clampedWant + normChunk - 1ull) / normChunk;
        const std::uint64_t maxChunks = (virtualCapBytes + normChunk - 1ull) / normChunk;
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(chunks, maxChunks));
    }

    [[nodiscard]] inline bool computeReservedTileRangeForChunk(
        std::uint32_t chunkIdx,
        std::uint64_t virtualCapBytes,
        std::uint64_t chunkBytes,
        std::uint32_t& outStartTile,
        std::uint32_t& outTileCount) noexcept
    {
        outStartTile = 0u;
        outTileCount = 0u;
        const std::uint64_t normVirt = alignUpTileBytes(virtualCapBytes);
        const std::uint64_t normChunk = normalizeChunkBytes(chunkBytes);
        if (normVirt == 0u || normChunk == 0u)
        {
            return false;
        }
        const std::uint64_t startByte = static_cast<std::uint64_t>(chunkIdx) * normChunk;
        if (startByte >= normVirt)
        {
            return false;
        }
        const std::uint64_t endByte = std::min<std::uint64_t>(startByte + normChunk, normVirt);
        const std::uint64_t startTile64 = startByte / kTileBytes;
        const std::uint64_t tileCount64 = (endByte - startByte) / kTileBytes;
        if (tileCount64 == 0u || startTile64 > 0xFFFFFFFFull || tileCount64 > 0xFFFFFFFFull)
        {
            return false;
        }
        outStartTile = static_cast<std::uint32_t>(startTile64);
        outTileCount = static_cast<std::uint32_t>(tileCount64);
        return true;
    }

    // Default ON when tiledResourcesTier >= 1 unless FIREDODO_D3D12_RESERVED_RIGGED_ARENA=0.
    [[nodiscard]] inline bool isReservedRiggedArenaEnvEnabled(std::uint32_t tiledResourcesTier) noexcept
    {
        if (tiledResourcesTier < 1u)
        {
            return false;
        }
        static std::atomic<int> sCachedEnv{-1};
        int val = sCachedEnv.load(std::memory_order_relaxed);
        if (val < 0)
        {
            val = 1;
#if defined(_WIN32)
            char envBuf[16] = {};
            const DWORD envLen = GetEnvironmentVariableA("FIREDODO_D3D12_RESERVED_RIGGED_ARENA", envBuf, static_cast<DWORD>(sizeof(envBuf)));
            if (envLen > 0u && envBuf[0] != '\0')
            {
                val = (envBuf[0] == '0' || envBuf[0] == 'f' || envBuf[0] == 'F' || envBuf[0] == 'n' || envBuf[0] == 'N') ? 0 : 1;
            }
#else
            const char* env = std::getenv("FIREDODO_D3D12_RESERVED_RIGGED_ARENA");
            if (env && env[0] != '\0')
            {
                val = (env[0] == '0' || env[0] == 'f' || env[0] == 'F' || env[0] == 'n' || env[0] == 'N') ? 0 : 1;
            }
#endif
            sCachedEnv.store(val, std::memory_order_relaxed);
        }
        return val != 0;
    }

    // Round 57: Default ON when tiledResourcesTier >= 1 unless FIREDODO_D3D12_RESERVED_STATIC_ARENA=0.
    [[nodiscard]] inline bool isReservedStaticArenaEnvEnabled(std::uint32_t tiledResourcesTier) noexcept
    {
        if (tiledResourcesTier < 1u)
        {
            return false;
        }
        static std::atomic<int> sCachedEnv{-1};
        int val = sCachedEnv.load(std::memory_order_relaxed);
        if (val < 0)
        {
            val = 1;
#if defined(_WIN32)
            char envBuf[16] = {};
            const DWORD envLen = GetEnvironmentVariableA("FIREDODO_D3D12_RESERVED_STATIC_ARENA", envBuf, static_cast<DWORD>(sizeof(envBuf)));
            if (envLen > 0u && envBuf[0] != '\0')
            {
                val = (envBuf[0] == '0' || envBuf[0] == 'f' || envBuf[0] == 'F' || envBuf[0] == 'n' || envBuf[0] == 'N') ? 0 : 1;
            }
#else
            const char* env = std::getenv("FIREDODO_D3D12_RESERVED_STATIC_ARENA");
            if (env && env[0] != '\0')
            {
                val = (env[0] == '0' || env[0] == 'f' || env[0] == 'F' || env[0] == 'n' || env[0] == 'N') ? 0 : 1;
            }
#endif
            sCachedEnv.store(val, std::memory_order_relaxed);
        }
        return val != 0;
    }

    struct ReservedArenaTelemetry
    {
        std::atomic<std::uint32_t> activeArenas{0u};
        std::atomic<std::uint64_t> reservedVirtualBytes{0u};
        std::atomic<std::uint64_t> committedHeapBytes{0u};
        std::atomic<std::uint64_t> inPlaceGrowOps{0u};
        std::atomic<std::uint64_t> inPlaceGrowHeapBytes{0u};
        std::atomic<std::uint64_t> tailTrimOps{0u};
        std::atomic<std::uint64_t> tailTrimFreedBytes{0u};
        std::atomic<std::uint64_t> compactionInPlaceOps{0u};
        std::atomic<std::uint64_t> asyncSpareHeapHits{0u};
        std::atomic<std::uint64_t> syncHeapCreates{0u};
    };

    inline ReservedArenaTelemetry sReservedArenaTelemetry{};
    inline ReservedArenaTelemetry sReservedStaticArenaTelemetry{};

    // Paket L: Prefetch the next 16/32 MiB reserved-arena heap chunk on a background worker
    // once an active arena reaches 70% fill (or within half a chunk of its committed ceiling)
    // so StaticArenaPrepare / GpuSkinPrepare pop an already-resident ID3D12Heap* in <0.01 ms
    // instead of stalling 40-70 ms on synchronous CreateHeap + EnqueueMakeResident.
    [[nodiscard]] inline bool shouldPrefetchNextReservedChunk(
        std::uint64_t usedBytes,
        std::uint64_t committedBytes,
        std::uint64_t virtualCapBytes,
        std::uint64_t chunkBytes) noexcept
    {
        if (committedBytes == 0u || committedBytes >= virtualCapBytes || chunkBytes == 0u)
        {
            return false;
        }
        if (usedBytes >= committedBytes)
        {
            return true;
        }
        const std::uint64_t remainingBytes = committedBytes - usedBytes;
        if (remainingBytes <= (chunkBytes / 2u))
        {
            return true;
        }
        return (usedBytes * 100ull) >= (committedBytes * 70ull);
    }

    inline void noteCompactionInPlaceOp() noexcept
    {
        sReservedArenaTelemetry.compactionInPlaceOps.fetch_add(1u, std::memory_order_relaxed);
    }

    inline void noteStaticCompactionInPlaceOp() noexcept
    {
        sReservedStaticArenaTelemetry.compactionInPlaceOps.fetch_add(1u, std::memory_order_relaxed);
    }

#if defined(_WIN32)
    class ReservedHeapPreallocPool
    {
    public:
        static constexpr std::size_t kBucketCount = 2u; // 0 = 16 MiB, 1 = 32 MiB

        ReservedHeapPreallocPool() = default;
        ReservedHeapPreallocPool(const ReservedHeapPreallocPool&) = delete;
        ReservedHeapPreallocPool& operator=(const ReservedHeapPreallocPool&) = delete;

        ~ReservedHeapPreallocPool()
        {
            ID3D12Heap* dropHeaps[kBucketCount] = {};
            ID3D12Device* dropDev = nullptr;
            std::thread detachWorker;
            {
                std::lock_guard<std::mutex> lk(mMutex);
                mStop = true;
                dropDev = mRequestedDev;
                mRequestedDev = nullptr;
                for (std::size_t bi = 0u; bi < kBucketCount; ++bi)
                {
                    mWantSpare[bi] = false;
                    dropHeaps[bi] = mReadyHeap[bi];
                    mReadyHeap[bi] = nullptr;
                    mReadyDev[bi] = nullptr;
                }
                if (mWorker.joinable())
                {
                    detachWorker = std::move(mWorker);
                }
                mWorkerStarted = false;
            }
            mCv.notify_all();
            if (detachWorker.joinable())
            {
                detachWorker.detach();
            }
            for (std::size_t bi = 0u; bi < kBucketCount; ++bi)
            {
                if (dropHeaps[bi]) dropHeaps[bi]->Release();
            }
            if (dropDev) dropDev->Release();
        }

        static int bucketForChunkBytes(std::uint64_t chunkBytes) noexcept
        {
            if (chunkBytes == kMediumArenaChunkBytes) return 0;
            if (chunkBytes == kLargeArenaChunkBytes) return 1;
            return -1;
        }

        static std::uint64_t chunkBytesForBucket(std::size_t bi) noexcept
        {
            return (bi == 0u) ? kMediumArenaChunkBytes : kLargeArenaChunkBytes;
        }

        void requestSpareHeap(ID3D12Device* dev, std::uint64_t chunkBytes) noexcept
        {
            const int b = bucketForChunkBytes(chunkBytes);
            if (!dev || b < 0)
            {
                return;
            }
            const std::size_t bi = static_cast<std::size_t>(b);
            ID3D12Heap* staleHeaps[kBucketCount] = {};
            ID3D12Device* staleDev = nullptr;
            bool shouldNotify = false;
            const auto now = std::chrono::steady_clock::now();
            {
                std::lock_guard<std::mutex> lk(mMutex);
                if (mWorkerFailed)
                {
                    return;
                }
                if (mRequestedDev == dev && mReadyHeap[bi] != nullptr && mReadyDev[bi] == dev)
                {
                    return;
                }
                if (mRequestedDev == dev && now < mDeniedCooldownUntil[bi])
                {
                    return;
                }
                if (!mWorkerStarted)
                {
                    mStop = false;
                    try
                    {
                        mWorker = std::thread(&ReservedHeapPreallocPool::workerMain, this);
                        mWorkerStarted = true;
                    }
                    catch (...)
                    {
                        mWorkerFailed = true;
                        return;
                    }
                }
                if (mRequestedDev != dev)
                {
                    staleDev = mRequestedDev;
                    mRequestedDev = dev;
                    mRequestedDev->AddRef();
                    for (std::size_t i = 0u; i < kBucketCount; ++i)
                    {
                        staleHeaps[i] = mReadyHeap[i];
                        mReadyHeap[i] = nullptr;
                        mReadyDev[i] = nullptr;
                        mWantSpare[i] = false;
                        mDeniedCooldownUntil[i] = std::chrono::steady_clock::time_point{};
                    }
                }
                if (!mReadyHeap[bi])
                {
                    mWantSpare[bi] = true;
                    if (!mCreating[bi])
                    {
                        shouldNotify = true;
                    }
                }
            }
            if (shouldNotify)
            {
                mCv.notify_one();
            }
            for (std::size_t i = 0u; i < kBucketCount; ++i)
            {
                if (staleHeaps[i]) staleHeaps[i]->Release();
            }
            if (staleDev)
            {
                staleDev->Release();
            }
        }

        [[nodiscard]] ID3D12Heap* takeSpareHeap(ID3D12Device* dev, std::uint64_t chunkBytes) noexcept
        {
            const int b = bucketForChunkBytes(chunkBytes);
            if (!dev || b < 0)
            {
                return nullptr;
            }
            const std::size_t bi = static_cast<std::size_t>(b);
            ID3D12Heap* outHeap = nullptr;
            ID3D12Heap* staleHeap = nullptr;
            {
                std::lock_guard<std::mutex> lk(mMutex);
                if (mReadyHeap[bi])
                {
                    if (mReadyDev[bi] == dev)
                    {
                        outHeap = mReadyHeap[bi];
                    }
                    else
                    {
                        staleHeap = mReadyHeap[bi];
                    }
                    mReadyHeap[bi] = nullptr;
                    mReadyDev[bi] = nullptr;
                }
            }
            if (staleHeap)
            {
                staleHeap->Release();
            }
            return outHeap;
        }

        void clearSparesAndCancelRequests() noexcept
        {
            ID3D12Heap* dropHeaps[kBucketCount] = {};
            ID3D12Device* dropDev = nullptr;
            {
                std::lock_guard<std::mutex> lk(mMutex);
                dropDev = mRequestedDev;
                mRequestedDev = nullptr;
                for (std::size_t bi = 0u; bi < kBucketCount; ++bi)
                {
                    mWantSpare[bi] = false;
                    dropHeaps[bi] = mReadyHeap[bi];
                    mReadyHeap[bi] = nullptr;
                    mReadyDev[bi] = nullptr;
                }
            }
            for (std::size_t bi = 0u; bi < kBucketCount; ++bi)
            {
                if (dropHeaps[bi]) dropHeaps[bi]->Release();
            }
            if (dropDev)
            {
                dropDev->Release();
            }
        }

        void shutdownAndJoin() noexcept
        {
            ID3D12Heap* dropHeaps[kBucketCount] = {};
            ID3D12Device* dropDev = nullptr;
            std::thread joinWorker;
            {
                std::lock_guard<std::mutex> lk(mMutex);
                mStop = true;
                dropDev = mRequestedDev;
                mRequestedDev = nullptr;
                for (std::size_t bi = 0u; bi < kBucketCount; ++bi)
                {
                    mWantSpare[bi] = false;
                    dropHeaps[bi] = mReadyHeap[bi];
                    mReadyHeap[bi] = nullptr;
                    mReadyDev[bi] = nullptr;
                }
                if (mWorker.joinable())
                {
                    joinWorker = std::move(mWorker);
                }
                mWorkerStarted = false;
            }
            mCv.notify_all();
            if (joinWorker.joinable())
            {
                try
                {
                    joinWorker.join();
                }
                catch (...)
                {
                }
            }
            for (std::size_t bi = 0u; bi < kBucketCount; ++bi)
            {
                if (dropHeaps[bi]) dropHeaps[bi]->Release();
            }
            if (dropDev)
            {
                dropDev->Release();
            }
        }

    private:
        void workerMain() noexcept
        {
            for (;;)
            {
                ID3D12Device* dev = nullptr;
                std::size_t pick = kBucketCount;
                {
                    std::unique_lock<std::mutex> lk(mMutex);
                    mCv.wait(lk, [&]() {
                        if (mStop) return true;
                        if (!mRequestedDev) return false;
                        for (std::size_t bi = 0u; bi < kBucketCount; ++bi)
                        {
                            if (mWantSpare[bi] && !mReadyHeap[bi] && !mCreating[bi])
                            {
                                return true;
                            }
                        }
                        return false;
                    });
                    if (mStop)
                    {
                        return;
                    }
                    for (std::size_t bi = 0u; bi < kBucketCount; ++bi)
                    {
                        if (mWantSpare[bi] && !mReadyHeap[bi] && !mCreating[bi])
                        {
                            pick = bi;
                            break;
                        }
                    }
                    if (pick >= kBucketCount || !mRequestedDev)
                    {
                        continue;
                    }
                    dev = mRequestedDev;
                    dev->AddRef();
                    mWantSpare[pick] = false;
                    mCreating[pick] = true;
                }

                D3D12_HEAP_DESC hd{};
                hd.SizeInBytes = chunkBytesForBucket(pick);
                hd.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
                hd.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
                hd.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
                hd.Properties.CreationNodeMask = 1u;
                hd.Properties.VisibleNodeMask = 1u;
                hd.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;

                ID3D12Heap* heap = nullptr;
                firedodo_d3d12_residency_guard::ResidencyOutcome outcome =
                    firedodo_d3d12_residency_guard::ResidencyOutcome::Failed;
                // Speculative background pre-allocation never forces OS overbudget paging.
                const bool ok = firedodo_d3d12_residency_guard::createHeapWithResidencyGuard(
                    dev,
                    hd,
                    D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
                    /*allowOverbudgetFallback=*/false,
                    &heap,
                    &outcome);
                if (ok && heap)
                {
                    (void)heap->SetName(
                        pick == 0u ? L"Firedodo_ReservedArenaSpare16MB" : L"Firedodo_ReservedArenaSpare32MB");
                    ID3D12Device1* dev1 = nullptr;
                    if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D12Device1), reinterpret_cast<void**>(&dev1))) && dev1)
                    {
                        ID3D12Pageable* pg = heap;
                        const D3D12_RESIDENCY_PRIORITY prio = D3D12_RESIDENCY_PRIORITY_HIGH;
                        (void)dev1->SetResidencyPriority(1u, &pg, &prio);
                        dev1->Release();
                    }
                }
                else if (heap)
                {
                    heap->Release();
                    heap = nullptr;
                }

                ID3D12Heap* dropHeap = nullptr;
                {
                    std::lock_guard<std::mutex> lk(mMutex);
                    mCreating[pick] = false;
                    if (heap)
                    {
                        if (!mStop && mRequestedDev == dev && mReadyHeap[pick] == nullptr)
                        {
                            mReadyHeap[pick] = heap;
                            mReadyDev[pick] = dev;
                        }
                        else
                        {
                            dropHeap = heap;
                        }
                    }
                    else if (mRequestedDev == dev)
                    {
                        mDeniedCooldownUntil[pick] =
                            std::chrono::steady_clock::now() + std::chrono::seconds(1);
                    }
                }
                if (dropHeap)
                {
                    dropHeap->Release();
                }
                dev->Release();
            }
        }

        std::mutex mMutex;
        std::condition_variable mCv;
        std::thread mWorker;
        bool mWorkerStarted = false;
        bool mWorkerFailed = false;
        bool mStop = false;
        ID3D12Device* mRequestedDev = nullptr;
        ID3D12Heap* mReadyHeap[kBucketCount] = {};
        ID3D12Device* mReadyDev[kBucketCount] = {};
        bool mWantSpare[kBucketCount] = {};
        bool mCreating[kBucketCount] = {};
        std::chrono::steady_clock::time_point mDeniedCooldownUntil[kBucketCount] = {};
    };

    inline ReservedHeapPreallocPool& reservedHeapPrealloc() noexcept
    {
        static ReservedHeapPreallocPool sPool;
        return sPool;
    }

    inline void clearSpareHeaps() noexcept
    {
        reservedHeapPrealloc().clearSparesAndCancelRequests();
    }

    inline void shutdownSpareHeapPool() noexcept
    {
        reservedHeapPrealloc().shutdownAndJoin();
    }

    class ReservedTiledBufferArena
    {
    public:
        struct Chunk
        {
            ID3D12Heap* heap = nullptr;
            std::uint64_t bytes = 0u;
            std::uint32_t startTile = 0u;
            std::uint32_t tileCount = 0u;
        };

        ReservedTiledBufferArena() = default;
        ReservedTiledBufferArena(const ReservedTiledBufferArena&) = delete;
        ReservedTiledBufferArena& operator=(const ReservedTiledBufferArena&) = delete;

        [[nodiscard]] bool active() const noexcept { return mReservedResource != nullptr; }
        [[nodiscard]] ID3D12Resource* resource() const noexcept { return mReservedResource; }
        [[nodiscard]] std::uint64_t virtualCapBytes() const noexcept { return mVirtualCapBytes; }
        [[nodiscard]] std::uint64_t chunkBytes() const noexcept { return mChunkBytes; }
        [[nodiscard]] std::uint64_t committedBytes() const noexcept { return mCommittedBytes; }
        [[nodiscard]] std::size_t chunkCount() const noexcept { return mChunks.size(); }
        [[nodiscard]] bool isHighResidencyPinned() const noexcept { return mHighResidencyPinned && !mChunks.empty(); }

        bool init(
            ID3D12Device* dev,
            std::uint64_t virtualCapBytes,
            std::uint64_t chunkBytes,
            D3D12_RESOURCE_FLAGS flags,
            const wchar_t* debugName,
            ReservedArenaTelemetry* telemetry = &sReservedArenaTelemetry) noexcept
        {
            if (mReservedResource != nullptr)
            {
                return true;
            }
            if (!dev || virtualCapBytes == 0u)
            {
                return false;
            }
            const std::uint64_t normVirt = alignUpTileBytes(virtualCapBytes);
            const std::uint64_t normChunk = normalizeChunkBytes(chunkBytes);
            if (normVirt == 0u || normChunk == 0u)
            {
                return false;
            }

            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Alignment = 0u;
            desc.Width = normVirt;
            desc.Height = 1u;
            desc.DepthOrArraySize = 1u;
            desc.MipLevels = 1u;
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1u;
            desc.SampleDesc.Quality = 0u;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags = flags;

            ID3D12Resource* res = nullptr;
            const HRESULT hr = dev->CreateReservedResource(
                &desc,
                D3D12_RESOURCE_STATE_COMMON,
                nullptr,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&res));
            if (FAILED(hr) || !res)
            {
                if (res) res->Release();
                return false;
            }
            if (debugName && debugName[0] != L'\0')
            {
                (void)res->SetName(debugName);
            }
            mReservedResource = res;
            mVirtualCapBytes = normVirt;
            mChunkBytes = normChunk;
            mCommittedBytes = 0u;
            mFlags = flags;
            mHighResidencyPinned = false;
            mTelemetry = telemetry ? telemetry : &sReservedArenaTelemetry;
            mTelemetry->activeArenas.fetch_add(1u, std::memory_order_relaxed);
            mTelemetry->reservedVirtualBytes.fetch_add(mVirtualCapBytes, std::memory_order_relaxed);
            return true;
        }

        void prefetchNextChunkIfNeeded(
            ID3D12Device* dev,
            std::uint64_t usedBytes,
            bool allowSpeculativePrealloc = true) const noexcept
        {
            if (!allowSpeculativePrealloc || !mReservedResource || !dev)
            {
                return;
            }
            if (shouldPrefetchNextReservedChunk(usedBytes, mCommittedBytes, mVirtualCapBytes, mChunkBytes))
            {
                reservedHeapPrealloc().requestSpareHeap(dev, mChunkBytes);
            }
        }

        // Grows committed backing heaps in-place via UpdateTileMappings with zero GPU copies
        // and zero old-buffer duplication.
        bool ensureCommittedBytes(
            ID3D12Device* dev,
            ID3D12CommandQueue* queue,
            std::uint64_t wantBytes,
            std::uint64_t& outMappedDeltaBytes,
            void (*pinHeapFn)(ID3D12Device*, ID3D12Pageable*) noexcept = nullptr,
            const wchar_t* chunkDebugName = nullptr) noexcept
        {
            outMappedDeltaBytes = 0u;
            if (!mReservedResource || !dev || !queue)
            {
                return false;
            }
            if (wantBytes <= mCommittedBytes)
            {
                return true;
            }
            if (wantBytes > mVirtualCapBytes)
            {
                return false;
            }
            const std::uint32_t targetChunks =
                computeCommittedChunksForBytes(wantBytes, mVirtualCapBytes, mChunkBytes);
            if (targetChunks <= mChunks.size())
            {
                return true;
            }

            const std::uint64_t beforeCommitted = mCommittedBytes;
            for (std::uint32_t ci = static_cast<std::uint32_t>(mChunks.size()); ci < targetChunks; ++ci)
            {
                std::uint32_t startTile = 0u;
                std::uint32_t tileCount = 0u;
                if (!computeReservedTileRangeForChunk(ci, mVirtualCapBytes, mChunkBytes, startTile, tileCount))
                {
                    return false;
                }
                const std::uint64_t thisChunkBytes = static_cast<std::uint64_t>(tileCount) * kTileBytes;

                ID3D12Heap* heap = reservedHeapPrealloc().takeSpareHeap(dev, thisChunkBytes);
                if (heap != nullptr)
                {
                    mTelemetry->asyncSpareHeapHits.fetch_add(1u, std::memory_order_relaxed);
                }
                else
                {
                    D3D12_HEAP_DESC hd{};
                    hd.SizeInBytes = thisChunkBytes;
                    hd.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
                    hd.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
                    hd.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
                    hd.Properties.CreationNodeMask = 1u;
                    hd.Properties.VisibleNodeMask = 1u;
                    hd.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;

                    // Round 63 (ARCH C1 / Gap G7): Guard 16/32 MiB reserved tile heap chunks with
                    // CREATE_NOT_RESIDENT + EnqueueMakeResident(DENY_OVERBUDGET), falling back to
                    // D3D12_RESIDENCY_FLAG_NONE for mandatory live arena growth.
                    if (!firedodo_d3d12_residency_guard::createHeapWithResidencyGuard(
                            dev,
                            hd,
                            D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
                            /*allowOverbudgetFallback=*/true,
                            &heap) || !heap)
                    {
                        if (heap) heap->Release();
                        return false;
                    }
                    mTelemetry->syncHeapCreates.fetch_add(1u, std::memory_order_relaxed);
                }
                if (chunkDebugName && chunkDebugName[0] != L'\0')
                {
                    (void)heap->SetName(chunkDebugName);
                }
                if (pinHeapFn)
                {
                    pinHeapFn(dev, heap);
                    mHighResidencyPinned = true;
                }

                D3D12_TILED_RESOURCE_COORDINATE coord{};
                coord.X = startTile;
                coord.Y = 0u;
                coord.Z = 0u;
                coord.Subresource = 0u;

                D3D12_TILE_REGION_SIZE region{};
                region.NumTiles = tileCount;
                region.UseBox = FALSE;
                region.Width = 0u;
                region.Height = 0u;
                region.Depth = 0u;

                const D3D12_TILE_RANGE_FLAGS rangeFlag = D3D12_TILE_RANGE_FLAG_NONE;
                const UINT heapStartOffset = 0u;
                const UINT rangeTileCount = tileCount;

                queue->UpdateTileMappings(
                    mReservedResource,
                    1u,
                    &coord,
                    &region,
                    heap,
                    1u,
                    &rangeFlag,
                    &heapStartOffset,
                    &rangeTileCount,
                    D3D12_TILE_MAPPING_FLAG_NONE);

                try
                {
                    mChunks.push_back(Chunk{heap, thisChunkBytes, startTile, tileCount});
                }
                catch (...)
                {
                    // Unmap the tiles we just mapped before releasing the heap.
                    const D3D12_TILE_RANGE_FLAGS nullFlag = D3D12_TILE_RANGE_FLAG_NULL;
                    queue->UpdateTileMappings(
                        mReservedResource,
                        1u,
                        &coord,
                        &region,
                        nullptr,
                        1u,
                        &nullFlag,
                        nullptr,
                        &rangeTileCount,
                        D3D12_TILE_MAPPING_FLAG_NONE);
                    heap->Release();
                    return false;
                }
                mCommittedBytes += thisChunkBytes;
                outMappedDeltaBytes += thisChunkBytes;
                mTelemetry->committedHeapBytes.fetch_add(thisChunkBytes, std::memory_order_relaxed);
            }

            if (outMappedDeltaBytes > 0u && beforeCommitted > 0u)
            {
                mTelemetry->inPlaceGrowOps.fetch_add(1u, std::memory_order_relaxed);
                mTelemetry->inPlaceGrowHeapBytes.fetch_add(outMappedDeltaBytes, std::memory_order_relaxed);
            }
            return true;
        }

        // Unmaps unused tail chunks via UpdateTileMappings(NULL) on queue and hands each
        // unmapped ID3D12Heap* to deferReleaseHeapFn(ID3D12Heap*, std::uint64_t bytes) for
        // fence-safe release once in-flight GPU work completes.
        template <typename DeferReleaseFn>
        std::uint64_t trimTailHeaps(
            ID3D12CommandQueue* queue,
            std::uint64_t keepBytes,
            DeferReleaseFn&& deferReleaseHeapFn) noexcept
        {
            if (!mReservedResource || !queue || mChunks.empty())
            {
                return 0u;
            }
            const std::uint32_t keepChunks = (keepBytes == 0u)
                ? 0u
                : computeCommittedChunksForBytes(keepBytes, mVirtualCapBytes, mChunkBytes);
            if (keepChunks >= mChunks.size())
            {
                return 0u;
            }
            std::uint64_t freedBytes = 0u;
            while (mChunks.size() > keepChunks)
            {
                const Chunk c = mChunks.back();
                mChunks.pop_back();

                D3D12_TILED_RESOURCE_COORDINATE coord{};
                coord.X = c.startTile;
                coord.Y = 0u;
                coord.Z = 0u;
                coord.Subresource = 0u;

                D3D12_TILE_REGION_SIZE region{};
                region.NumTiles = c.tileCount;
                region.UseBox = FALSE;

                const D3D12_TILE_RANGE_FLAGS nullFlag = D3D12_TILE_RANGE_FLAG_NULL;
                const UINT rangeTileCount = c.tileCount;
                queue->UpdateTileMappings(
                    mReservedResource,
                    1u,
                    &coord,
                    &region,
                    nullptr,
                    1u,
                    &nullFlag,
                    nullptr,
                    &rangeTileCount,
                    D3D12_TILE_MAPPING_FLAG_NONE);

                if (mCommittedBytes >= c.bytes)
                {
                    mCommittedBytes -= c.bytes;
                }
                else
                {
                    mCommittedBytes = 0u;
                }
                freedBytes += c.bytes;
                subTelemetryBytes(mTelemetry->committedHeapBytes, c.bytes);
                deferReleaseHeapFn(c.heap, c.bytes);
            }
            if (freedBytes > 0u)
            {
                mTelemetry->tailTrimOps.fetch_add(1u, std::memory_order_relaxed);
                mTelemetry->tailTrimFreedBytes.fetch_add(freedBytes, std::memory_order_relaxed);
            }
            return freedBytes;
        }

        // Immediate release at device teardown (GPU must already be completely idle!).
        void releaseAllImmediate() noexcept
        {
            if (mReservedResource)
            {
                mReservedResource->Release();
                mReservedResource = nullptr;
                subTelemetryU32(mTelemetry->activeArenas, 1u);
                subTelemetryBytes(mTelemetry->reservedVirtualBytes, mVirtualCapBytes);
            }
            for (Chunk& c : mChunks)
            {
                if (c.heap)
                {
                    c.heap->Release();
                    c.heap = nullptr;
                }
                subTelemetryBytes(mTelemetry->committedHeapBytes, c.bytes);
            }
            mChunks.clear();
            mVirtualCapBytes = 0u;
            mCommittedBytes = 0u;
            mHighResidencyPinned = false;
        }

    private:
        static void subTelemetryBytes(std::atomic<std::uint64_t>& a, std::uint64_t v) noexcept
        {
            std::uint64_t cur = a.load(std::memory_order_relaxed);
            while (cur > 0u)
            {
                const std::uint64_t next = (cur >= v) ? (cur - v) : 0u;
                if (a.compare_exchange_weak(cur, next, std::memory_order_relaxed))
                {
                    break;
                }
            }
        }

        static void subTelemetryU32(std::atomic<std::uint32_t>& a, std::uint32_t v) noexcept
        {
            std::uint32_t cur = a.load(std::memory_order_relaxed);
            while (cur > 0u)
            {
                const std::uint32_t next = (cur >= v) ? (cur - v) : 0u;
                if (a.compare_exchange_weak(cur, next, std::memory_order_relaxed))
                {
                    break;
                }
            }
        }

        ID3D12Resource* mReservedResource = nullptr;
        std::vector<Chunk> mChunks;
        std::uint64_t mVirtualCapBytes = 0u;
        std::uint64_t mChunkBytes = kLargeArenaChunkBytes;
        std::uint64_t mCommittedBytes = 0u;
        D3D12_RESOURCE_FLAGS mFlags = D3D12_RESOURCE_FLAG_NONE;
        bool mHighResidencyPinned = false;
        ReservedArenaTelemetry* mTelemetry = &sReservedArenaTelemetry;
    };
#endif // _WIN32
} // namespace firedodo_d3d12_reserved_arena
