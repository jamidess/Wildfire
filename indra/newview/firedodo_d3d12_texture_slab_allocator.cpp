// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_texture_slab_allocator.cpp
 * @brief Native D3D12 64MB Heap Texture Slab Suballocator and Residency Helpers (M2d)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_texture_slab_allocator_internal.h"
#include "firedodo_d3d12_residency_guard_internal.h"
#include "firedodo_d3d12_kept_surfaces_internal.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

// {4A8E1B29-91F4-4C32-B850-71D90E3C62A4}
static constexpr GUID kPinnedHighResidencyGuid = {
    0x4a8e1b29u, 0x91f4u, 0x4c32u, {0xb8u, 0x50u, 0x71u, 0xd9u, 0x0eu, 0x3cu, 0x62u, 0xa4u}};

// The memory below a kept surface (dynamic resolution) has its priority already, and the surface itself can have none.
static bool keptSurfaceIsPinned(ID3D12Pageable* pageable) noexcept
{
    if (!firedodo_d3d12_kept_surfaces::isKeptSurface(pageable)) return false;
    const std::uint8_t marker = 1u;
    (void)pageable->SetPrivateData(kPinnedHighResidencyGuid, sizeof(marker), &marker);
    return true;
}

void setD3D12PageableResidencyPriorityHigh(
    ID3D12Device* dev,
    ID3D12Pageable* pageable) noexcept
{
    if (!dev || !pageable || keptSurfaceIsPinned(pageable)) return;
    // D3D12 contract: Shader-visible ID3D12DescriptorHeaps are kernel-pinned in local VRAM by D3D12/WDDM
    // and must NEVER be passed to ID3D12Device1::SetResidencyPriority (#999 SETRESIDENCYPRIORITY_INVALID_PAGEABLE).
    ID3D12DescriptorHeap* descHeap = nullptr;
    if (SUCCEEDED(pageable->QueryInterface(__uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&descHeap))) && descHeap)
    {
        if ((descHeap->GetDesc().Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) != 0)
        {
            const std::uint8_t marker = 1u;
            (void)descHeap->SetPrivateData(kPinnedHighResidencyGuid, sizeof(marker), &marker);
        }
        descHeap->Release();
        return;
    }
    ID3D12Device1* dev1 = nullptr;
    if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D12Device1), reinterpret_cast<void**>(&dev1))) && dev1)
    {
        const D3D12_RESIDENCY_PRIORITY prio = D3D12_RESIDENCY_PRIORITY_HIGH;
        ID3D12Pageable* objs[1] = {pageable};
        if (SUCCEEDED(dev1->SetResidencyPriority(1u, objs, &prio)))
        {
            const std::uint8_t marker = 1u;
            (void)pageable->SetPrivateData(kPinnedHighResidencyGuid, sizeof(marker), &marker);
        }
        dev1->Release();
    }
}

void setD3D12PageableResidencyPriorityMaximum(
    ID3D12Device* dev,
    ID3D12Pageable* pageable) noexcept
{
    if (!dev || !pageable || keptSurfaceIsPinned(pageable)) return;
    // D3D12 contract: Shader-visible ID3D12DescriptorHeaps are kernel-pinned in local VRAM by D3D12/WDDM
    // and must NEVER be passed to ID3D12Device1::SetResidencyPriority (#999 SETRESIDENCYPRIORITY_INVALID_PAGEABLE).
    ID3D12DescriptorHeap* descHeap = nullptr;
    if (SUCCEEDED(pageable->QueryInterface(__uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&descHeap))) && descHeap)
    {
        if ((descHeap->GetDesc().Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) != 0)
        {
            const std::uint8_t marker = 1u;
            (void)descHeap->SetPrivateData(kPinnedHighResidencyGuid, sizeof(marker), &marker);
        }
        descHeap->Release();
        return;
    }
    ID3D12Device1* dev1 = nullptr;
    if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D12Device1), reinterpret_cast<void**>(&dev1))) && dev1)
    {
        const D3D12_RESIDENCY_PRIORITY prio = D3D12_RESIDENCY_PRIORITY_MAXIMUM;
        ID3D12Pageable* objs[1] = {pageable};
        if (SUCCEEDED(dev1->SetResidencyPriority(1u, objs, &prio)))
        {
            const std::uint8_t marker = 1u;
            (void)pageable->SetPrivateData(kPinnedHighResidencyGuid, sizeof(marker), &marker);
        }
        dev1->Release();
    }
}

bool isD3D12PageablePinnedHighResidency(ID3D12Pageable* pageable) noexcept
{
    if (!pageable) return false;
    std::uint8_t marker = 0u;
    UINT sz = sizeof(marker);
    return SUCCEEDED(pageable->GetPrivateData(kPinnedHighResidencyGuid, &sz, &marker)) &&
           sz == sizeof(marker) &&
           marker == 1u;
}

namespace
{
    // {7D49A2E1-6B3C-4E91-9A2D-51F08B7C34E2}
    static constexpr GUID kPlacedSlabPrivateGuid = {
        0x7d49a2e1u, 0x6b3cu, 0x4e91u, {0x9au, 0x2du, 0x51u, 0xf0u, 0x8bu, 0x7cu, 0x34u, 0xe2u}};

    // Thread-safe 64 MB ID3D12Heap slab suballocator for <= 8 MB non-RT/DS 2D textures
    // with 4 KB small placement alignment support. Ranges are returned ONLY when the
    // placed ID3D12Resource's final COM reference drops (after fence retirement).
    class D3D12TextureSlabAllocatorImpl
    {
    public:
        static constexpr U64 kSlabBytes = 64ull * 1024ull * 1024ull;
        static constexpr U64 kMaxSuballocBytes = 8ull * 1024ull * 1024ull;

        struct PlacedEntry
        {
            U32 slabId = 0u;
            U64 offset = 0u;
            U64 size = 0u;
            bool smallAligned = false;
            bool isWorld = true;
        };

        using Stats = ::D3D12TextureSlabAllocator::Stats;

        bool allocateTexture2D(
            ID3D12Device* dev,
            const D3D12_RESOURCE_DESC& baseDesc,
            D3D12_RESOURCE_STATES initialState,
            ID3D12Resource*& outResource,
            U64& outAllocBytes,
            bool* outWasPlaced = nullptr,
            bool isWorldTexture = true) noexcept
        {
            outResource = nullptr;
            outAllocBytes = 0u;
            if (outWasPlaced) *outWasPlaced = false;
            if (!dev) return false;

            D3D12_RESOURCE_DESC cleanDesc = baseDesc;
            cleanDesc.Alignment = 0u;

            const bool eligibleForSlab =
                cleanDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                cleanDesc.Layout == D3D12_TEXTURE_LAYOUT_UNKNOWN &&
                cleanDesc.SampleDesc.Count == 1u &&
                (cleanDesc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                    D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL |
                                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS |
                                    D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS)) == 0;

            D3D12_RESOURCE_DESC chosenDesc = cleanDesc;
            D3D12_RESOURCE_ALLOCATION_INFO allocInfo = {};
            bool usedSmallAlign = false;

            if (eligibleForSlab && canUse4KbSmallTextureAlignment(cleanDesc))
            {
                D3D12_RESOURCE_DESC smallDesc = cleanDesc;
                smallDesc.Alignment = D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT;
                const D3D12_RESOURCE_ALLOCATION_INFO smallInfo =
                    dev->GetResourceAllocationInfo(0u, 1u, &smallDesc);
                if (smallInfo.SizeInBytes != 0u &&
                    smallInfo.SizeInBytes != UINT64_MAX &&
                    smallInfo.Alignment != 0u)
                {
                    chosenDesc = smallDesc;
                    allocInfo = smallInfo;
                    usedSmallAlign = (smallInfo.Alignment <= D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT);
                }
            }

            if (allocInfo.SizeInBytes == 0u || allocInfo.SizeInBytes == UINT64_MAX)
            {
                chosenDesc = cleanDesc;
                chosenDesc.Alignment = 0u;
                allocInfo = dev->GetResourceAllocationInfo(0u, 1u, &chosenDesc);
                usedSmallAlign = false;
            }

            if (eligibleForSlab &&
                allocInfo.SizeInBytes > 0u &&
                allocInfo.SizeInBytes != UINT64_MAX &&
                allocInfo.SizeInBytes <= kMaxSuballocBytes)
            {
                if (tryPlaceInSlab(dev, chosenDesc, allocInfo, usedSmallAlign, isWorldTexture, initialState, outResource, outAllocBytes))
                {
                    if (outWasPlaced) *outWasPlaced = true;
                    return true;
                }
                if (chosenDesc.Alignment == D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT)
                {
                    chosenDesc = cleanDesc;
                    chosenDesc.Alignment = 0u;
                    allocInfo = dev->GetResourceAllocationInfo(0u, 1u, &chosenDesc);
                    usedSmallAlign = false;
                    if (allocInfo.SizeInBytes > 0u &&
                        allocInfo.SizeInBytes != UINT64_MAX &&
                        allocInfo.SizeInBytes <= kMaxSuballocBytes &&
                        tryPlaceInSlab(dev, chosenDesc, allocInfo, false, isWorldTexture, initialState, outResource, outAllocBytes))
                    {
                        if (outWasPlaced) *outWasPlaced = true;
                        return true;
                    }
                }
            }

            // Safe fallback to CreateCommittedResource (oversized > 8 MB or slab allocation failure).
            D3D12_RESOURCE_DESC committedDesc = cleanDesc;
            committedDesc.Alignment = 0u;
            const D3D12_RESOURCE_ALLOCATION_INFO committedInfo =
                (chosenDesc.Alignment == 0u && allocInfo.SizeInBytes != 0u && allocInfo.SizeInBytes != UINT64_MAX)
                    ? allocInfo
                    : dev->GetResourceAllocationInfo(0u, 1u, &committedDesc);

            D3D12_HEAP_PROPERTIES defaultHeap = {};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defaultHeap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
            defaultHeap.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
            defaultHeap.CreationNodeMask = 1u;
            defaultHeap.VisibleNodeMask = 1u;

            ID3D12Resource* committedRes = nullptr;
            HRESULT hr = dev->CreateCommittedResource(
                &defaultHeap,
                D3D12_HEAP_FLAG_CREATE_NOT_ZEROED,
                &committedDesc,
                initialState,
                nullptr,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&committedRes));
            if (FAILED(hr) || !committedRes)
            {
                if (committedRes)
                {
                    committedRes->Release();
                    committedRes = nullptr;
                }
                hr = dev->CreateCommittedResource(
                    &defaultHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &committedDesc,
                    initialState,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&committedRes));
            }
            if (FAILED(hr) || !committedRes)
            {
                if (committedRes) committedRes->Release();
                return false;
            }
            (void)committedRes->SetName(isWorldTexture ? L"Firedodo_WorldTexCommitted" : L"Firedodo_UiTexCommitted");

            outAllocBytes = (committedInfo.SizeInBytes != 0u && committedInfo.SizeInBytes != UINT64_MAX)
                ? committedInfo.SizeInBytes
                : 0u;
            if (isWorldTexture && outAllocBytes > 0u)
            {
                auto* cb = new (std::nothrow) CommittedWorldDestructorCallback(outAllocBytes);
                if (cb)
                {
                    if (SUCCEEDED(committedRes->SetPrivateDataInterface(kPlacedSlabPrivateGuid, cb)))
                    {
                        {
                            std::lock_guard<std::mutex> lock(mMutex);
                            mWorldCommittedFallbackBytes += outAllocBytes;
                            refreshWorldBackedAtomicLocked();
                        }
                        cb->arm();
                    }
                    cb->Release();
                }
            }
            outResource = committedRes;
            return true;
        }

        void onPlacedResourceDestroyed(const void* resKey, const PlacedEntry& entry) noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mPlacedMap.erase(resKey);
            if (entry.smallAligned && mSmallAlignedCount > 0u)
            {
                --mSmallAlignedCount;
            }
            if (!entry.isWorld)
            {
                mUiPlacedBytes = (mUiPlacedBytes >= entry.size) ? (mUiPlacedBytes - entry.size) : 0u;
            }
            returnRangeLocked(entry);
            refreshWorldBackedAtomicLocked();
        }

        void onCommittedWorldResourceDestroyed(U64 allocBytes) noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mWorldCommittedFallbackBytes = (mWorldCommittedFallbackBytes >= allocBytes)
                ? (mWorldCommittedFallbackBytes - allocBytes)
                : 0u;
            refreshWorldBackedAtomicLocked();
        }

        // Reaps empty 64 MB slabs outside resource destructors once fence-retired resources have released.
        // Keeps at most `keepWarmEmptySlabs` empty slabs (and at least 1 active slab overall) during live streaming (0 on full teardown).
        U64 reapEmptySlabs(U32 keepWarmEmptySlabs = 1u) noexcept
        {
            std::vector<ID3D12Heap*> heapsToRelease;
            const U64 curSerial = mCurrentFrameSerialAtomic.load(std::memory_order_acquire);
            {
                std::lock_guard<std::mutex> lock(mMutex);
                const std::size_t totalSlabsBefore = mSlabs.size();
                U32 emptySeen = 0u;
                std::size_t releasedCount = 0u;
                std::size_t writeIdx = 0u;
                for (std::size_t i = 0u; i < mSlabs.size(); ++i)
                {
                    auto& slab = mSlabs[i];
                    if (slab.liveCount == 0u && slab.usedBytes == 0u)
                    {
                        const bool hasRecentGpuActivity =
                            (keepWarmEmptySlabs > 0u) &&
                            (curSerial != 0u) &&
                            (slab.lastTouchedFrameSerial + 3u > curSerial);
                        const bool mustKeepAtLeastOneActiveSlab =
                            (keepWarmEmptySlabs > 0u) &&
                            ((totalSlabsBefore - releasedCount) <= 1u);
                        if (emptySeen < keepWarmEmptySlabs || hasRecentGpuActivity || mustKeepAtLeastOneActiveSlab)
                        {
                            ++emptySeen;
                            if (writeIdx != i) mSlabs[writeIdx] = std::move(slab);
                            ++writeIdx;
                        }
                        else
                        {
                            if (slab.heap) heapsToRelease.push_back(slab.heap);
                            slab.heap = nullptr;
                            ++releasedCount;
                        }
                    }
                    else
                    {
                        if (writeIdx != i) mSlabs[writeIdx] = std::move(slab);
                        ++writeIdx;
                    }
                }
                mSlabs.resize(writeIdx);
                refreshWorldBackedAtomicLocked();
            }
            U64 freedBytes = 0u;
            for (ID3D12Heap* heap : heapsToRelease)
            {
                if (!heap) continue;
                freedBytes += kSlabBytes;
                if (keepWarmEmptySlabs > 0u)
                {
                    sFas19Telemetry.emptyTexSlabsFreedTotal.fetch_add(1u, std::memory_order_relaxed);
                    sFas19Telemetry.emptyTexSlabBytesFreedTotal.fetch_add(kSlabBytes, std::memory_order_relaxed);
                    if (!firedodoDeferReleaseD3D12ObjectOnNativeFence(heap, kSlabBytes))
                    {
                        heap->Release();
                    }
                }
                else
                {
                    heap->Release();
                }
            }
            return freedBytes;
        }

        void noteFrameSerial(U64 frameSerial) noexcept
        {
            mCurrentFrameSerialAtomic.store(frameSerial, std::memory_order_release);
        }

        void releaseAllSlabs() noexcept
        {
            std::thread workerToJoin;
            ID3D12Heap* warmToDrop = nullptr;
            std::vector<ID3D12Heap*> pendingReleases;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                mStopPrewarm = true;
                mPrewarmAllowed = false;
                mWarmReqPending = false;
                mActiveWarmDevice = nullptr;
                if (mWarmReqDevice)
                {
                    mWarmReqDevice->Release();
                    mWarmReqDevice = nullptr;
                }
                warmToDrop = mWarmWorldHeap;
                mWarmWorldHeap = nullptr;
                mWarmWorldDevice = nullptr;
                pendingReleases.swap(mHeapsToRelease);
                if (mPrewarmStarted)
                {
                    workerToJoin = std::move(mPrewarmThread);
                    mPrewarmStarted = false;
                }
                refreshWorldBackedAtomicLocked();
            }
            mPrewarmCv.notify_all();
            if (workerToJoin.joinable())
            {
                workerToJoin.join();
            }
            if (warmToDrop) warmToDrop->Release();
            for (ID3D12Heap* h : pendingReleases)
            {
                if (h) h->Release();
            }
            {
                std::lock_guard<std::mutex> lock(mMutex);
                mStopPrewarm = false;
            }
            (void)reapEmptySlabs(0u);
        }

        // Round 41: maintain at most 1 pre-warmed 64 MB world texture slab off the render thread
        // when headroom is comfortable and existing world slabs have < 48 MB free, immediately
        // dropping it off-thread if VRAM becomes pressured or the device changes.
        void maintainWorldSlabPrewarm(ID3D12Device* dev, bool allowPrewarm) noexcept
        {
            static const bool sPrewarmEnabled = []() noexcept {
#if defined(_MSC_VER)
                char* raw = nullptr;
                std::size_t len = 0u;
                bool enabled = true;
                if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_ASYNC_SLAB_PREWARM") == 0 && raw != nullptr)
                {
                    enabled = !(raw[0] == '0' && raw[1] == '\0');
                    std::free(raw);
                }
                return enabled;
#else
                const char* raw = std::getenv("FIREDODO_D3D12_ASYNC_SLAB_PREWARM");
                return !(raw && raw[0] == '0' && raw[1] == '\0');
#endif
            }();
            const bool effectiveAllow = sPrewarmEnabled && allowPrewarm && (dev != nullptr);
            ID3D12Heap* directReleaseHeap = nullptr;
            bool wakeWorker = false;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                mPrewarmAllowed = effectiveAllow;
                if (!effectiveAllow || mActiveWarmDevice != dev)
                {
                    mActiveWarmDevice = dev;
                    if (mWarmWorldHeap)
                    {
                        if (mPrewarmStarted)
                        {
                            try
                            {
                                mHeapsToRelease.push_back(mWarmWorldHeap);
                                wakeWorker = true;
                            }
                            catch (...)
                            {
                                directReleaseHeap = mWarmWorldHeap;
                            }
                        }
                        else
                        {
                            directReleaseHeap = mWarmWorldHeap;
                        }
                        mWarmWorldHeap = nullptr;
                        mWarmWorldDevice = nullptr;
                        refreshWorldBackedAtomicLocked();
                    }
                    if (!effectiveAllow)
                    {
                        if (mWarmReqDevice)
                        {
                            mWarmReqDevice->Release();
                            mWarmReqDevice = nullptr;
                        }
                        mWarmReqPending = false;
                    }
                }
                if (effectiveAllow && !mWarmWorldHeap && !mWarmReqPending)
                {
                    U32 worldSlabs = 0u;
                    U64 freeWorldBytes = 0u;
                    U64 maxContiguousWorldFreeBytes = 0u;
                    U32 worldSlabsWithLargeRoom = 0u;
                    for (const auto& slab : mSlabs)
                    {
                        if (!slab.isWorldPool || !slab.heap || slab.device != dev) continue;
                        ++worldSlabs;
                        if (kSlabBytes > slab.usedBytes)
                        {
                            freeWorldBytes += (kSlabBytes - slab.usedBytes);
                        }
                        U64 slabMaxContig = 0u;
                        for (const FreeRange& r : slab.freeRanges)
                        {
                            if (r.size > slabMaxContig) slabMaxContig = r.size;
                        }
                        if (slabMaxContig > maxContiguousWorldFreeBytes)
                        {
                            maxContiguousWorldFreeBytes = slabMaxContig;
                        }
                        if (slabMaxContig >= kMaxSuballocBytes)
                        {
                            ++worldSlabsWithLargeRoom;
                        }
                    }
                    // Round 43: trigger on contiguous room (not only fragmented total free bytes across
                    // 100+ slabs), so a 2K texture never falls through to a 100-308 ms sync CreateHeap.
                    constexpr U64 kPrewarmTriggerFreeBytes = 48ull * 1024ull * 1024ull;
                    constexpr U64 kPrewarmTriggerContiguousBytes = 16ull * 1024ull * 1024ull;
                    const bool needsWarmSlab =
                        (worldSlabs > 0u) &&
                        (freeWorldBytes < kPrewarmTriggerFreeBytes ||
                         maxContiguousWorldFreeBytes < kPrewarmTriggerContiguousBytes ||
                         worldSlabsWithLargeRoom == 0u);
                    if (needsWarmSlab)
                    {
                        if (!mPrewarmStarted)
                        {
                            try
                            {
                                mStopPrewarm = false;
                                mPrewarmThread = std::thread([this]() noexcept { prewarmWorkerMain(); });
                                mPrewarmStarted = true;
                            }
                            catch (...)
                            {
                                mPrewarmStarted = false;
                            }
                        }
                        if (mPrewarmStarted)
                        {
                            dev->AddRef();
                            mWarmReqDevice = dev;
                            mWarmReqPending = true;
                            wakeWorker = true;
                        }
                    }
                }
            }
            if (wakeWorker) mPrewarmCv.notify_one();
            if (directReleaseHeap) directReleaseHeap->Release();
        }

        U64 worldBackedDxgiBytesFast() const noexcept
        {
            return mWorldBackedDxgiBytesAtomic.load(std::memory_order_acquire);
        }

        Stats queryStats() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            Stats s{};
            s.slabCount = static_cast<U32>(mSlabs.size());
            s.totalSlabBytes = static_cast<U64>(mSlabs.size()) * kSlabBytes;
            for (const auto& slab : mSlabs)
            {
                s.usedPlacedBytes += slab.usedBytes;
                if (slab.isWorldPool)
                {
                    ++s.worldSlabCount;
                    s.worldSlabBytes += kSlabBytes;
                    s.usedWorldPlacedBytes += slab.usedBytes;
                    const U32 q = static_cast<U32>(std::min<U64>(3ull, (slab.usedBytes * 4ull) / kSlabBytes));
                    ++s.worldSlabFillHist[q];
                    const U32 oct = static_cast<U32>(std::min<U64>(7ull, (slab.usedBytes * 8ull) / kSlabBytes));
                    ++s.worldSlabFillHist8[oct];
                }
            }
            s.worldSlabSlackBytes = (s.worldSlabBytes > s.usedWorldPlacedBytes)
                ? (s.worldSlabBytes - s.usedWorldPlacedBytes)
                : 0u;
            s.worldSlabSlackPct = (s.worldSlabBytes > 0u)
                ? static_cast<U32>((s.worldSlabSlackBytes * 100ull) / s.worldSlabBytes)
                : 0u;
            s.uiPlacedBytes = mUiPlacedBytes;
            s.worldCommittedFallbackBytes = mWorldCommittedFallbackBytes;
            s.worldBackedDxgiBytes = s.worldSlabBytes + mWorldCommittedFallbackBytes;
            s.livePlacedCount = static_cast<U32>(mPlacedMap.size());
            s.smallAlignedCount = mSmallAlignedCount;
            s.worldSlabWarmHits = mWorldSlabWarmHits;
            s.worldSlabSyncCreates = mWorldSlabSyncCreates;
            s.worldSlabSyncMaxMs = mWorldSlabSyncMaxMs;
            s.hasWarmWorldSlab = (mWarmWorldHeap != nullptr);
            s.worldSlabDefragMoves = mWorldSlabDefragMoves.load(std::memory_order_relaxed);
            return s;
        }

        U32 countWorldSlabsPinnedHighResidency() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            U32 cnt = 0u;
            for (const auto& slab : mSlabs)
            {
                if (slab.isWorldPool && slab.heap && isD3D12PageablePinnedHighResidency(slab.heap))
                {
                    ++cnt;
                }
            }
            return cnt;
        }

        bool isPlacedInSparseSlab(
            const void* resKey,
            U32 maxLiveInSparseSlab = 4u,
            U32 minTotalSlabs = 3u) noexcept
        {
            return isPlacedInSparseWorldSlab(
                resKey,
                0u,
                maxLiveInSparseSlab,
                minTotalSlabs,
                nullptr);
        }

        bool isPlacedInSparseWorldSlab(
            const void* resKey,
            U64 maxUsedBytesInSparseSlab,
            U32 maxLiveInSparseSlab,
            U32 minWorldSlabs = 2u,
            U32* outSlabId = nullptr) noexcept
        {
            if (outSlabId) *outSlabId = 0u;
            if (!resKey) return false;
            std::lock_guard<std::mutex> lock(mMutex);
            U32 worldSlabs = 0u;
            for (const Slab& s : mSlabs)
            {
                if (s.isWorldPool && s.heap != nullptr) ++worldSlabs;
            }
            if (worldSlabs < minWorldSlabs)
            {
                return false;
            }
            const auto it = mPlacedMap.find(resKey);
            if (it == mPlacedMap.end() || !it->second.isWorld)
            {
                return false;
            }
            const U32 targetSlabId = it->second.slabId;
            for (const Slab& slab : mSlabs)
            {
                if (slab.slabId == targetSlabId && slab.isWorldPool && slab.heap != nullptr)
                {
                    if (slab.liveCount == 0u) return false;
                    if (slab.usedBytes <= maxUsedBytesInSparseSlab ||
                        slab.liveCount <= maxLiveInSparseSlab)
                    {
                        if (outSlabId) *outSlabId = targetSlabId;
                        return true;
                    }
                    return false;
                }
            }
            return false;
        }

        U32 selectSparsestWorldSlabsForDefrag(
            U64 maxUsedBytesInSparseSlab,
            U32 maxLiveInSparseSlab,
            U32 minWorldSlabs,
            U32* outSlabIds,
            U32 maxOut) noexcept
        {
            if (!outSlabIds || maxOut == 0u) return 0u;
            struct SparseSlabCand
            {
                U64 usedBytes = 0u;
                U32 liveCount = 0u;
                U32 slabId = 0u;
            };
            std::lock_guard<std::mutex> lock(mMutex);
            U32 worldSlabs = 0u;
            for (const Slab& s : mSlabs)
            {
                if (s.isWorldPool && s.heap != nullptr) ++worldSlabs;
            }
            if (worldSlabs < minWorldSlabs) return 0u;
            try
            {
                std::vector<SparseSlabCand> cands;
                cands.reserve(mSlabs.size());
                for (const Slab& s : mSlabs)
                {
                    if (!s.isWorldPool || !s.heap || s.liveCount == 0u) continue;
                    if (s.usedBytes <= maxUsedBytesInSparseSlab || s.liveCount <= maxLiveInSparseSlab)
                    {
                        cands.push_back({s.usedBytes, s.liveCount, s.slabId});
                    }
                }
                if (cands.empty()) return 0u;
                std::sort(
                    cands.begin(),
                    cands.end(),
                    [](const SparseSlabCand& a, const SparseSlabCand& b) noexcept {
                        if (a.usedBytes != b.usedBytes) return a.usedBytes < b.usedBytes;
                        if (a.liveCount != b.liveCount) return a.liveCount < b.liveCount;
                        return a.slabId > b.slabId;
                    });
                const U32 outN = static_cast<U32>(std::min<std::size_t>(cands.size(), maxOut));
                for (U32 i = 0u; i < outN; ++i)
                {
                    outSlabIds[i] = cands[i].slabId;
                }
                return outN;
            }
            catch (...)
            {
                return 0u;
            }
        }

        void mapResourcesToTargetSlabRanks(
            const void* const* resKeys,
            U32 count,
            const U32* targetSlabIds,
            U32 targetCount,
            U32* outRanks) noexcept
        {
            if (!resKeys || !outRanks || count == 0u) return;
            for (U32 i = 0u; i < count; ++i) outRanks[i] = UINT32_MAX;
            if (!targetSlabIds || targetCount == 0u) return;
            std::lock_guard<std::mutex> lock(mMutex);
            for (U32 i = 0u; i < count; ++i)
            {
                const void* const key = resKeys[i];
                if (!key) continue;
                const auto it = mPlacedMap.find(key);
                if (it == mPlacedMap.end() || !it->second.isWorld) continue;
                const U32 sid = it->second.slabId;
                for (U32 r = 0u; r < targetCount; ++r)
                {
                    if (targetSlabIds[r] == sid)
                    {
                        outRanks[i] = r;
                        break;
                    }
                }
            }
        }

        void noteWorldSlabDefragMove() noexcept
        {
            mWorldSlabDefragMoves.fetch_add(1u, std::memory_order_relaxed);
        }

        // Lossless GPU-compaction target allocator: places a world texture ONLY into an existing
        // strictly-denser (or equal-density lower-slabId) world slab, NEVER creating a new heap.
        bool tryPlaceInDenserWorldSlab(
            ID3D12Device* dev,
            U32 sourceSlabId,
            const D3D12_RESOURCE_DESC& baseDesc,
            D3D12_RESOURCE_STATES initialState,
            ID3D12Resource*& outResource,
            U64& outAllocBytes) noexcept
        {
            outResource = nullptr;
            outAllocBytes = 0u;
            if (!dev || sourceSlabId == 0u) return false;

            D3D12_RESOURCE_DESC cleanDesc = baseDesc;
            cleanDesc.Alignment = 0u;
            const bool eligibleForSlab =
                cleanDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                cleanDesc.Layout == D3D12_TEXTURE_LAYOUT_UNKNOWN &&
                cleanDesc.SampleDesc.Count == 1u &&
                (cleanDesc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                    D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL |
                                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS |
                                    D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS)) == 0;
            if (!eligibleForSlab) return false;

            auto tryPlaceVariantInDenserWorldSlab = [&](const D3D12_RESOURCE_DESC& chosenDesc,
                                                        const D3D12_RESOURCE_ALLOCATION_INFO& allocInfo,
                                                        bool usedSmallAlign) noexcept -> bool {
                if (allocInfo.SizeInBytes == 0u ||
                    allocInfo.SizeInBytes == UINT64_MAX ||
                    allocInfo.SizeInBytes > kMaxSuballocBytes)
                {
                    return false;
                }
                const U64 alignment = std::max<U64>(
                    D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT,
                    (allocInfo.Alignment != 0u && (allocInfo.Alignment & (allocInfo.Alignment - 1ull)) == 0u)
                        ? allocInfo.Alignment
                        : D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT);
                const U64 allocSize = (allocInfo.SizeInBytes + D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT - 1ull) &
                    ~(static_cast<U64>(D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT) - 1ull);
                if (allocSize == 0u || allocSize > kMaxSuballocBytes) return false;

                U32 chosenSlabId = 0u;
                ID3D12Heap* chosenHeap = nullptr;
                U64 placedOffset = 0u;
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    const Slab* srcSlabPtr = nullptr;
                    for (const auto& s : mSlabs)
                    {
                        if (s.slabId == sourceSlabId && s.isWorldPool && s.heap != nullptr)
                        {
                            srcSlabPtr = &s;
                            break;
                        }
                    }
                    if (!srcSlabPtr) return false;
                    const U64 srcUsedBytes = srcSlabPtr->usedBytes;

                    std::size_t bestIdx = mSlabs.size();
                    U64 bestUsedBytes = 0u;
                    for (std::size_t si = 0u; si < mSlabs.size(); ++si)
                    {
                        const auto& slab = mSlabs[si];
                        if (slab.device != dev || !slab.heap || !slab.isWorldPool || slab.slabId == sourceSlabId)
                        {
                            continue;
                        }
                        const bool strictlyDenserOrder =
                            (slab.usedBytes > srcUsedBytes) ||
                            (slab.usedBytes == srcUsedBytes && slab.slabId < sourceSlabId);
                        if (!strictlyDenserOrder) continue;
                        if (!canCarveFromSlabLocked(slab, alignment, allocSize)) continue;
                        if (bestIdx == mSlabs.size() || slab.usedBytes >= bestUsedBytes)
                        {
                            bestIdx = si;
                            bestUsedBytes = slab.usedBytes;
                        }
                    }
                    if (bestIdx >= mSlabs.size() ||
                        !tryCarveFromSlabLocked(mSlabs[bestIdx], alignment, allocSize, placedOffset))
                    {
                        return false;
                    }
                    chosenSlabId = mSlabs[bestIdx].slabId;
                    chosenHeap = mSlabs[bestIdx].heap;
                    refreshWorldBackedAtomicLocked();
                }

                PlacedEntry entry{chosenSlabId, placedOffset, allocSize, usedSmallAlign, true};
                ID3D12Resource* placedRes = nullptr;
                const HRESULT hrPlace = dev->CreatePlacedResource(
                    chosenHeap,
                    placedOffset,
                    &chosenDesc,
                    initialState,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&placedRes));
                if (FAILED(hrPlace) || !placedRes)
                {
                    if (placedRes) placedRes->Release();
                    std::lock_guard<std::mutex> lock(mMutex);
                    returnRangeLocked(entry);
                    refreshWorldBackedAtomicLocked();
                    return false;
                }
                (void)placedRes->SetName(L"Firedodo_WorldTexPlacedCompacted");

                const void* resKey = static_cast<const void*>(static_cast<IUnknown*>(placedRes));
                auto* cb = new (std::nothrow) PlacedDestructorCallback(resKey, entry);
                if (!cb)
                {
                    placedRes->Release();
                    std::lock_guard<std::mutex> lock(mMutex);
                    returnRangeLocked(entry);
                    refreshWorldBackedAtomicLocked();
                    return false;
                }
                if (FAILED(placedRes->SetPrivateDataInterface(kPlacedSlabPrivateGuid, cb)))
                {
                    cb->Release();
                    placedRes->Release();
                    std::lock_guard<std::mutex> lock(mMutex);
                    returnRangeLocked(entry);
                    refreshWorldBackedAtomicLocked();
                    return false;
                }
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    try
                    {
                        mPlacedMap[resKey] = entry;
                        if (usedSmallAlign) ++mSmallAlignedCount;
                    }
                    catch (...)
                    {
                    }
                }
                cb->arm();
                cb->Release();
                outResource = placedRes;
                outAllocBytes = allocSize;
                return true;
            };

            if (canUse4KbSmallTextureAlignment(cleanDesc))
            {
                D3D12_RESOURCE_DESC smallDesc = cleanDesc;
                smallDesc.Alignment = D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT;
                const D3D12_RESOURCE_ALLOCATION_INFO smallInfo =
                    dev->GetResourceAllocationInfo(0u, 1u, &smallDesc);
                if (smallInfo.SizeInBytes != 0u &&
                    smallInfo.SizeInBytes != UINT64_MAX &&
                    smallInfo.Alignment != 0u &&
                    smallInfo.Alignment <= D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT)
                {
                    if (tryPlaceVariantInDenserWorldSlab(smallDesc, smallInfo, true))
                    {
                        return true;
                    }
                }
            }

            D3D12_RESOURCE_DESC stdDesc = cleanDesc;
            stdDesc.Alignment = 0u;
            const D3D12_RESOURCE_ALLOCATION_INFO stdInfo =
                dev->GetResourceAllocationInfo(0u, 1u, &stdDesc);
            return tryPlaceVariantInDenserWorldSlab(stdDesc, stdInfo, false);
        }

    private:
        static bool canUse4KbSmallTextureAlignment(const D3D12_RESOURCE_DESC& d) noexcept
        {
            U64 tileW = 0u;
            U64 tileH = 0u;
            switch (d.Format)
            {
            case DXGI_FORMAT_BC1_TYPELESS:
            case DXGI_FORMAT_BC1_UNORM:
            case DXGI_FORMAT_BC1_UNORM_SRGB:
            case DXGI_FORMAT_BC4_TYPELESS:
            case DXGI_FORMAT_BC4_UNORM:
            case DXGI_FORMAT_BC4_SNORM:
                tileW = 128u;
                tileH = 64u;
                break;
            case DXGI_FORMAT_BC2_TYPELESS:
            case DXGI_FORMAT_BC2_UNORM:
            case DXGI_FORMAT_BC2_UNORM_SRGB:
            case DXGI_FORMAT_BC3_TYPELESS:
            case DXGI_FORMAT_BC3_UNORM:
            case DXGI_FORMAT_BC3_UNORM_SRGB:
            case DXGI_FORMAT_BC5_TYPELESS:
            case DXGI_FORMAT_BC5_UNORM:
            case DXGI_FORMAT_BC5_SNORM:
            case DXGI_FORMAT_BC6H_TYPELESS:
            case DXGI_FORMAT_BC6H_UF16:
            case DXGI_FORMAT_BC6H_SF16:
            case DXGI_FORMAT_BC7_TYPELESS:
            case DXGI_FORMAT_BC7_UNORM:
            case DXGI_FORMAT_BC7_UNORM_SRGB:
            case DXGI_FORMAT_R8_TYPELESS:
            case DXGI_FORMAT_R8_UNORM:
            case DXGI_FORMAT_R8_UINT:
            case DXGI_FORMAT_R8_SNORM:
            case DXGI_FORMAT_R8_SINT:
            case DXGI_FORMAT_A8_UNORM:
                tileW = 64u;
                tileH = 64u;
                break;
            case DXGI_FORMAT_R8G8_TYPELESS:
            case DXGI_FORMAT_R8G8_UNORM:
            case DXGI_FORMAT_R8G8_UINT:
            case DXGI_FORMAT_R8G8_SNORM:
            case DXGI_FORMAT_R8G8_SINT:
            case DXGI_FORMAT_R16_TYPELESS:
            case DXGI_FORMAT_R16_FLOAT:
            case DXGI_FORMAT_R16_UNORM:
            case DXGI_FORMAT_R16_UINT:
            case DXGI_FORMAT_R16_SNORM:
            case DXGI_FORMAT_R16_SINT:
            case DXGI_FORMAT_B5G6R5_UNORM:
            case DXGI_FORMAT_B5G5R5A1_UNORM:
            case DXGI_FORMAT_B4G4R4A4_UNORM:
                tileW = 64u;
                tileH = 32u;
                break;
            case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            case DXGI_FORMAT_R8G8B8A8_UNORM:
            case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            case DXGI_FORMAT_R8G8B8A8_UINT:
            case DXGI_FORMAT_R8G8B8A8_SNORM:
            case DXGI_FORMAT_R8G8B8A8_SINT:
            case DXGI_FORMAT_B8G8R8A8_TYPELESS:
            case DXGI_FORMAT_B8G8R8A8_UNORM:
            case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            case DXGI_FORMAT_B8G8R8X8_TYPELESS:
            case DXGI_FORMAT_B8G8R8X8_UNORM:
            case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
            case DXGI_FORMAT_R10G10B10A2_TYPELESS:
            case DXGI_FORMAT_R10G10B10A2_UNORM:
            case DXGI_FORMAT_R10G10B10A2_UINT:
            case DXGI_FORMAT_R11G11B10_FLOAT:
            case DXGI_FORMAT_R9G9B9E5_SHAREDEXP:
            case DXGI_FORMAT_R16G16_TYPELESS:
            case DXGI_FORMAT_R16G16_FLOAT:
            case DXGI_FORMAT_R16G16_UNORM:
            case DXGI_FORMAT_R16G16_UINT:
            case DXGI_FORMAT_R16G16_SNORM:
            case DXGI_FORMAT_R16G16_SINT:
            case DXGI_FORMAT_R32_TYPELESS:
            case DXGI_FORMAT_R32_FLOAT:
            case DXGI_FORMAT_R32_UINT:
            case DXGI_FORMAT_R32_SINT:
                tileW = 32u;
                tileH = 32u;
                break;
            case DXGI_FORMAT_R16G16B16A16_TYPELESS:
            case DXGI_FORMAT_R16G16B16A16_FLOAT:
            case DXGI_FORMAT_R16G16B16A16_UNORM:
            case DXGI_FORMAT_R16G16B16A16_UINT:
            case DXGI_FORMAT_R16G16B16A16_SNORM:
            case DXGI_FORMAT_R16G16B16A16_SINT:
            case DXGI_FORMAT_R32G32_TYPELESS:
            case DXGI_FORMAT_R32G32_FLOAT:
            case DXGI_FORMAT_R32G32_UINT:
            case DXGI_FORMAT_R32G32_SINT:
                tileW = 32u;
                tileH = 16u;
                break;
            case DXGI_FORMAT_R32G32B32A32_TYPELESS:
            case DXGI_FORMAT_R32G32B32A32_FLOAT:
            case DXGI_FORMAT_R32G32B32A32_UINT:
            case DXGI_FORMAT_R32G32B32A32_SINT:
                tileW = 16u;
                tileH = 16u;
                break;
            default:
                return false;
            }
            const U64 tilesX = (d.Width + tileW - 1ull) / tileW;
            const U64 tilesY = (static_cast<U64>(d.Height) + tileH - 1ull) / tileH;
            const U64 arraySlices = std::max<U64>(1ull, static_cast<U64>(d.DepthOrArraySize));
            return (tilesX * tilesY * arraySlices) <= 16ull;
        }

        struct FreeRange
        {
            U64 offset = 0u;
            U64 size = 0u;
        };

        struct Slab
        {
            U32 slabId = 0u;
            ID3D12Device* device = nullptr;
            ID3D12Heap* heap = nullptr;
            U64 usedBytes = 0u;
            U32 liveCount = 0u;
            U64 lastTouchedFrameSerial = 0u;
            bool isWorldPool = true;
            std::vector<FreeRange> freeRanges;
        };
        std::atomic<U64> mCurrentFrameSerialAtomic{0u};

        class PlacedDestructorCallback final : public IUnknown
        {
        public:
            PlacedDestructorCallback(const void* resKey, const PlacedEntry& placed) noexcept
                : mResKey(resKey), mPlaced(placed)
            {
            }

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
            {
                if (!ppvObject) return E_POINTER;
                if (riid == __uuidof(IUnknown))
                {
                    *ppvObject = static_cast<IUnknown*>(this);
                    AddRef();
                    return S_OK;
                }
                *ppvObject = nullptr;
                return E_NOINTERFACE;
            }

            ULONG STDMETHODCALLTYPE AddRef() override
            {
                return static_cast<ULONG>(mRefCount.fetch_add(1u, std::memory_order_relaxed) + 1u);
            }

            ULONG STDMETHODCALLTYPE Release() override
            {
                const U32 rem = mRefCount.fetch_sub(1u, std::memory_order_acq_rel) - 1u;
                if (rem == 0u)
                {
                    if (mArmed)
                    {
                        D3D12TextureSlabAllocatorImpl::instance().onPlacedResourceDestroyed(mResKey, mPlaced);
                    }
                    delete this;
                }
                return static_cast<ULONG>(rem);
            }

            void arm() noexcept { mArmed = true; }

        private:
            std::atomic<U32> mRefCount{1u};
            const void* mResKey = nullptr;
            PlacedEntry mPlaced{};
            bool mArmed = false;
        };

        class CommittedWorldDestructorCallback final : public IUnknown
        {
        public:
            explicit CommittedWorldDestructorCallback(U64 allocBytes) noexcept
                : mAllocBytes(allocBytes)
            {
            }

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
            {
                if (!ppvObject) return E_POINTER;
                if (riid == __uuidof(IUnknown))
                {
                    *ppvObject = static_cast<IUnknown*>(this);
                    AddRef();
                    return S_OK;
                }
                *ppvObject = nullptr;
                return E_NOINTERFACE;
            }

            ULONG STDMETHODCALLTYPE AddRef() override
            {
                return static_cast<ULONG>(mRefCount.fetch_add(1u, std::memory_order_relaxed) + 1u);
            }

            ULONG STDMETHODCALLTYPE Release() override
            {
                const U32 rem = mRefCount.fetch_sub(1u, std::memory_order_acq_rel) - 1u;
                if (rem == 0u)
                {
                    if (mArmed && mAllocBytes > 0u)
                    {
                        D3D12TextureSlabAllocatorImpl::instance().onCommittedWorldResourceDestroyed(mAllocBytes);
                    }
                    delete this;
                }
                return static_cast<ULONG>(rem);
            }

            void arm() noexcept { mArmed = true; }

        private:
            std::atomic<U32> mRefCount{1u};
            U64 mAllocBytes = 0u;
            bool mArmed = false;
        };

        static bool canCarveFromSlabLocked(const Slab& slab, U64 alignment, U64 allocSize) noexcept
        {
            for (const FreeRange& r : slab.freeRanges)
            {
                const U64 alignedOff = (r.offset + alignment - 1ull) & ~(alignment - 1ull);
                const U64 rangeEnd = r.offset + r.size;
                if (alignedOff >= r.offset && alignedOff + allocSize <= rangeEnd)
                {
                    return true;
                }
            }
            return false;
        }

        void refreshWorldBackedAtomicLocked() noexcept
        {
            U64 worldSlabHeapBytes = mWarmWorldHeap ? kSlabBytes : 0u;
            for (const auto& slab : mSlabs)
            {
                if (slab.isWorldPool)
                {
                    worldSlabHeapBytes += kSlabBytes;
                }
            }
            mWorldBackedDxgiBytesAtomic.store(
                worldSlabHeapBytes + mWorldCommittedFallbackBytes,
                std::memory_order_release);
        }

        static ID3D12Heap* createTextureSlabHeap(
            ID3D12Device* dev,
            bool speculativePrewarm = false) noexcept
        {
            if (!dev) return nullptr;
            D3D12_HEAP_DESC heapDesc = {};
            heapDesc.SizeInBytes = kSlabBytes;
            heapDesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
            heapDesc.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
            heapDesc.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
            heapDesc.Properties.CreationNodeMask = 1u;
            heapDesc.Properties.VisibleNodeMask = 1u;
            heapDesc.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;

            ID3D12Heap* newHeap = nullptr;
            // Round 63 (ARCH C1 / Gap G7): Guard 64 MiB texture slabs with CREATE_NOT_RESIDENT
            // + EnqueueMakeResident(DENY_OVERBUDGET). Background prewarm drops on overbudget
            // instead of demoting live rendering arenas; mandatory on-demand slabs fall back
            // to standard residency so live frames never fail.
            const bool allowOverbudgetFallback = !speculativePrewarm;
            if (!firedodo_d3d12_residency_guard::createHeapWithResidencyGuard(
                    dev,
                    heapDesc,
                    D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES,
                    allowOverbudgetFallback,
                    &newHeap) || !newHeap)
            {
                if (newHeap) newHeap->Release();
                return nullptr;
            }
            (void)newHeap->SetName(L"Firedodo_TexSlabHeap64M");
            return newHeap;
        }

        void prewarmWorkerMain() noexcept
        {
            for (;;)
            {
                ID3D12Device* reqDev = nullptr;
                std::vector<ID3D12Heap*> toRelease;
                {
                    std::unique_lock<std::mutex> lock(mMutex);
                    mPrewarmCv.wait(lock, [this]() noexcept {
                        return mStopPrewarm || !mHeapsToRelease.empty() ||
                               (mWarmReqPending && mWarmReqDevice != nullptr);
                    });
                    if (!mHeapsToRelease.empty())
                    {
                        toRelease.swap(mHeapsToRelease);
                    }
                    if (mStopPrewarm)
                    {
                        if (mWarmReqDevice)
                        {
                            mWarmReqDevice->Release();
                            mWarmReqDevice = nullptr;
                        }
                        mWarmReqPending = false;
                        break;
                    }
                    if (mWarmReqPending && mWarmReqDevice != nullptr)
                    {
                        reqDev = mWarmReqDevice;
                        mWarmReqDevice = nullptr;
                        mWarmReqPending = false;
                    }
                }
                for (ID3D12Heap* h : toRelease)
                {
                    if (h) h->Release();
                }
                if (reqDev)
                {
                    ID3D12Heap* newHeap = createTextureSlabHeap(reqDev, /*speculativePrewarm=*/true);
                    ID3D12Heap* discardHeap = nullptr;
                    if (newHeap)
                    {
                        std::lock_guard<std::mutex> lock(mMutex);
                        if (!mStopPrewarm && mPrewarmAllowed && !mWarmWorldHeap && reqDev == mActiveWarmDevice)
                        {
                            mWarmWorldHeap = newHeap;
                            mWarmWorldDevice = reqDev;
                            refreshWorldBackedAtomicLocked();
                        }
                        else
                        {
                            discardHeap = newHeap;
                        }
                    }
                    if (discardHeap) discardHeap->Release();
                    reqDev->Release();
                }
            }
        }

        bool tryCarveFromSlabLocked(Slab& slab, U64 alignment, U64 allocSize, U64& outOffset) noexcept
        {
            for (std::size_t ri = 0u; ri < slab.freeRanges.size(); ++ri)
            {
                const FreeRange r = slab.freeRanges[ri];
                const U64 alignedOff = (r.offset + alignment - 1ull) & ~(alignment - 1ull);
                const U64 rangeEnd = r.offset + r.size;
                if (alignedOff >= r.offset && alignedOff + allocSize <= rangeEnd)
                {
                    const U64 prefix = alignedOff - r.offset;
                    const U64 suffixOff = alignedOff + allocSize;
                    const U64 suffix = rangeEnd - suffixOff;
                    if (prefix > 0u && suffix > 0u)
                    {
                        slab.freeRanges[ri] = {r.offset, prefix};
                        try
                        {
                            slab.freeRanges.insert(
                                slab.freeRanges.begin() + static_cast<std::ptrdiff_t>(ri + 1u),
                                FreeRange{suffixOff, suffix});
                        }
                        catch (...)
                        {
                            slab.freeRanges[ri] = r;
                            return false;
                        }
                    }
                    else if (prefix > 0u)
                    {
                        slab.freeRanges[ri] = {r.offset, prefix};
                    }
                    else if (suffix > 0u)
                    {
                        slab.freeRanges[ri] = {suffixOff, suffix};
                    }
                    else
                    {
                        slab.freeRanges.erase(slab.freeRanges.begin() + static_cast<std::ptrdiff_t>(ri));
                    }
                    slab.usedBytes += allocSize;
                    ++slab.liveCount;
                    slab.lastTouchedFrameSerial = mCurrentFrameSerialAtomic.load(std::memory_order_relaxed);
                    outOffset = alignedOff;
                    return true;
                }
            }
            return false;
        }

        void returnRangeLocked(const PlacedEntry& entry) noexcept
        {
            for (auto& slab : mSlabs)
            {
                if (slab.slabId != entry.slabId) continue;
                slab.usedBytes = (slab.usedBytes >= entry.size) ? (slab.usedBytes - entry.size) : 0u;
                if (slab.liveCount > 0u) --slab.liveCount;
                slab.lastTouchedFrameSerial = mCurrentFrameSerialAtomic.load(std::memory_order_relaxed);

                std::size_t insertPos = 0u;
                while (insertPos < slab.freeRanges.size() && slab.freeRanges[insertPos].offset < entry.offset)
                {
                    ++insertPos;
                }
                bool merged = false;
                if (insertPos > 0u)
                {
                    auto& prev = slab.freeRanges[insertPos - 1u];
                    if (prev.offset + prev.size == entry.offset)
                    {
                        prev.size += entry.size;
                        merged = true;
                        if (insertPos < slab.freeRanges.size() &&
                            prev.offset + prev.size == slab.freeRanges[insertPos].offset)
                        {
                            prev.size += slab.freeRanges[insertPos].size;
                            slab.freeRanges.erase(
                                slab.freeRanges.begin() + static_cast<std::ptrdiff_t>(insertPos));
                        }
                    }
                }
                if (!merged && insertPos < slab.freeRanges.size() &&
                    entry.offset + entry.size == slab.freeRanges[insertPos].offset)
                {
                    slab.freeRanges[insertPos].offset = entry.offset;
                    slab.freeRanges[insertPos].size += entry.size;
                    merged = true;
                }
                if (!merged)
                {
                    try
                    {
                        slab.freeRanges.insert(
                            slab.freeRanges.begin() + static_cast<std::ptrdiff_t>(insertPos),
                            FreeRange{entry.offset, entry.size});
                    }
                    catch (...)
                    {
                    }
                }
                return;
            }
        }

        bool tryPlaceInSlab(
            ID3D12Device* dev,
            const D3D12_RESOURCE_DESC& chosenDesc,
            const D3D12_RESOURCE_ALLOCATION_INFO& allocInfo,
            bool usedSmallAlign,
            bool isWorldTexture,
            D3D12_RESOURCE_STATES initialState,
            ID3D12Resource*& outResource,
            U64& outAllocBytes) noexcept
        {
            const U64 alignment = std::max<U64>(
                D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT,
                (allocInfo.Alignment != 0u && (allocInfo.Alignment & (allocInfo.Alignment - 1ull)) == 0u)
                    ? allocInfo.Alignment
                    : D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT);
            const U64 allocSize = (allocInfo.SizeInBytes + D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT - 1ull) &
                ~(static_cast<U64>(D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT) - 1ull);
            if (allocSize == 0u || allocSize > kMaxSuballocBytes) return false;

            U32 chosenSlabId = 0u;
            ID3D12Heap* chosenHeap = nullptr;
            U64 placedOffset = 0u;

            {
                std::lock_guard<std::mutex> lock(mMutex);
                // Pack into the fullest slab that can accommodate the allocation so sparse slabs drain to 0 and get reaped.
                std::size_t bestSlabIdx = mSlabs.size();
                U64 bestUsedBytes = 0u;
                for (std::size_t si = 0u; si < mSlabs.size(); ++si)
                {
                    const auto& slab = mSlabs[si];
                    if (slab.device != dev || !slab.heap || slab.isWorldPool != isWorldTexture) continue;
                    if (!canCarveFromSlabLocked(slab, alignment, allocSize)) continue;
                    if (bestSlabIdx == mSlabs.size() || slab.usedBytes >= bestUsedBytes)
                    {
                        bestSlabIdx = si;
                        bestUsedBytes = slab.usedBytes;
                    }
                }
                if (bestSlabIdx < mSlabs.size() &&
                    tryCarveFromSlabLocked(mSlabs[bestSlabIdx], alignment, allocSize, placedOffset))
                {
                    chosenSlabId = mSlabs[bestSlabIdx].slabId;
                    chosenHeap = mSlabs[bestSlabIdx].heap;
                    if (!isWorldTexture) mUiPlacedBytes += allocSize;
                    refreshWorldBackedAtomicLocked();
                }
            }

            if (!chosenHeap)
            {
                ID3D12Heap* newHeap = nullptr;
                bool tookWarmHeap = false;
                bool wakePrewarmReplenish = false;
                if (isWorldTexture)
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    if (mWarmWorldHeap && mWarmWorldDevice == dev)
                    {
                        newHeap = mWarmWorldHeap;
                        mWarmWorldHeap = nullptr;
                        mWarmWorldDevice = nullptr;
                        ++mWorldSlabWarmHits;
                        tookWarmHeap = true;
                        refreshWorldBackedAtomicLocked();
                        // Round 43: immediately replenish the single pre-warmed slab off-thread
                        // during streaming bursts instead of waiting until end-of-frame.
                        if (mPrewarmAllowed && mPrewarmStarted && !mWarmReqPending && mActiveWarmDevice == dev)
                        {
                            dev->AddRef();
                            mWarmReqDevice = dev;
                            mWarmReqPending = true;
                            wakePrewarmReplenish = true;
                        }
                    }
                }
                if (wakePrewarmReplenish) mPrewarmCv.notify_one();
                if (!newHeap)
                {
                    const auto tCreate0 = std::chrono::steady_clock::now();
                    newHeap = createTextureSlabHeap(dev);
                    if (!newHeap) return false;
                    if (isWorldTexture)
                    {
                        const double createMs = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - tCreate0).count();
                        std::lock_guard<std::mutex> lock(mMutex);
                        ++mWorldSlabSyncCreates;
                        if (createMs > mWorldSlabSyncMaxMs) mWorldSlabSyncMaxMs = createMs;
                    }
                }
                if (!isWorldTexture)
                {
                    setD3D12PageableResidencyPriorityHigh(dev, newHeap);
                }

                std::lock_guard<std::mutex> lock(mMutex);
                try
                {
                    Slab newSlab{};
                    newSlab.slabId = ++mNextSlabId;
                    newSlab.device = dev;
                    newSlab.heap = newHeap;
                    newSlab.isWorldPool = isWorldTexture;
                    newSlab.freeRanges.reserve(64u);
                    newSlab.freeRanges.push_back(FreeRange{0u, kSlabBytes});
                    if (!tryCarveFromSlabLocked(newSlab, alignment, allocSize, placedOffset))
                    {
                        newHeap->Release();
                        return false;
                    }
                    chosenSlabId = newSlab.slabId;
                    chosenHeap = newHeap;
                    mSlabs.push_back(std::move(newSlab));
                    if (!isWorldTexture) mUiPlacedBytes += allocSize;
                    refreshWorldBackedAtomicLocked();
                }
                catch (...)
                {
                    newHeap->Release();
                    return false;
                }
                (void)tookWarmHeap;
            }

            PlacedEntry entry{chosenSlabId, placedOffset, allocSize, usedSmallAlign, isWorldTexture};
            ID3D12Resource* placedRes = nullptr;
            const HRESULT hrPlace = dev->CreatePlacedResource(
                chosenHeap,
                placedOffset,
                &chosenDesc,
                initialState,
                nullptr,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&placedRes));
            if (FAILED(hrPlace) || !placedRes)
            {
                if (placedRes) placedRes->Release();
                std::lock_guard<std::mutex> lock(mMutex);
                if (!isWorldTexture) mUiPlacedBytes = (mUiPlacedBytes >= allocSize) ? (mUiPlacedBytes - allocSize) : 0u;
                returnRangeLocked(entry);
                refreshWorldBackedAtomicLocked();
                return false;
            }
            (void)placedRes->SetName(isWorldTexture ? L"Firedodo_WorldTexPlaced" : L"Firedodo_UiTexPlaced");

            const void* resKey = static_cast<const void*>(static_cast<IUnknown*>(placedRes));
            auto* cb = new (std::nothrow) PlacedDestructorCallback(resKey, entry);
            if (!cb)
            {
                placedRes->Release();
                std::lock_guard<std::mutex> lock(mMutex);
                if (!isWorldTexture) mUiPlacedBytes = (mUiPlacedBytes >= allocSize) ? (mUiPlacedBytes - allocSize) : 0u;
                returnRangeLocked(entry);
                refreshWorldBackedAtomicLocked();
                return false;
            }
            const HRESULT hrPriv = placedRes->SetPrivateDataInterface(kPlacedSlabPrivateGuid, cb);
            if (FAILED(hrPriv))
            {
                cb->Release();
                placedRes->Release();
                std::lock_guard<std::mutex> lock(mMutex);
                if (!isWorldTexture) mUiPlacedBytes = (mUiPlacedBytes >= allocSize) ? (mUiPlacedBytes - allocSize) : 0u;
                returnRangeLocked(entry);
                refreshWorldBackedAtomicLocked();
                return false;
            }

            {
                std::lock_guard<std::mutex> lock(mMutex);
                try
                {
                    mPlacedMap[resKey] = entry;
                    if (usedSmallAlign) ++mSmallAlignedCount;
                }
                catch (...)
                {
                    // Even if mPlacedMap insert fails, arming `cb` still guarantees range return on destruction.
                }
            }
            cb->arm();
            cb->Release();

            outResource = placedRes;
            outAllocBytes = allocSize;
            return true;
        }

    public:
        static D3D12TextureSlabAllocatorImpl& instance() noexcept
        {
            static D3D12TextureSlabAllocatorImpl* const sAlloc = new D3D12TextureSlabAllocatorImpl();
            return *sAlloc;
        }

    private:
        std::mutex mMutex;
        U32 mNextSlabId = 0u;
        U32 mSmallAlignedCount = 0u;
        U64 mUiPlacedBytes = 0u;
        U64 mWorldCommittedFallbackBytes = 0u;
        std::atomic<U64> mWorldBackedDxgiBytesAtomic{0u};
        std::vector<Slab> mSlabs;
        std::unordered_map<const void*, PlacedEntry> mPlacedMap;
        // Round 41: single-slab async pre-warmer for world texture heaps (off-render-thread CreateHeap).
        std::condition_variable mPrewarmCv;
        std::thread mPrewarmThread;
        bool mPrewarmStarted = false;
        bool mStopPrewarm = false;
        bool mPrewarmAllowed = false;
        bool mWarmReqPending = false;
        ID3D12Device* mActiveWarmDevice = nullptr;
        ID3D12Device* mWarmReqDevice = nullptr;
        ID3D12Device* mWarmWorldDevice = nullptr;
        ID3D12Heap* mWarmWorldHeap = nullptr;
        std::vector<ID3D12Heap*> mHeapsToRelease;
        U32 mWorldSlabWarmHits = 0u;
        U32 mWorldSlabSyncCreates = 0u;
        double mWorldSlabSyncMaxMs = 0.0;
        std::atomic<U64> mWorldSlabDefragMoves{0u};
    };
} // namespace

D3D12TextureSlabAllocator& D3D12TextureSlabAllocator::instance() noexcept
{
    static D3D12TextureSlabAllocator sFacade;
    return sFacade;
}

bool D3D12TextureSlabAllocator::allocateTexture2D(
    ID3D12Device* dev,
    const D3D12_RESOURCE_DESC& baseDesc,
    D3D12_RESOURCE_STATES initialState,
    ID3D12Resource*& outResource,
    U64& outAllocBytes,
    bool* outWasPlaced,
    bool isWorldTexture) noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().allocateTexture2D(
        dev, baseDesc, initialState, outResource, outAllocBytes, outWasPlaced, isWorldTexture);
}

U64 D3D12TextureSlabAllocator::reapEmptySlabs(U32 keepWarmEmptySlabs) noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().reapEmptySlabs(keepWarmEmptySlabs);
}

void D3D12TextureSlabAllocator::maintainWorldSlabPrewarm(ID3D12Device* dev, bool allowPrewarm) noexcept
{
    D3D12TextureSlabAllocatorImpl::instance().maintainWorldSlabPrewarm(dev, allowPrewarm);
}

void D3D12TextureSlabAllocator::noteFrameSerial(U64 frameSerial) noexcept
{
    D3D12TextureSlabAllocatorImpl::instance().noteFrameSerial(frameSerial);
}

void D3D12TextureSlabAllocator::releaseAllSlabs() noexcept
{
    D3D12TextureSlabAllocatorImpl::instance().releaseAllSlabs();
}

U64 D3D12TextureSlabAllocator::worldBackedDxgiBytesFast() const noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().worldBackedDxgiBytesFast();
}

D3D12TextureSlabAllocator::Stats D3D12TextureSlabAllocator::queryStats() noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().queryStats();
}

U32 D3D12TextureSlabAllocator::countWorldSlabsPinnedHighResidency() noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().countWorldSlabsPinnedHighResidency();
}

bool D3D12TextureSlabAllocator::isPlacedInSparseSlab(
    const void* resKey,
    U32 maxLiveInSparseSlab,
    U32 minTotalSlabs) noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().isPlacedInSparseSlab(
        resKey, maxLiveInSparseSlab, minTotalSlabs);
}

bool D3D12TextureSlabAllocator::isPlacedInSparseWorldSlab(
    const void* resKey,
    U64 maxUsedBytesInSparseSlab,
    U32 maxLiveInSparseSlab,
    U32 minWorldSlabs,
    U32* outSlabId) noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().isPlacedInSparseWorldSlab(
        resKey, maxUsedBytesInSparseSlab, maxLiveInSparseSlab, minWorldSlabs, outSlabId);
}

bool D3D12TextureSlabAllocator::tryPlaceInDenserWorldSlab(
    ID3D12Device* dev,
    U32 sourceSlabId,
    const D3D12_RESOURCE_DESC& baseDesc,
    D3D12_RESOURCE_STATES initialState,
    ID3D12Resource*& outResource,
    U64& outAllocBytes) noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().tryPlaceInDenserWorldSlab(
        dev, sourceSlabId, baseDesc, initialState, outResource, outAllocBytes);
}

U32 D3D12TextureSlabAllocator::selectSparsestWorldSlabsForDefrag(
    U64 maxUsedBytesInSparseSlab,
    U32 maxLiveInSparseSlab,
    U32 minWorldSlabs,
    U32* outSlabIds,
    U32 maxOut) noexcept
{
    return D3D12TextureSlabAllocatorImpl::instance().selectSparsestWorldSlabsForDefrag(
        maxUsedBytesInSparseSlab, maxLiveInSparseSlab, minWorldSlabs, outSlabIds, maxOut);
}

void D3D12TextureSlabAllocator::mapResourcesToTargetSlabRanks(
    const void* const* resKeys,
    U32 count,
    const U32* targetSlabIds,
    U32 targetCount,
    U32* outRanks) noexcept
{
    D3D12TextureSlabAllocatorImpl::instance().mapResourcesToTargetSlabRanks(
        resKeys, count, targetSlabIds, targetCount, outRanks);
}

void D3D12TextureSlabAllocator::noteWorldSlabDefragMove() noexcept
{
    D3D12TextureSlabAllocatorImpl::instance().noteWorldSlabDefragMove();
}
