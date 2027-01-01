// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_rtx_dxr_bvh.cpp
 * @brief DXR BLAS slab pool, compaction ring, and multi-part BVH cache implementation (M6b).
 */

#include "llviewerprecompiledheaders.h"
#include "llappviewer.h"
#include "llframetimer.h"
#include "firedodo_render_bridge_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"
#include "firedodo_d3d12_render_thread_internal.h"
#include "firedodo_d3d12_debug_text_atlas.h"
#include "firedodo_dxr_static_arena_policy.h"
#include "firedodo_d3d12_dxr_arena_moves_internal.h"
#include "firedodo_framegen_submission.h"
#include "firedodo_rr_guide_submission.h"
#include "firedodo_rr_guide_probe.h"
#include "firedodo_streamline_runtime.h"
#include "firedodo_streamline_framegen_delivery.h"
#include "firedodo_streamline_fg_active_pilot.h"
#include "firedodo_native_present_observer.h"
#include "firedodo_native_rtx_budget_probe.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <thread>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002u
#endif

#include "firedodo_d3d12_rtx_shared_internal.h"
#include "firedodo_d3d12_caps_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_rtx_dxr_raytracing_internal.h"
#include "firedodo_d3d12_root_sig_helper_internal.h"
#include "firedodo_d3d12_rtx_dxr_bvh_internal.h"

namespace firedodo_d3d12_rtx
{
ID3D12Resource*               sDynamicSkinnedBLASBuffer = nullptr;
ID3D12Resource*               sDynamicSkinnedScratchBuffer = nullptr;
UINT64                        sDynamicSkinnedBLASCapacity = 0u;
UINT64                        sDynamicSkinnedScratchCapacity = 0u;
ID3D12Resource*               sDynamicSkinnedLastVb = nullptr;
ID3D12Resource*               sDynamicSkinnedLastIb = nullptr;
std::uint32_t                 sDynamicSkinnedLastTriVertCount = 0u;
std::uint32_t                 sDynamicSkinnedLastIdxCount = 0u;
bool                          sDynamicSkinnedBLASBuilt = false;
D3D12_GPU_VIRTUAL_ADDRESS     sLastBuiltTLASSlot0BLASAddress = 0u;
D3D12_GPU_VIRTUAL_ADDRESS     sLastBuiltTLASSlot3BLASAddress = 0u;
std::uint32_t                 sLastBuiltTLASSkinnedTriVerts = 0u;

ID3D12Resource*               sStaticArenaBLASBuffer = nullptr;
ID3D12Resource*               sStaticArenaScratchBuffer = nullptr;
UINT64                        sStaticArenaBLASCapacity = 0u;
UINT64                        sStaticArenaScratchCapacity = 0u;
firedodo_dxr_static::BlasHistory sStaticArenaBlasHistory;

ID3D12RootSignature*          sDxrBindlessRootSig = nullptr;
ID3D12PipelineState*          sDxrBindlessCsPso = nullptr;
ID3D12PipelineState*          sDxrSunShadowOnlyPso = nullptr;
ID3D12PipelineState*          sDxrRestirTemporalPso = nullptr;
ID3D12PipelineState*          sDxrRestirSpatialShadePso = nullptr;
ID3D12PipelineState*          sDxrRestirDenoisePso = nullptr;
ID3D12PipelineState*          sDxrRestirGiTemporalPso = nullptr;
ID3D12PipelineState*          sDxrRestirGiSpatialPso = nullptr;
ID3D12PipelineState*          sDxrRadCacheResolvePso = nullptr;
ID3D12PipelineState*          sDxrWaterReflPso = nullptr;
ID3D12PipelineState*          sDxrAirLightPso = nullptr;
ID3D12RootSignature*          sDxrNrcTrainRootSig = nullptr;
ID3D12PipelineState*          sDxrNrcTrainGradPso = nullptr;
ID3D12PipelineState*          sDxrNrcTrainOptPso = nullptr;
ID3D12RootSignature*          sDxrOmmBakeRootSig = nullptr;
ID3D12PipelineState*          sDxrOmmBakePso = nullptr;
ID3D12StateObject*            sDxrSerRtPso = nullptr;
ID3D12Resource*               sDxrSerSbtUpload = nullptr;
ID3D12Resource*               sDxrOmmBakeStagingRaw[3] = {};
UINT64                        sDxrOmmBakeStagingRawCap[3] = {};
ID3D12Resource*               sDxrOmmBakeStagingDescs[3] = {};
UINT64                        sDxrOmmBakeStagingDescsCap[3] = {};
bool                          sDxrSm69OmmPsoActive = false;
bool                          sDxrSerActuallyReorders = false;
bool                          sDxrSerRtPsoActive = false;
ID3D12Resource*               sDxrBindlessCbUpload = nullptr;
uint8_t*                      sDxrBindlessCbMapped = nullptr;
ID3D12Resource*               sDxrSkyExtUpload = nullptr;
uint8_t*                      sDxrSkyExtMapped = nullptr;
ID3D12Resource*               sDxrFallbackMetaUpload = nullptr;
uint8_t*                      sDxrFallbackMetaMapped = nullptr;
uint8_t*                      sDxrInstanceDescMapped = nullptr;
bool                          sDxrBindlessCompileAttempted = false;

void unmapDxrUploadPointer(ID3D12Resource* res, uint8_t*& mappedPtr) noexcept
{
    if (res && mappedPtr)
    {
        res->Unmap(0u, nullptr);
    }
    mappedPtr = nullptr;
}

uint8_t* mapDxrUploadPersistent(ID3D12Resource* res, uint8_t*& mappedPtr) noexcept
{
    if (!res)
    {
        mappedPtr = nullptr;
        return nullptr;
    }
    if (mappedPtr)
    {
        return mappedPtr;
    }
    void* ptr = nullptr;
    if (FAILED(res->Map(0u, nullptr, &ptr)) || !ptr)
    {
        mappedPtr = nullptr;
        return nullptr;
    }
    mappedPtr = static_cast<uint8_t*>(ptr);
    return mappedPtr;
}

bool sameDxrGeometryKey(
    const firedodo_dxr_static::GeometryKey& a,
    const firedodo_dxr_static::GeometryKey& b) noexcept
{
    return a.vertices == b.vertices &&
           a.indices == b.indices &&
           a.vertexCount == b.vertexCount &&
           a.indexCount == b.indexCount &&
           a.contentRevision == b.contentRevision &&
           a.firstIndex == b.firstIndex &&
           a.baseVertex == b.baseVertex;
}

void DxrBlasSlabPool::coalesceFreeRange(std::vector<FreeRange>& ranges, UINT64 offset, UINT64 size)
{
    if (size == 0u)
    {
        return;
    }
    auto it = std::lower_bound(
        ranges.begin(),
        ranges.end(),
        offset,
        [](const FreeRange& r, UINT64 off) noexcept { return r.offset < off; });
    it = ranges.insert(it, FreeRange{ offset, size });
    if (it != ranges.begin())
    {
        auto prev = it - 1;
        if (prev->offset + prev->size == it->offset)
        {
            prev->size += it->size;
            // Continue from the merged range so its right neighbor is checked.
            it = ranges.erase(it) - 1;
        }
    }
    auto next = it + 1;
    if (next != ranges.end() && it->offset + it->size == next->offset)
    {
        it->size += next->size;
        ranges.erase(next);
    }
}

bool DxrBlasSlabPool::hasAnyResources() const noexcept
{
    if (totalDedicatedBytes > 0u)
    {
        return true;
    }
    for (const auto& slab : slabs)
    {
        if (slab.resource != nullptr)
        {
            return true;
        }
    }
    return false;
}

UINT64 DxrBlasSlabPool::totalUsedBytes() const noexcept
{
    return totalSuballocatedBytes + totalDedicatedBytes;
}

void DxrBlasSlabPool::reclaimCompletedFrees(
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount,
    const char* reason) noexcept
{
    try
    {
        if (!deferredFrees.empty())
        {
            const bool hasAsyncDxrFence = (sAsyncDxrCompute.fence != nullptr);
            const UINT64 asyncDxrCompleted = hasAsyncDxrFence ? sAsyncDxrCompute.fence->GetCompletedValue() : 0u;
            std::size_t writeIdx = 0u;
            for (std::size_t i = 0u; i < deferredFrees.size(); ++i)
            {
                const DeferredFree df = deferredFrees[i];
                const bool bridgeRetired =
                    (df.lastSubmittedFence == 0u) ||
                    (completedBridgeFence != UINT64_MAX && completedBridgeFence >= df.lastSubmittedFence);
                const bool asyncDxrRetired =
                    (df.lastAsyncDxrFence == 0u) ||
                    !hasAsyncDxrFence ||
                    (asyncDxrCompleted != UINT64_MAX && asyncDxrCompleted >= df.lastAsyncDxrFence);
                if (bridgeRetired && asyncDxrRetired)
                {
                    if (df.slabIdx < slabs.size() && slabs[df.slabIdx].resource != nullptr)
                    {
                        coalesceFreeRange(slabs[df.slabIdx].freeRanges, df.offset, df.size);
                    }
                }
                else
                {
                    deferredFrees[writeIdx++] = df;
                }
            }
            deferredFrees.resize(writeIdx);
        }

        // Paket K: Keep up to warmSlabsToKeep (4 x 16 MiB static, 2 x 16 MiB skinned, 1 x 16 MiB OMM)
        // warm while DXR is active and require 600 idle reclaim calls before retiring surplus slabs,
        // eliminating 40-68 ms WDDM CreateCommittedResource BLAS slab stalls across teleports.
        constexpr std::uint32_t kSurplusSlabIdleRetireCalls = 600u;
        const std::size_t keepWarmCount = std::max<std::size_t>(1u, warmSlabsToKeep);
        std::size_t activeSlabCount = 0u;
        for (auto& s : slabs)
        {
            if (s.resource != nullptr)
            {
                ++activeSlabCount;
                if (s.liveAllocCount != 0u || s.liveBytes != 0u)
                {
                    s.idleReclaimCalls = 0u;
                }
            }
        }
        if (activeSlabCount > keepWarmCount)
        {
            for (std::size_t si = 0u; si < slabs.size() && activeSlabCount > keepWarmCount; ++si)
            {
                Slab& s = slabs[si];
                if (!s.resource || s.liveAllocCount != 0u || s.liveBytes != 0u)
                {
                    continue;
                }
                bool hasPendingDeferred = false;
                for (const auto& df : deferredFrees)
                {
                    if (df.slabIdx == si)
                    {
                        hasPendingDeferred = true;
                        break;
                    }
                }
                if (hasPendingDeferred)
                {
                    s.idleReclaimCalls = 0u;
                    continue;
                }
                if (++s.idleReclaimCalls < kSurplusSlabIdleRetireCalls)
                {
                    continue;
                }
                if (retireD3D12ResourceFenceDeferredOrDrain(
                        s.resource, s.capacityBytes,
                        devicePtr, queuePtr,
                        mainFencePtr, mainFenceEvent, mainFenceValue,
                        presentFencePtr, presentFenceEvent, presentFenceValue,
                        presentCount, reason))
                {
                    s.baseGpuVa = 0u;
                    s.capacityBytes = 0u;
                    s.idleReclaimCalls = 0u;
                    s.freeRanges.clear();
                    --activeSlabCount;
                }
            }
        }
    }
    catch (...)
    {
    }
}

    namespace
    {
        // Paket L: Background 16 MiB DXR BLAS/OMM slab pre-allocator.
        // ID3D12Device::CreateCommittedResource is free-threaded; creating the next 16 MiB
        // RAYTRACING_ACCELERATION_STRUCTURE slab on a worker thread eliminates 36-75 ms
        // synchronous WDDM stalls inside DxrStaticBlasPrepare and BLAS compaction.
        struct DxrBlasSlabPreallocPool
        {
            static constexpr std::uint32_t kMaxReadySlabs = 2u;

            struct ReadySlab
            {
                ID3D12Device5* dev = nullptr;
                ID3D12Resource* res = nullptr;
            };

            std::mutex mtx;
            std::condition_variable cv;
            std::thread worker;
            bool workerStarted = false;
            bool workerFailed = false;
            bool stop = false;
            bool creating = false;
            ID3D12Device5* requestedDev = nullptr;
            std::uint32_t requestedCount = 0u;
            std::vector<ReadySlab> readySlabs;

            ~DxrBlasSlabPreallocPool()
            {
                std::vector<ReadySlab> dropSlabs;
                ID3D12Device5* dropDev = nullptr;
                std::thread detachWorker;
                {
                    std::lock_guard<std::mutex> lk(mtx);
                    stop = true;
                    requestedCount = 0u;
                    dropDev = requestedDev;
                    requestedDev = nullptr;
                    dropSlabs.swap(readySlabs);
                    if (worker.joinable())
                    {
                        detachWorker = std::move(worker);
                    }
                    workerStarted = false;
                }
                cv.notify_all();
                // Never join under Windows loader lock during static teardown; explicit
                // shutdownAndJoin() joins cleanly before ID3D12Device teardown.
                if (detachWorker.joinable())
                {
                    detachWorker.detach();
                }
                for (auto& rs : dropSlabs)
                {
                    if (rs.res) rs.res->Release();
                }
                if (dropDev) dropDev->Release();
            }

            void workerMain() noexcept
            {
                for (;;)
                {
                    ID3D12Device5* dev = nullptr;
                    {
                        std::unique_lock<std::mutex> lk(mtx);
                        cv.wait(lk, [&]() {
                            return stop ||
                                (requestedDev != nullptr &&
                                 readySlabs.size() < requestedCount &&
                                 readySlabs.size() < kMaxReadySlabs);
                        });
                        if (stop)
                        {
                            return;
                        }
                        dev = requestedDev;
                        if (!dev)
                        {
                            continue;
                        }
                        dev->AddRef();
                        creating = true;
                    }

                    D3D12_HEAP_PROPERTIES defaultHeap = {};
                    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

                    D3D12_RESOURCE_DESC slabDesc = {};
                    slabDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                    slabDesc.Width = DxrBlasSlabPool::kSlabBytes;
                    slabDesc.Height = 1u;
                    slabDesc.DepthOrArraySize = 1u;
                    slabDesc.MipLevels = 1u;
                    slabDesc.SampleDesc.Count = 1u;
                    slabDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                    slabDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

                    ID3D12Resource* newSlabRes = nullptr;
                    const HRESULT hr = dev->CreateCommittedResource(
                        &defaultHeap,
                        D3D12_HEAP_FLAG_NONE,
                        &slabDesc,
                        D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
                        nullptr,
                        __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&newSlabRes));
                    if (SUCCEEDED(hr) && newSlabRes)
                    {
                        (void)newSlabRes->SetName(L"Firedodo_DxrBlasSlab16MB");
                    }
                    else
                    {
                        if (newSlabRes)
                        {
                            newSlabRes->Release();
                            newSlabRes = nullptr;
                        }
                    }

                    ID3D12Resource* dropRes = nullptr;
                    {
                        std::lock_guard<std::mutex> lk(mtx);
                        creating = false;
                        if (newSlabRes)
                        {
                            if (!stop &&
                                requestedDev == dev &&
                                readySlabs.size() < kMaxReadySlabs)
                            {
                                try
                                {
                                    readySlabs.push_back(ReadySlab{ dev, newSlabRes });
                                    newSlabRes = nullptr;
                                }
                                catch (...)
                                {
                                    dropRes = newSlabRes;
                                    newSlabRes = nullptr;
                                }
                            }
                            else
                            {
                                dropRes = newSlabRes;
                                newSlabRes = nullptr;
                            }
                        }
                        else if (requestedDev == dev)
                        {
                            // Avoid tight spin loop if WDDM allocation fails (e.g. OOM).
                            requestedCount = static_cast<std::uint32_t>(readySlabs.size());
                        }
                    }
                    if (dropRes)
                    {
                        dropRes->Release();
                    }
                    dev->Release();
                }
            }

            bool isAvailable() noexcept
            {
                std::lock_guard<std::mutex> lk(mtx);
                return !workerFailed;
            }

            bool hasReadySpare(ID3D12Device5* dev) noexcept
            {
                if (!dev)
                {
                    return false;
                }
                std::lock_guard<std::mutex> lk(mtx);
                for (const auto& rs : readySlabs)
                {
                    if (rs.dev == dev && rs.res != nullptr)
                    {
                        return true;
                    }
                }
                return false;
            }

            void requestSpare(ID3D12Device5* dev, std::uint32_t targetCount = 1u) noexcept
            {
                if (!dev || targetCount == 0u)
                {
                    return;
                }
                const std::uint32_t clampedTarget = std::min<std::uint32_t>(targetCount, kMaxReadySlabs);
                std::vector<ReadySlab> staleSlabs;
                ID3D12Device5* staleDev = nullptr;
                bool shouldNotify = false;
                {
                    std::lock_guard<std::mutex> lk(mtx);
                    if (workerFailed)
                    {
                        return;
                    }
                    if (!workerStarted)
                    {
                        stop = false;
                        try
                        {
                            worker = std::thread(&DxrBlasSlabPreallocPool::workerMain, this);
                            workerStarted = true;
                        }
                        catch (...)
                        {
                            workerFailed = true;
                            return;
                        }
                    }
                    if (requestedDev != dev)
                    {
                        staleDev = requestedDev;
                        requestedDev = dev;
                        requestedDev->AddRef();
                        staleSlabs.swap(readySlabs);
                        requestedCount = clampedTarget;
                        shouldNotify = true;
                    }
                    else if (requestedCount < clampedTarget)
                    {
                        requestedCount = clampedTarget;
                        shouldNotify = true;
                    }
                    else if (readySlabs.size() < requestedCount && !creating)
                    {
                        shouldNotify = true;
                    }
                }
                if (shouldNotify)
                {
                    cv.notify_one();
                }
                for (auto& rs : staleSlabs)
                {
                    if (rs.res) rs.res->Release();
                }
                if (staleDev)
                {
                    staleDev->Release();
                }
            }

            ID3D12Resource* takeReadySpare(ID3D12Device5* dev) noexcept
            {
                if (!dev)
                {
                    return nullptr;
                }
                ID3D12Resource* outRes = nullptr;
                std::vector<ReadySlab> staleSlabs;
                {
                    std::lock_guard<std::mutex> lk(mtx);
                    std::size_t writeIdx = 0u;
                    for (std::size_t i = 0u; i < readySlabs.size(); ++i)
                    {
                        const ReadySlab rs = readySlabs[i];
                        if (!outRes && rs.dev == dev && rs.res != nullptr)
                        {
                            outRes = rs.res;
                            continue;
                        }
                        if (rs.dev != dev)
                        {
                            staleSlabs.push_back(rs);
                            continue;
                        }
                        readySlabs[writeIdx++] = rs;
                    }
                    readySlabs.resize(writeIdx);
                }
                for (auto& rs : staleSlabs)
                {
                    if (rs.res) rs.res->Release();
                }
                return outRes;
            }

            void clearSparesAndCancelRequests() noexcept
            {
                std::vector<ReadySlab> dropSlabs;
                ID3D12Device5* dropDev = nullptr;
                {
                    std::lock_guard<std::mutex> lk(mtx);
                    requestedCount = 0u;
                    dropDev = requestedDev;
                    requestedDev = nullptr;
                    dropSlabs.swap(readySlabs);
                }
                for (auto& rs : dropSlabs)
                {
                    if (rs.res) rs.res->Release();
                }
                if (dropDev)
                {
                    dropDev->Release();
                }
            }

            void shutdownAndJoin() noexcept
            {
                std::vector<ReadySlab> dropSlabs;
                ID3D12Device5* dropDev = nullptr;
                std::thread joinWorker;
                {
                    std::lock_guard<std::mutex> lk(mtx);
                    stop = true;
                    requestedCount = 0u;
                    dropDev = requestedDev;
                    requestedDev = nullptr;
                    dropSlabs.swap(readySlabs);
                    if (worker.joinable())
                    {
                        joinWorker = std::move(worker);
                    }
                    workerStarted = false;
                }
                cv.notify_all();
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
                for (auto& rs : dropSlabs)
                {
                    if (rs.res) rs.res->Release();
                }
                if (dropDev)
                {
                    dropDev->Release();
                }
            }
        };

        DxrBlasSlabPreallocPool& dxrBlasSlabPrealloc() noexcept
        {
            static DxrBlasSlabPreallocPool sPool;
            return sPool;
        }
    } // namespace

UINT64 DxrBlasSlabPool::totalFreeBytes() const noexcept
{
    UINT64 total = 0u;
    for (const auto& s : slabs)
    {
        if (!s.resource)
        {
            continue;
        }
        for (const auto& fr : s.freeRanges)
        {
            total += fr.size;
        }
    }
    return total;
}

bool DxrBlasSlabPool::hasRoomInExistingSlabs(UINT64 reqBytes) const noexcept
{
    const UINT64 alignedBytes = std::max<UINT64>(
        kAlignBytes, (reqBytes + (kAlignBytes - 1ULL)) & ~(kAlignBytes - 1ULL));
    if (alignedBytes > kDedicatedThresholdBytes)
    {
        return false;
    }
    for (const auto& s : slabs)
    {
        if (!s.resource)
        {
            continue;
        }
        for (const auto& fr : s.freeRanges)
        {
            if (fr.size >= alignedBytes)
            {
                return true;
            }
        }
    }
    return false;
}

bool DxrBlasSlabPool::hasRoomOrReadySpare(ID3D12Device5* dev5, UINT64 reqBytes) const noexcept
{
    const UINT64 alignedBytes = std::max<UINT64>(
        kAlignBytes, (reqBytes + (kAlignBytes - 1ULL)) & ~(kAlignBytes - 1ULL));
    if (alignedBytes > kDedicatedThresholdBytes)
    {
        return false;
    }
    if (hasRoomInExistingSlabs(alignedBytes))
    {
        return true;
    }
    return dxrBlasSlabPrealloc().hasReadySpare(dev5);
}

void DxrBlasSlabPool::prefetchSpareSlabIfNeeded(
    ID3D12Device5* dev5,
    UINT64 freeHeadroomThresholdBytes) noexcept
{
    if (!dev5)
    {
        return;
    }
    if (totalFreeBytes() < freeHeadroomThresholdBytes)
    {
        dxrBlasSlabPrealloc().requestSpare(dev5, 1u);
    }
}

bool DxrBlasSlabPool::allocate(
    ID3D12Device5* dev5,
    UINT64 reqBytes,
    DxrBlasAllocation& outAlloc,
    bool allowSyncSlabCreate) noexcept
{
    outAlloc = {};
    if (!dev5)
    {
        return false;
    }
    const UINT64 alignedBytes = std::max<UINT64>(
        kAlignBytes, (reqBytes + (kAlignBytes - 1ULL)) & ~(kAlignBytes - 1ULL));

    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

    if (alignedBytes > kDedicatedThresholdBytes)
    {
        if (!allowSyncSlabCreate)
        {
            return false;
        }
        const UINT64 dedBytes = (alignedBytes + 65535ULL) & ~65535ULL;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = dedBytes;
        desc.Height = 1u;
        desc.DepthOrArraySize = 1u;
        desc.MipLevels = 1u;
        desc.SampleDesc.Count = 1u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        ID3D12Resource* dedicated = nullptr;
        if (FAILED(dev5->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&dedicated))) ||
            !dedicated)
        {
            return false;
        }
        (void)dedicated->SetName(L"Firedodo_DxrBlasDedicated");
        ++createdResourceCount;
        outAlloc.slabIdx = UINT32_MAX;
        outAlloc.byteOffset = 0u;
        outAlloc.byteSize = dedBytes;
        outAlloc.gpuVa = dedicated->GetGPUVirtualAddress();
        outAlloc.dedicatedRes = dedicated;
        totalDedicatedBytes += dedBytes;
        return true;
    }

    try
    {
        for (std::size_t si = 0u; si < slabs.size(); ++si)
        {
            Slab& s = slabs[si];
            if (!s.resource)
            {
                continue;
            }
            for (std::size_t ri = 0u; ri < s.freeRanges.size(); ++ri)
            {
                FreeRange& fr = s.freeRanges[ri];
                if (fr.size >= alignedBytes)
                {
                    const UINT64 chosenOffset = fr.offset;
                    if (fr.size == alignedBytes)
                    {
                        s.freeRanges.erase(s.freeRanges.begin() + static_cast<std::ptrdiff_t>(ri));
                    }
                    else
                    {
                        fr.offset += alignedBytes;
                        fr.size -= alignedBytes;
                    }
                    s.liveBytes += alignedBytes;
                    ++s.liveAllocCount;
                    s.idleReclaimCalls = 0u;
                    totalSuballocatedBytes += alignedBytes;

                    outAlloc.slabIdx = static_cast<std::uint32_t>(si);
                    outAlloc.byteOffset = chosenOffset;
                    outAlloc.byteSize = alignedBytes;
                    outAlloc.gpuVa = s.baseGpuVa + chosenOffset;
                    outAlloc.dedicatedRes = nullptr;
                    if (totalFreeBytes() < kSlabBytes)
                    {
                        dxrBlasSlabPrealloc().requestSpare(dev5, 1u);
                    }
                    return true;
                }
            }
        }

        ID3D12Resource* newSlabRes = dxrBlasSlabPrealloc().takeReadySpare(dev5);
        if (newSlabRes != nullptr)
        {
            ++asyncSpareAdoptedCount;
            dxrBlasSlabPrealloc().requestSpare(dev5, 2u);
        }
        else
        {
            dxrBlasSlabPrealloc().requestSpare(dev5, 2u);
            if (!allowSyncSlabCreate)
            {
                return false;
            }
            D3D12_RESOURCE_DESC slabDesc = {};
            slabDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            slabDesc.Width = kSlabBytes;
            slabDesc.Height = 1u;
            slabDesc.DepthOrArraySize = 1u;
            slabDesc.MipLevels = 1u;
            slabDesc.SampleDesc.Count = 1u;
            slabDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            slabDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            if (FAILED(dev5->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &slabDesc,
                    D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newSlabRes))) ||
                !newSlabRes)
            {
                return false;
            }

            (void)newSlabRes->SetName(L"Firedodo_DxrBlasSlab16MB");
            ++createdResourceCount;
        }

        std::size_t targetSlabIdx = slabs.size();
        for (std::size_t si = 0u; si < slabs.size(); ++si)
        {
            if (!slabs[si].resource)
            {
                targetSlabIdx = si;
                break;
            }
        }
        if (targetSlabIdx == slabs.size())
        {
            slabs.emplace_back();
        }

        Slab& ns = slabs[targetSlabIdx];
        ns.resource = newSlabRes;
        ns.baseGpuVa = newSlabRes->GetGPUVirtualAddress();
        ns.idleReclaimCalls = 0u;
        ns.capacityBytes = kSlabBytes;
        ns.liveBytes = alignedBytes;
        ns.liveAllocCount = 1u;
        ns.freeRanges.clear();
        if (kSlabBytes > alignedBytes)
        {
            ns.freeRanges.push_back(FreeRange{ alignedBytes, kSlabBytes - alignedBytes });
        }
        totalSuballocatedBytes += alignedBytes;

        outAlloc.slabIdx = static_cast<std::uint32_t>(targetSlabIdx);
        outAlloc.byteOffset = 0u;
        outAlloc.byteSize = alignedBytes;
        outAlloc.gpuVa = ns.baseGpuVa;
        outAlloc.dedicatedRes = nullptr;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool DxrBlasSlabPool::freeAllocation(
    DxrBlasAllocation& ioAlloc,
    U64 lastSubmittedFence,
    bool wasBuilt,
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount,
    const char* reason,
    U64 lastAsyncDxrFence) noexcept
{
    if (!ioAlloc.valid())
    {
        ioAlloc = {};
        return true;
    }
    if (ioAlloc.dedicatedRes != nullptr)
    {
        const UINT64 cap = ioAlloc.byteSize;
        if (!retireD3D12ResourceFenceDeferredOrDrain(
                ioAlloc.dedicatedRes, cap,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, reason))
        {
            return false;
        }
        if (totalDedicatedBytes >= cap) totalDedicatedBytes -= cap;
        else totalDedicatedBytes = 0u;
        ioAlloc = {};
        return true;
    }

    if (ioAlloc.slabIdx < slabs.size() && slabs[ioAlloc.slabIdx].resource != nullptr)
    {
        Slab& s = slabs[ioAlloc.slabIdx];
        if (s.liveBytes >= ioAlloc.byteSize) s.liveBytes -= ioAlloc.byteSize;
        else s.liveBytes = 0u;
        if (s.liveAllocCount > 0u) --s.liveAllocCount;
        if (totalSuballocatedBytes >= ioAlloc.byteSize) totalSuballocatedBytes -= ioAlloc.byteSize;
        else totalSuballocatedBytes = 0u;

        const bool hasAsyncDxrFence = (sAsyncDxrCompute.fence != nullptr);
        const UINT64 asyncDxrCompleted = hasAsyncDxrFence ? sAsyncDxrCompute.fence->GetCompletedValue() : 0u;
        const bool asyncDxrRetired =
            (lastAsyncDxrFence == 0u) ||
            !hasAsyncDxrFence ||
            (asyncDxrCompleted != UINT64_MAX && asyncDxrCompleted >= lastAsyncDxrFence);
        const bool safeImmediateReuse =
            !wasBuilt ||
            ((lastSubmittedFence == 0u ||
              (completedBridgeFence != UINT64_MAX && completedBridgeFence >= lastSubmittedFence)) &&
             asyncDxrRetired);
        try
        {
            if (safeImmediateReuse)
            {
                coalesceFreeRange(s.freeRanges, ioAlloc.byteOffset, ioAlloc.byteSize);
            }
            else
            {
                deferredFrees.push_back(DeferredFree{
                    ioAlloc.slabIdx, ioAlloc.byteOffset, ioAlloc.byteSize,
                    lastSubmittedFence, lastAsyncDxrFence });
            }
        }
        catch (...)
        {
        }
    }
    ioAlloc = {};
    return true;
}

bool DxrBlasSlabPool::retireAllSlabsFenceSafe(
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount,
    const char* reason) noexcept
{
    dxrBlasSlabPrealloc().clearSparesAndCancelRequests();
    bool allRetired = true;
    for (auto& s : slabs)
    {
        if (s.resource)
        {
            if (!retireD3D12ResourceFenceDeferredOrDrain(
                    s.resource, s.capacityBytes,
                    devicePtr, queuePtr,
                    mainFencePtr, mainFenceEvent, mainFenceValue,
                    presentFencePtr, presentFenceEvent, presentFenceValue,
                    presentCount, reason))
            {
                allRetired = false;
                continue;
            }
            s.baseGpuVa = 0u;
            s.capacityBytes = 0u;
            s.liveBytes = 0u;
            s.liveAllocCount = 0u;
            s.freeRanges.clear();
        }
    }
    if (allRetired)
    {
        slabs.clear();
        deferredFrees.clear();
        totalSuballocatedBytes = 0u;
    }
    return allRetired;
}

void DxrBlasSlabPool::releaseAllAssumedDrained() noexcept
{
    dxrBlasSlabPrealloc().shutdownAndJoin();
    for (auto& s : slabs)
    {
        if (s.resource)
        {
            s.resource->Release();
            s.resource = nullptr;
        }
        s.baseGpuVa = 0u;
        s.capacityBytes = 0u;
        s.liveBytes = 0u;
        s.liveAllocCount = 0u;
        s.freeRanges.clear();
    }
    slabs.clear();
    deferredFrees.clear();
    totalSuballocatedBytes = 0u;
    totalDedicatedBytes = 0u;
}

UINT64 DxrBlasSlabPool::totalCapacityBytes() const noexcept
{
    UINT64 total = totalDedicatedBytes;
    for (const auto& s : slabs)
    {
        if (s.resource)
        {
            total += s.capacityBytes;
        }
    }
    return total;
}

DxrBlasSlabPool sStaticBlasSlabPool;
DxrBlasSlabPool sStaticOmmSlabPool;
DxrBlasSlabPool sSkinnedBlasSlabPool;
std::uint64_t sStaticBlasFrameSerial = 0u;
std::uint64_t sSkinnedBlasFrameSerial = 0u;

float extractStaticPartCamDistSq(
    const FiredodoDxrStaticPartV1& part,
    float camX,
    float camY,
    float camZ) noexcept
{
    // R78: Prefer live world-space center over snapshot-time packed distance so 24m foliage
    // alpha-cutout LOD updates dynamically as the camera moves during snapshot reuse.
    if (part.hasWorldCenter)
    {
        const float dx = part.worldCenter[0] - camX;
        const float dy = part.worldCenter[1] - camY;
        const float dz = part.worldCenter[2] - camZ;
        return dx * dx + dy * dy + dz * dz;
    }
    const std::uint32_t packed = part.instanceMeta.samplerHeapIdx;
    if ((packed & 0x10000000u) != 0u)
    {
        const float distM = static_cast<float>((packed >> 8u) & 0xFFFFFu) * 0.01f;
        return distM * distM;
    }
    const float dx = part.worldTransform[3] - camX;
    const float dy = part.worldTransform[7] - camY;
    const float dz = part.worldTransform[11] - camZ;
    return dx * dx + dy * dy + dz * dz;
}

float extractStaticPartEdgeDistSq(
    const FiredodoDxrStaticPartV1& part,
    float camX,
    float camY,
    float camZ) noexcept
{
    const float centerDistSq = extractStaticPartCamDistSq(part, camX, camY, camZ);
    float radius = 0.0f;
    if (part.skinnedAabbExtent > 0.0f && std::isfinite(part.skinnedAabbExtent))
    {
        radius = std::min(part.skinnedAabbExtent * 0.5f, 256.0f);
    }
    else
    {
        // Conservative world bounding radius from worldTransform column scales (SL prims are unit-sized).
        const float* m = part.worldTransform;
        const float sx2 = m[0] * m[0] + m[4] * m[4] + m[8] * m[8];
        const float sy2 = m[1] * m[1] + m[5] * m[5] + m[9] * m[9];
        const float sz2 = m[2] * m[2] + m[6] * m[6] + m[10] * m[10];
        const float diagSq = sx2 + sy2 + sz2;
        if (diagSq > 0.0f && std::isfinite(diagSq))
        {
            radius = std::min(std::sqrt(diagSq) * 0.5f, 64.0f);
        }
    }
    if (radius <= 0.0f)
    {
        return centerDistSq;
    }
    const float effDist = std::max(0.0f, std::sqrt(centerDistSq) - radius);
    return effDist * effDist;
}

bool shouldForceDistantFoliageOpaque(
    const FiredodoDxrStaticPartV1& part,
    float camX,
    float camY,
    float camZ) noexcept
{
    // Never force alpha-blended translucent glass/curtains opaque at distance — clear windows
    // (materialFlags bit 19 = kMatFlagDxrAlphaBlend) must stay non-opaque so sunlight still
    // passes through distant windows while dense alpha-cutout foliage can skip AnyHit past 72m.
    if ((part.instanceMeta.materialFlags & (1u << 19)) != 0u)
    {
        return false;
    }
    // Phase 2 (F14): Measure camera-to-surface-edge distance instead of center distance so
    // large megaprims and nearby canopy edges stay alpha-tested inside 72m.
    return extractStaticPartEdgeDistSq(part, camX, camY, camZ) > (72.0f * 72.0f);
}

float extractSkinnedPartAabbExtent(const FiredodoDxrStaticPartV1& part) noexcept
{
    if (part.skinnedAabbExtent > 0.0f && std::isfinite(part.skinnedAabbExtent))
    {
        return part.skinnedAabbExtent;
    }
    const std::uint32_t packed = part.instanceMeta.samplerHeapIdx;
    if ((packed & 0x20000000u) != 0u)
    {
        return static_cast<float>((packed >> 8u) & 0xFFFFFu) * 0.001f;
    }
    return 0.0f;
}

std::vector<DynamicSkinnedSliceBlasEntry> sDynamicSkinnedSliceBlasCache;
UINT64 sDynamicSkinnedSliceBlasBytes = 0u;

void releaseDynamicSkinnedBLASResourcesAssumedDrained() noexcept
{
    for (auto& entry : sDynamicSkinnedSliceBlasCache)
    {
        if (entry.alloc.dedicatedRes)
        {
            entry.alloc.dedicatedRes->Release();
            entry.alloc.dedicatedRes = nullptr;
        }
        entry.alloc = {};
        entry.ommAlloc = {};
        entry.ommScratchCap = 0u;
        entry.ommMaterialKey = 0u;
        entry.ommTriCount = 0u;
        entry.hasOmm = false;
        entry.ommBuilt = false;
    }
    sDynamicSkinnedSliceBlasCache.clear();
    sSkinnedBlasSlabPool.releaseAllAssumedDrained();
    sDynamicSkinnedSliceBlasBytes = 0u;
    if (sDynamicSkinnedBLASBuffer)
    {
        sDynamicSkinnedBLASBuffer->Release();
        sDynamicSkinnedBLASBuffer = nullptr;
    }
    if (sDynamicSkinnedScratchBuffer)
    {
        sDynamicSkinnedScratchBuffer->Release();
        sDynamicSkinnedScratchBuffer = nullptr;
    }
    sDynamicSkinnedBLASCapacity = 0u;
    sDynamicSkinnedScratchCapacity = 0u;
    sDynamicSkinnedLastVb = nullptr;
    sDynamicSkinnedLastIb = nullptr;
    sDynamicSkinnedLastTriVertCount = 0u;
    sDynamicSkinnedLastIdxCount = 0u;
    sDynamicSkinnedBLASBuilt = false;
    sLastBuiltTLASSlot0BLASAddress = 0u;
    sLastBuiltTLASSlot3BLASAddress = 0u;
    sLastBuiltTLASSkinnedTriVerts = 0u;
}

bool DxrBlasCompactionRing::hasAnyResources() const noexcept
{
    for (const auto& s : slots)
    {
        if (s.uavScratch || s.readback)
        {
            return true;
        }
    }
    return false;
}

bool DxrBlasCompactionRing::ensureSlotResources(ID3D12Device5* dev5, UINT slotIdx) noexcept
{
    if (!dev5 || slotIdx >= kSlotCount)
    {
        return false;
    }
    Slot& s = slots[slotIdx];
    if (s.uavScratch && s.readback)
    {
        return true;
    }
    const UINT64 bufBytes =
        static_cast<UINT64>(kMaxQueriesPerSlot) *
        sizeof(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC);
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = (bufBytes + 255ULL) & ~255ULL;
    desc.Height = 1u;
    desc.DepthOrArraySize = 1u;
    desc.MipLevels = 1u;
    desc.SampleDesc.Count = 1u;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (!s.uavScratch)
    {
        D3D12_HEAP_PROPERTIES defHeap = {};
        defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if (FAILED(dev5->CreateCommittedResource(
                &defHeap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_COMMON, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&s.uavScratch))) ||
            !s.uavScratch)
        {
            return false;
        }
        (void)s.uavScratch->SetName(L"Firedodo_DxrBlasCompactSizeUav");
    }
    if (!s.readback)
    {
        D3D12_HEAP_PROPERTIES rbHeap = {};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        desc.Flags = D3D12_RESOURCE_FLAG_NONE;
        if (FAILED(dev5->CreateCommittedResource(
                &rbHeap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&s.readback))) ||
            !s.readback)
        {
            return false;
        }
        (void)s.readback->SetName(L"Firedodo_DxrBlasCompactSizeReadback");
    }
    return true;
}

bool DxrBlasCompactionRing::retireAllFenceSafe(
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount) noexcept
{
    dxrBlasSlabPrealloc().clearSparesAndCancelRequests();
    bool allRetired = true;
    for (auto& s : slots)
    {
        s.items.clear();
        s.bridgeFence = 0u;
        s.asyncDxrFence = 0u;
        s.pendingHarvest = false;
        if (s.uavScratch && !retireD3D12ResourceFenceDeferredOrDrain(
                s.uavScratch, 0u, devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, "dxr-blas-compact-uav-retire"))
        {
            allRetired = false;
        }
        if (s.readback && !retireD3D12ResourceFenceDeferredOrDrain(
                s.readback, 0u, devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, "dxr-blas-compact-rb-retire"))
        {
            allRetired = false;
        }
    }
    return allRetired;
}

void DxrBlasCompactionRing::releaseAllAssumedDrained() noexcept
{
    for (auto& s : slots)
    {
        s.items.clear();
        s.bridgeFence = 0u;
        s.asyncDxrFence = 0u;
        s.pendingHarvest = false;
        if (s.uavScratch)
        {
            s.uavScratch->Release();
            s.uavScratch = nullptr;
        }
        if (s.readback)
        {
            s.readback->Release();
            s.readback = nullptr;
        }
    }
}

DxrBlasCompactionRing sDxrCompactionRing;
std::uint32_t sDxrLastCompactedCount = 0u;
std::uint64_t sDxrTotalCompactionsCompleted = 0u;
std::uint64_t sDxrTotalCompactionBytesSaved = 0u;
std::uint64_t sDxrCompactionSubmitCounter = 0u;

std::vector<MultiPartStaticBlasEntry> sMultiPartStaticBlasCache;
ID3D12Resource* sDxrMultiPartMetaUpload[3] = { nullptr, nullptr, nullptr };
uint8_t* sDxrMultiPartMetaMapped[3] = { nullptr, nullptr, nullptr };
UINT64 sDxrMultiPartMetaCap[3] = { 0u, 0u, 0u };
ID3D12Resource* sDxrMultiPartExtrasUpload[3] = { nullptr, nullptr, nullptr };
uint8_t* sDxrMultiPartExtrasMapped[3] = { nullptr, nullptr, nullptr };
UINT64 sDxrMultiPartExtrasCap[3] = { 0u, 0u, 0u };
UINT64 sMultiPartBlasCacheBytes = 0u;
UINT64 sDxrTlasScratchCapBytes = 0u;
std::atomic<std::uint64_t> sDxrBridgeTlasAndRtVramBytes{0u};
std::vector<D3D12_GPU_VIRTUAL_ADDRESS> sLastBuiltMultiPartBlasAddrs;
ID3D12Resource* sLastBuiltTLASBuffer = nullptr;
UINT sLastBuiltTLASInstanceCount = 0u;
std::uint32_t sConsecutiveTlasUpdates = 0u;
LLVector3 sLastTlasBuildCamPos{};
bool sHasLastTlasBuildCamPos = false;

std::uint32_t dxrMaxConsecutiveTlasUpdates() noexcept
{
    static const std::uint32_t sMaxUpdates = []() noexcept -> std::uint32_t {
        constexpr std::uint32_t kDefaultCadence = 256u;
        std::uint32_t cadence = kDefaultCadence;
        if (const char* envVal = std::getenv("FIREDODO_D3D12_DXR_TLAS_REBUILD_CADENCE"))
        {
            char* endPtr = nullptr;
            const unsigned long parsed = std::strtoul(envVal, &endPtr, 10);
            if (endPtr != envVal && parsed >= 1ul)
            {
                cadence = static_cast<std::uint32_t>(std::clamp<unsigned long>(parsed, 1ul, 1024ul));
            }
        }
        return (cadence > 1u) ? (cadence - 1u) : 0u;
    }();
    return sMaxUpdates;
}

bool dxrInstanceCacheEnabled() noexcept
{
    static const bool sEnabled = []() noexcept -> bool {
        const char* env = std::getenv("FIREDODO_D3D12_DXR_INSTANCE_CACHE");
        if (env && env[0] != '\0')
        {
            if (_stricmp(env, "0") == 0 ||
                _stricmp(env, "false") == 0 ||
                _stricmp(env, "off") == 0 ||
                _stricmp(env, "disabled") == 0)
            {
                return false;
            }
        }
        return true;
    }();
    return sEnabled;
}

bool dxrAsyncComputeQueueEnabled() noexcept
{
    if (tActiveBridgeRenderPacket != nullptr)
    {
        return tActiveBridgeRenderPacket->settings.renderD3D12AsyncCompute;
    }
    static const int sEnvOverride = []() noexcept -> int {
        const char* env = std::getenv("FIREDODO_D3D12_ASYNC_COMPUTE");
        if (!env || env[0] == '\0')
        {
            return -1;
        }
        if (_stricmp(env, "0") == 0 ||
            _stricmp(env, "false") == 0 ||
            _stricmp(env, "off") == 0 ||
            _stricmp(env, "disabled") == 0)
        {
            return 0;
        }
        if (_stricmp(env, "1") == 0 ||
            _stricmp(env, "true") == 0 ||
            _stricmp(env, "on") == 0 ||
            _stricmp(env, "enabled") == 0)
        {
            return 1;
        }
        return -1;
    }();
    if (sEnvOverride >= 0)
    {
        return sEnvOverride != 0;
    }
    return gSavedSettings.controlExists("RenderD3D12AsyncCompute")
        ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12AsyncCompute"))
        : true;
}

std::uint64_t sMultiPartBlasCacheMutationEpoch = 1u;
static std::uint64_t sMultiPartBlasCacheIndexEpoch = 1u;
std::uint64_t sNextDxrInstDescRev = 1u;
std::uint64_t sLastBuiltStaticSnapEpoch = 0u;
std::uint64_t sLastBuiltStaticBlasMutationEpoch = 0u;
std::size_t sLastBuiltStaticSnapPartCount = 0u;
std::vector<D3D12_GPU_VIRTUAL_ADDRESS> sLastBuiltSkinnedBlasAddrs;

DxrInstDescSliceCache sDxrInstSliceCache[3];
DxrMetaExtrasSliceCache sDxrMetaExtrasSliceCache[3];

void invalidateDxrPerSliceUploadCaches() noexcept
{
    for (UINT s = 0u; s < 3u; ++s)
    {
        sDxrInstSliceCache[s] = {};
        sDxrMetaExtrasSliceCache[s] = {};
    }
    sLastBuiltStaticSnapEpoch = 0u;
    sLastBuiltStaticBlasMutationEpoch = 0u;
    sLastBuiltStaticSnapPartCount = 0u;
    sLastBuiltSkinnedBlasAddrs.clear();
}


CachedMultiPartStaticSnapshotState sCachedMultiPartStaticSnap;

void retireMultiPartStaticBlasCacheFenceSafe(
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount) noexcept
{
    (void)completedBridgeFence;
    try
    {
        std::vector<MultiPartStaticBlasEntry> kept;
        for (auto& entry : sMultiPartStaticBlasCache)
        {
            if (entry.alloc.dedicatedRes != nullptr)
            {
                if (!retireD3D12ResourceFenceDeferredOrDrain(
                        entry.alloc.dedicatedRes, entry.alloc.byteSize,
                        devicePtr, queuePtr,
                        mainFencePtr, mainFenceEvent, mainFenceValue,
                        presentFencePtr, presentFenceEvent, presentFenceValue,
                        presentCount, "dxr-multipart-blas-ded-retire"))
                {
                    kept.push_back(entry);
                    continue;
                }
                if (sStaticBlasSlabPool.totalDedicatedBytes >= entry.alloc.byteSize)
                {
                    sStaticBlasSlabPool.totalDedicatedBytes -= entry.alloc.byteSize;
                }
                else
                {
                    sStaticBlasSlabPool.totalDedicatedBytes = 0u;
                }
            }
            if (entry.ommAlloc.dedicatedRes != nullptr)
            {
                if (retireD3D12ResourceFenceDeferredOrDrain(
                        entry.ommAlloc.dedicatedRes, entry.ommAlloc.byteSize,
                        devicePtr, queuePtr,
                        mainFencePtr, mainFenceEvent, mainFenceValue,
                        presentFencePtr, presentFenceEvent, presentFenceValue,
                        presentCount, "dxr-multipart-omm-ded-retire"))
                {
                    if (sStaticOmmSlabPool.totalDedicatedBytes >= entry.ommAlloc.byteSize)
                    {
                        sStaticOmmSlabPool.totalDedicatedBytes -= entry.ommAlloc.byteSize;
                    }
                    else
                    {
                        sStaticOmmSlabPool.totalDedicatedBytes = 0u;
                    }
                }
            }
            entry.alloc = {};
            entry.ommAlloc = {};
            entry.hasOmm = false;
            entry.ommBuilt = false;
        }
        sMultiPartStaticBlasCache.swap(kept);
        ++sMultiPartBlasCacheMutationEpoch;
        ++sMultiPartBlasCacheIndexEpoch;
    }
    catch (...)
    {
    }
    (void)sStaticBlasSlabPool.retireAllSlabsFenceSafe(
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount, "dxr-multipart-blas-slab-retire");
    (void)sStaticOmmSlabPool.retireAllSlabsFenceSafe(
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount, "dxr-multipart-omm-slab-retire");
    (void)sDxrCompactionRing.retireAllFenceSafe(
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount);
    sDxrLastCompactedCount = 0u;
    sMultiPartBlasCacheBytes = sStaticBlasSlabPool.totalUsedBytes() + sStaticOmmSlabPool.totalUsedBytes();
    sLastBuiltMultiPartBlasAddrs.clear();
    sLastBuiltTLASBuffer = nullptr;
    sLastBuiltTLASInstanceCount = 0u;
    sConsecutiveTlasUpdates = 0u;
    sHasLastTlasBuildCamPos = false;
    sCachedMultiPartStaticSnap.invalidate();
    invalidateDxrPerSliceUploadCaches();
}

bool hasAnyDxrAccelerationCaches() noexcept
{
    return !sMultiPartStaticBlasCache.empty() ||
           !sDynamicSkinnedSliceBlasCache.empty() ||
           sStaticBlasSlabPool.hasAnyResources() ||
           sStaticOmmSlabPool.hasAnyResources() ||
           sSkinnedBlasSlabPool.hasAnyResources() ||
           sDxrCompactionRing.hasAnyResources() ||
           sStaticArenaBLASBuffer != nullptr ||
           sStaticArenaScratchBuffer != nullptr ||
           sDynamicSkinnedBLASBuffer != nullptr ||
           sDynamicSkinnedScratchBuffer != nullptr ||
           !sLastBuiltMultiPartBlasAddrs.empty() ||
           sLastBuiltTLASSlot0BLASAddress != 0u ||
           sLastBuiltTLASSlot3BLASAddress != 0u ||
           hasAnyBloatedDxrAuxAllocator();
}

UINT64 estimateLiveDxrAccelerationCacheBytes() noexcept
{
    return sStaticBlasSlabPool.totalCapacityBytes() +
           sStaticOmmSlabPool.totalCapacityBytes() +
           sSkinnedBlasSlabPool.totalCapacityBytes() +
           sStaticArenaBLASCapacity +
           sStaticArenaScratchCapacity +
           sDynamicSkinnedBLASCapacity +
           sDynamicSkinnedScratchCapacity;
}

UINT64 dxrQueryAdditionalBlasBytes() noexcept
{
    return sDynamicSkinnedBLASCapacity + sDynamicSkinnedSliceBlasBytes +
           sStaticArenaBLASCapacity + sMultiPartBlasCacheBytes;
}

void retireAllDxrAccelerationCachesFenceSafe(
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount) noexcept
{
    auto* const bridgeFence = reinterpret_cast<ID3D12Fence*>(mainFencePtr);
    const std::uint64_t completedBridgeFence = bridgeFence ? bridgeFence->GetCompletedValue() : 0u;

    retireMultiPartStaticBlasCacheFenceSafe(
        completedBridgeFence,
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount);

    if (!sDynamicSkinnedSliceBlasCache.empty() || sSkinnedBlasSlabPool.hasAnyResources())
    {
        try
        {
            std::vector<DynamicSkinnedSliceBlasEntry> kept;
            for (auto& entry : sDynamicSkinnedSliceBlasCache)
            {
                if (entry.alloc.dedicatedRes != nullptr)
                {
                    if (!retireD3D12ResourceFenceDeferredOrDrain(
                            entry.alloc.dedicatedRes, entry.alloc.byteSize,
                            devicePtr, queuePtr,
                            mainFencePtr, mainFenceEvent, mainFenceValue,
                            presentFencePtr, presentFenceEvent, presentFenceValue,
                            presentCount, "dxr-skinned-slice-ded-retire"))
                    {
                        kept.push_back(entry);
                        continue;
                    }
                    if (sSkinnedBlasSlabPool.totalDedicatedBytes >= entry.alloc.byteSize)
                    {
                        sSkinnedBlasSlabPool.totalDedicatedBytes -= entry.alloc.byteSize;
                    }
                    else
                    {
                        sSkinnedBlasSlabPool.totalDedicatedBytes = 0u;
                    }
                }
                entry.alloc = {};
                entry.ommAlloc = {};
                entry.ommScratchCap = 0u;
                entry.ommMaterialKey = 0u;
                entry.ommTriCount = 0u;
                entry.hasOmm = false;
                entry.ommBuilt = false;
            }
            sDynamicSkinnedSliceBlasCache.swap(kept);
        }
        catch (...)
        {
        }
        (void)sSkinnedBlasSlabPool.retireAllSlabsFenceSafe(
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, "dxr-skinned-blas-slab-retire");
        sDynamicSkinnedSliceBlasBytes = sSkinnedBlasSlabPool.totalUsedBytes();
    }
    else
    {
        sDynamicSkinnedSliceBlasBytes = 0u;
    }

    sStaticArenaBlasHistory.invalidate();
    if (sStaticArenaBLASBuffer)
    {
        if (retireD3D12ResourceFenceDeferredOrDrain(
                sStaticArenaBLASBuffer, sStaticArenaBLASCapacity,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, "dxr-static-arena-blas-retire"))
        {
            sStaticArenaBLASCapacity = 0u;
        }
    }
    else
    {
        sStaticArenaBLASCapacity = 0u;
    }
    if (sStaticArenaScratchBuffer)
    {
        if (retireD3D12ResourceFenceDeferredOrDrain(
                sStaticArenaScratchBuffer, sStaticArenaScratchCapacity,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, "dxr-static-arena-scratch-retire"))
        {
            sStaticArenaScratchCapacity = 0u;
        }
    }
    else
    {
        sStaticArenaScratchCapacity = 0u;
    }
    sLastBuiltTLASSlot0BLASAddress = 0u;

    if (sDynamicSkinnedBLASBuffer)
    {
        if (retireD3D12ResourceFenceDeferredOrDrain(
                sDynamicSkinnedBLASBuffer, sDynamicSkinnedBLASCapacity,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, "dxr-skinned-blas-retire"))
        {
            sDynamicSkinnedBLASCapacity = 0u;
        }
    }
    else
    {
        sDynamicSkinnedBLASCapacity = 0u;
    }
    if (sDynamicSkinnedScratchBuffer)
    {
        if (retireD3D12ResourceFenceDeferredOrDrain(
                sDynamicSkinnedScratchBuffer, sDynamicSkinnedScratchCapacity,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, "dxr-skinned-scratch-retire"))
        {
            sDynamicSkinnedScratchCapacity = 0u;
        }
    }
    else
    {
        sDynamicSkinnedScratchCapacity = 0u;
    }
    sDynamicSkinnedLastVb = nullptr;
    sDynamicSkinnedLastIb = nullptr;
    sDynamicSkinnedLastTriVertCount = 0u;
    sDynamicSkinnedLastIdxCount = 0u;
    sDynamicSkinnedBLASBuilt = false;
    sLastBuiltTLASSlot3BLASAddress = 0u;
    sLastBuiltTLASSkinnedTriVerts = 0u;

    shrinkRetiredBloatedDxrAuxAllocators(devicePtr, mainFencePtr);
    pumpBridgeDeferredReleases(mainFencePtr, presentFencePtr);
    firedodoPumpDirectNativeD3D12DeferredRetirements();
}

template <class T>
static void releaseDxrObject(T*& object) noexcept
{
    if (object) object->Release();
    object = nullptr;
}

// Everything but the root signatures: those stay the same through all rounds of a build.
static void releaseDxrPipelines() noexcept
{
    for (ID3D12PipelineState** pso :
         {&sDxrBindlessCsPso, &sDxrSunShadowOnlyPso, &sDxrRestirTemporalPso, &sDxrRestirSpatialShadePso, &sDxrRestirDenoisePso,
          &sDxrRestirGiTemporalPso, &sDxrRestirGiSpatialPso,
          &sDxrRadCacheResolvePso, &sDxrWaterReflPso, &sDxrAirLightPso, &sDxrNrcTrainGradPso, &sDxrNrcTrainOptPso,
          &sDxrOmmBakePso})
    {
        releaseDxrObject(*pso);
    }
    releaseDxrObject(sDxrSerRtPso);
    releaseDxrObject(sDxrSerSbtUpload);
    sDxrSm69OmmPsoActive = false;
    sDxrSerRtPsoActive = false;
}

static void setDxrPipelinesSettled(bool settled) noexcept
{
    sDxrBindlessCompileAttempted = settled;
    firedodo_d3d12_cutover::firedodoSetRayTracingPipelinesMade(settled);
}

static firedodo_d3d12_cutover::FiredodoPipelineBuild& dxrPipelineBuild() noexcept
{
    static auto* const sBuild = new firedodo_d3d12_cutover::FiredodoPipelineBuild();
    return *sBuild;
}

void releaseDxrBindlessResourcesAssumedDrained(bool releasePipeline) noexcept
{
    for (auto& entry : sMultiPartStaticBlasCache)
    {
        if (entry.alloc.dedicatedRes)
        {
            entry.alloc.dedicatedRes->Release();
            entry.alloc.dedicatedRes = nullptr;
        }
        if (entry.ommAlloc.dedicatedRes)
        {
            entry.ommAlloc.dedicatedRes->Release();
            entry.ommAlloc.dedicatedRes = nullptr;
        }
        entry.alloc = {};
        entry.ommAlloc = {};
        entry.hasOmm = false;
        entry.ommBuilt = false;
    }
    sMultiPartStaticBlasCache.clear();
    ++sMultiPartBlasCacheMutationEpoch;
    ++sMultiPartBlasCacheIndexEpoch;
    sStaticBlasSlabPool.releaseAllAssumedDrained();
    sStaticOmmSlabPool.releaseAllAssumedDrained();
    sDxrCompactionRing.releaseAllAssumedDrained();
    for (UINT slice = 0u; slice < 3u; ++slice)
    {
        if (sDxrOmmBakeStagingRaw[slice])
        {
            sDxrOmmBakeStagingRaw[slice]->Release();
            sDxrOmmBakeStagingRaw[slice] = nullptr;
        }
        sDxrOmmBakeStagingRawCap[slice] = 0u;
        if (sDxrOmmBakeStagingDescs[slice])
        {
            sDxrOmmBakeStagingDescs[slice]->Release();
            sDxrOmmBakeStagingDescs[slice] = nullptr;
        }
        sDxrOmmBakeStagingDescsCap[slice] = 0u;
    }
    sDxrLastCompactedCount = 0u;
    sMultiPartBlasCacheBytes = 0u;
    sLastBuiltMultiPartBlasAddrs.clear();
    sLastBuiltTLASBuffer = nullptr;
    sLastBuiltTLASInstanceCount = 0u;
    sConsecutiveTlasUpdates = 0u;
    sHasLastTlasBuildCamPos = false;
    sLastBuiltTLASSlot0BLASAddress = 0u;
    sCachedMultiPartStaticSnap.invalidate();
    invalidateDxrPerSliceUploadCaches();
    for (UINT slice = 0u; slice < 3u; ++slice)
    {
        if (sDxrMultiPartMetaUpload[slice])
        {
            unmapDxrUploadPointer(sDxrMultiPartMetaUpload[slice], sDxrMultiPartMetaMapped[slice]);
            sDxrMultiPartMetaUpload[slice]->Release();
            sDxrMultiPartMetaUpload[slice] = nullptr;
        }
        sDxrMultiPartMetaMapped[slice] = nullptr;
        sDxrMultiPartMetaCap[slice] = 0u;
        if (sDxrMultiPartExtrasUpload[slice])
        {
            unmapDxrUploadPointer(sDxrMultiPartExtrasUpload[slice], sDxrMultiPartExtrasMapped[slice]);
            sDxrMultiPartExtrasUpload[slice]->Release();
            sDxrMultiPartExtrasUpload[slice] = nullptr;
        }
        sDxrMultiPartExtrasMapped[slice] = nullptr;
        sDxrMultiPartExtrasCap[slice] = 0u;
    }

    if (sStaticArenaBLASBuffer)
    {
        sStaticArenaBLASBuffer->Release();
        sStaticArenaBLASBuffer = nullptr;
    }
    if (sStaticArenaScratchBuffer)
    {
        sStaticArenaScratchBuffer->Release();
        sStaticArenaScratchBuffer = nullptr;
    }
    sStaticArenaBLASCapacity = 0u;
    sStaticArenaScratchCapacity = 0u;
    sStaticArenaBlasHistory = {};

    if (sDxrBindlessCbUpload)
    {
        unmapDxrUploadPointer(sDxrBindlessCbUpload, sDxrBindlessCbMapped);
        sDxrBindlessCbUpload->Release();
        sDxrBindlessCbUpload = nullptr;
    }
    sDxrBindlessCbMapped = nullptr;
    if (sDxrSkyExtUpload)
    {
        unmapDxrUploadPointer(sDxrSkyExtUpload, sDxrSkyExtMapped);
        sDxrSkyExtUpload->Release();
        sDxrSkyExtUpload = nullptr;
    }
    sDxrSkyExtMapped = nullptr;
    if (sDxrFallbackMetaUpload)
    {
        unmapDxrUploadPointer(sDxrFallbackMetaUpload, sDxrFallbackMetaMapped);
        sDxrFallbackMetaUpload->Release();
        sDxrFallbackMetaUpload = nullptr;
    }
    sDxrFallbackMetaMapped = nullptr;

    if (releasePipeline)
    {
        dxrPipelineBuild().stop();
        releaseDxrPipelines();
        for (ID3D12RootSignature** root : {&sDxrBindlessRootSig, &sDxrNrcTrainRootSig, &sDxrOmmBakeRootSig})
        {
            releaseDxrObject(*root);
        }
        sDxrSerActuallyReorders = false;
        setDxrPipelinesSettled(false);
    }
}

#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
static HRESULT createDxrSerStateObject(
    ID3D12Device5* dev5, ID3D12RootSignature* rootSignature, const std::vector<uint8_t>& library,
    ID3D12StateObject** outObject) noexcept
{
    D3D12_EXPORT_DESC exports[4] = {};
    exports[0].Name = L"RGDxrBindlessSerMain";
    exports[1].Name = L"AHDxrSerAlphaTest";
    exports[2].Name = L"CHDxrSerNoOp";
    exports[3].Name = L"MissDxrSerNoOp";

    D3D12_DXIL_LIBRARY_DESC libDesc = {};
    libDesc.DXILLibrary.pShaderBytecode = library.data();
    libDesc.DXILLibrary.BytecodeLength = library.size();
    libDesc.NumExports = 4u;
    libDesc.pExports = exports;

    D3D12_HIT_GROUP_DESC hitGroupDesc = {};
    hitGroupDesc.HitGroupExport = L"HG_DxrSer";
    hitGroupDesc.Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
    hitGroupDesc.AnyHitShaderImport = L"AHDxrSerAlphaTest";
    hitGroupDesc.ClosestHitShaderImport = L"CHDxrSerNoOp";

    D3D12_RAYTRACING_SHADER_CONFIG shaderCfg = {};
    shaderCfg.MaxPayloadSizeInBytes = 16u; // DxrSerPayload (12 bytes aligned to 16)
    shaderCfg.MaxAttributeSizeInBytes = 8u; // float2 barycentrics

    D3D12_GLOBAL_ROOT_SIGNATURE globalRs = {};
    globalRs.pGlobalRootSignature = rootSignature;

    D3D12_RAYTRACING_PIPELINE_CONFIG1 pipeCfg = {};
    pipeCfg.MaxTraceRecursionDepth = 1u;
    pipeCfg.Flags = D3D12_RAYTRACING_PIPELINE_FLAG_ALLOW_OPACITY_MICROMAPS;

    D3D12_STATE_SUBOBJECT subobjects[5] = {};
    subobjects[0].Type = D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY;
    subobjects[0].pDesc = &libDesc;
    subobjects[1].Type = D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP;
    subobjects[1].pDesc = &hitGroupDesc;
    subobjects[2].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG;
    subobjects[2].pDesc = &shaderCfg;
    subobjects[3].Type = D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE;
    subobjects[3].pDesc = &globalRs;
    subobjects[4].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG1;
    subobjects[4].pDesc = &pipeCfg;

    D3D12_STATE_OBJECT_DESC soDesc = {};
    soDesc.Type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
    soDesc.NumSubobjects = 5u;
    soDesc.pSubobjects = subobjects;

    return dev5->CreateStateObject(&soDesc, __uuidof(ID3D12StateObject), reinterpret_cast<void**>(outObject));
}

static HRESULT loadOrCreateDxrSerStateObject(
    ID3D12Device5* dev5, ID3D12RootSignature* rootSignature, const std::vector<uint8_t>& library,
    ID3D12StateObject** outObject) noexcept
{
    if (auto* collector = firedodo_d3d12_cutover::FiredodoPipelineCollector::active())
    {
        HRESULT hr = E_FAIL;
        const Microsoft::WRL::ComPtr<ID3D12RootSignature> root(rootSignature);
        if (collector->takeStateObject(library, [dev5, root, library]() {
                ID3D12StateObject* object = nullptr;
                (void)createDxrSerStateObject(dev5, root.Get(), library, &object);
                return object;
            }, outObject, hr))
        {
            return hr;
        }
    }
    return createDxrSerStateObject(dev5, rootSignature, library, outObject);
}
#endif

// Everything ray tracing needs, or as much of it as can be made in this round (see FiredodoPipelineBuild).
static void buildDxrPipelines(ID3D12Device5* dev5) noexcept
{
    const auto nativeDevice = firedodo_streamline::nativeInterface<ID3D12Device>(dev5);
    if (!firedodoSupportsD3D12Sm66Bindless(nativeDevice.get()))
    {
        return;
    }

    const auto d3dCaps = firedodo_d3d12_caps::queryD3D12CapsForDevice(nativeDevice.get());
    sDxrSerActuallyReorders = d3dCaps.serActuallyReorders;

    const char* hlslSrc = firedodoGetBindlessDxrRaytracingHlsl();
    if (!hlslSrc || hlslSrc[0] == '\0')
    {
        return;
    }

    // Wildfire R157 (Path Tracing Steg 3A): When Agility SDK 1.621+ & GPU driver expose DXR Tier 1.2 +
    // Shader Model 6.9, compile the DXR trace + ReSTIR DI shaders as SM 6.9 with RAYQUERY_FLAG_ALLOW_OPACITY_MICROMAPS
    // and compile the GPU OMM baker (CSDxrOmmBakeMain). Clean automatic fallback to SM 6.6 on older GPUs/drivers.
    bool useSm69OmmPath = false;
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
    const bool hardwareSupportsOmm = d3dCaps.opacityMicromapsSupported;
#else
    const bool hardwareSupportsOmm = false;
#endif
    static const D3D_SHADER_MACRO kDxrOmmDefines[2] = {
        { "FIREDODO_DXR_ENABLE_OMM", "1" },
        { nullptr, nullptr },
    };

    std::vector<uint8_t> csBytecode;
    std::string compileErr;
    if (hardwareSupportsOmm)
    {
        if (firedodoCompileD3D12Sm69BindlessBytecode(
                nativeDevice.get(),
                "dxr_bindless_inline_trace_cs69_omm_v49",
                hlslSrc,
                std::strlen(hlslSrc),
                "CSDxrBindlessTraceMain",
                "cs_6_9",
                kDxrOmmDefines,
                csBytecode,
                &compileErr) &&
            !csBytecode.empty())
        {
            useSm69OmmPath = true;
        }
        else
        {
            LL_WARNS("Firedodo") << "[DxrOmm] SM 6.9 OMM CSDxrBindlessTraceMain compile failed, falling back to SM 6.6: "
                                 << compileErr << LL_ENDL;
            csBytecode.clear();
            compileErr.clear();
        }
    }

    if (!useSm69OmmPath)
    {
        if (!firedodoCompileD3D12Sm66BindlessBytecode(
                nativeDevice.get(),
                "dxr_bindless_inline_trace_cs66_v60",
                hlslSrc,
                std::strlen(hlslSrc),
                "CSDxrBindlessTraceMain",
                "cs_6_6",
                nullptr,
                csBytecode,
                &compileErr) ||
            csBytecode.empty())
        {
            LL_WARNS("Firedodo") << "DXR SM 6.6 CSDxrBindlessTraceMain compile failed: " << compileErr << LL_ENDL;
            return;
        }
    }

    // Exact 8-parameter Compute Root Signature (22 DWORDs) matching CSDxrBindlessTraceMain:
    //   [0] 32BIT_CONSTANTS b0, space0 (8 uints)
    //   [1] CBV             b1, space0 (DxrBindlessFrameCB, 512B)
    //   [2..7] SRV          t0..t5, space1 (TLAS, InstanceMeta, StaticVb, StaticIb, SkinnedVb, RiggedIb)
    // Sky dome + dynamic flexi VB/IB are bound via ResourceDescriptorHeap (uDxrRadCacheParams.z >> 16)
    // to preserve the frozen 8-parameter root signature & 512B CB ABI.
    D3D12_ROOT_PARAMETER rootParams[8] = {};
    rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rootParams[0].Constants.ShaderRegister = 0u;
    rootParams[0].Constants.RegisterSpace = 0u;
    rootParams[0].Constants.Num32BitValues = 8u;
    rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParams[1].Descriptor.ShaderRegister = 1u;
    rootParams[1].Descriptor.RegisterSpace = 0u;
    rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    for (UINT srIdx = 0u; srIdx < 6u; ++srIdx)
    {
        D3D12_ROOT_PARAMETER& rp = rootParams[2u + srIdx];
        rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        rp.Descriptor.ShaderRegister = srIdx;
        rp.Descriptor.RegisterSpace = 1u;
        rp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    }

    D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
    rsDesc.NumParameters = 8u;
    rsDesc.pParameters = rootParams;
    rsDesc.NumStaticSamplers = 0u;
    rsDesc.pStaticSamplers = nullptr;
    rsDesc.Flags =
        D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
        D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;

    if (!sDxrBindlessRootSig && !firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
            dev5, rsDesc, L"Firedodo_DxrBindlessTraceRootSig", sDxrBindlessRootSig))
    {
        return;
    }
    ID3D12RootSignature* const rs = sDxrBindlessRootSig;

    D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc = {};
    psoDesc.pRootSignature = rs;
    psoDesc.CS.pShaderBytecode = csBytecode.data();
    psoDesc.CS.BytecodeLength = csBytecode.size();

    ID3D12PipelineState* pso = nullptr;
    HRESULT hrPso = firedodoLoadOrCreateComputePso(
        dev5,
        useSm69OmmPath
            ? L"dxr_sm69_bindless_inline_rayquery_omm_cs_v39"
            : L"dxr_sm66_bindless_inline_rayquery_cs_v49",
        psoDesc,
        &pso);
    if ((FAILED(hrPso) || !pso) && hrPso != E_PENDING && useSm69OmmPath)
    {
        LL_WARNS("Firedodo") << "[DxrOmm] SM 6.9 CreateComputePipelineState failed (0x"
                             << std::hex << hrPso << std::dec << "), falling back to SM 6.6." << LL_ENDL;
        useSm69OmmPath = false;
        csBytecode.clear();
        compileErr.clear();
        if (firedodoCompileD3D12Sm66BindlessBytecode(
                nativeDevice.get(),
                "dxr_bindless_inline_trace_cs66_v60",
                hlslSrc,
                std::strlen(hlslSrc),
                "CSDxrBindlessTraceMain",
                "cs_6_6",
                nullptr,
                csBytecode,
                &compileErr) &&
            !csBytecode.empty())
        {
            psoDesc.CS.pShaderBytecode = csBytecode.data();
            psoDesc.CS.BytecodeLength = csBytecode.size();
            hrPso = firedodoLoadOrCreateComputePso(
                dev5,
                L"dxr_sm66_bindless_inline_rayquery_cs_v49",
                psoDesc,
                &pso);
        }
    }
    if ((FAILED(hrPso) || !pso) && hrPso != E_PENDING)
    {
        releaseDxrObject(sDxrBindlessRootSig);
        LL_WARNS("Firedodo") << "DXR SM 6.6 CreateComputePipelineState failed: 0x"
                             << std::hex << hrPso << std::dec << LL_ENDL;
        return;
    }

    sDxrBindlessCsPso = pso;

    // Wildfire R154 + R157: Compile & create ReSTIR DI compute PSOs sharing sDxrBindlessRootSig.
    // RayQuery-tracing passes (Temporal + SpatialShade) MUST match SM 6.9 + OMM flag whenever OMM is active.
    auto buildRestirPso = [&](
        const char* cacheKey66,
        const char* cacheKey69,
        const char* entryPoint,
        const wchar_t* psoName66,
        const wchar_t* psoName69,
        bool usesRayQuery,
        ID3D12PipelineState*& outPso) noexcept
    {
        const bool compileSm69 = useSm69OmmPath && usesRayQuery;
        std::vector<uint8_t> bin;
        std::string err;
        bool okBin = false;
        if (compileSm69)
        {
            okBin = firedodoCompileD3D12Sm69BindlessBytecode(
                nativeDevice.get(), cacheKey69, hlslSrc, std::strlen(hlslSrc),
                entryPoint, "cs_6_9", kDxrOmmDefines, bin, &err) && !bin.empty();
        }
        else
        {
            okBin = firedodoCompileD3D12Sm66BindlessBytecode(
                nativeDevice.get(), cacheKey66, hlslSrc, std::strlen(hlslSrc),
                entryPoint, "cs_6_6", nullptr, bin, &err) && !bin.empty();
        }
        if (!okBin)
        {
            LL_WARNS("Firedodo") << "DXR ReSTIR DI " << entryPoint << " compile failed: " << err << LL_ENDL;
            return;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC rDesc = {};
        rDesc.pRootSignature = rs;
        rDesc.CS.pShaderBytecode = bin.data();
        rDesc.CS.BytecodeLength = bin.size();
        ID3D12PipelineState* rPso = nullptr;
        if (SUCCEEDED(firedodoLoadOrCreateComputePso(dev5, compileSm69 ? psoName69 : psoName66, rDesc, &rPso)) && rPso)
        {
            outPso = rPso;
        }
    };
    buildRestirPso("dxr_restir_di_temporal_cs66_v14", "dxr_restir_di_temporal_cs69_omm_v12", "CSRestirDiTemporalMain", L"dxr_sm66_restir_di_temporal_cs_v14", L"dxr_sm69_restir_di_temporal_omm_cs_v12", true, sDxrRestirTemporalPso);
    buildRestirPso("dxr_restir_di_spatial_shade_cs66_v19", "dxr_restir_di_spatial_shade_cs69_omm_v16", "CSRestirDiSpatialShadeMain", L"dxr_sm66_restir_di_spatial_shade_cs_v19", L"dxr_sm69_restir_di_spatial_shade_omm_cs_v16", true, sDxrRestirSpatialShadePso);
    buildRestirPso("dxr_restir_di_denoise_cs66_v4", nullptr, "CSRestirDiDenoiseMain", L"dxr_sm66_restir_di_denoise_cs_v4", nullptr, false, sDxrRestirDenoisePso);
    buildRestirPso("dxr_restir_gi_temporal_cs66_v5", nullptr, "CSRestirGiTemporalMain", L"dxr_sm66_restir_gi_temporal_cs_v5", nullptr, false, sDxrRestirGiTemporalPso);
    buildRestirPso("dxr_restir_gi_spatial_cs66_v12", "dxr_restir_gi_spatial_cs69_omm_v12", "CSRestirGiSpatialMain", L"dxr_sm66_restir_gi_spatial_cs_v12", L"dxr_sm69_restir_gi_spatial_omm_cs_v12", true, sDxrRestirGiSpatialPso);
    buildRestirPso("dxr_rad_cache_resolve_cs66_v3", nullptr, "CSDxrRadCacheResolveMain", L"dxr_sm66_rad_cache_resolve_cs_v3", nullptr, false, sDxrRadCacheResolvePso);
    buildRestirPso("dxr_water_refl_cs66_v10", "dxr_water_refl_cs69_omm_v10", "CSDxrWaterReflMain", L"dxr_sm66_water_refl_cs_v10", L"dxr_sm69_water_refl_omm_cs_v10", true, sDxrWaterReflPso);
    buildRestirPso("dxr_air_light_cs66_v8", "dxr_air_light_cs69_omm_v8", "CSDxrAirLightMain", L"dxr_sm66_air_light_cs_v8", L"dxr_sm69_air_light_omm_cs_v8", true, sDxrAirLightPso);
#ifndef FIREDODO_DXR_ENABLE_SER
    buildRestirPso("dxr_sun_shadow_only_cs66_v2", "dxr_sun_shadow_only_cs69_omm_v2", "CSDxrSunShadowOnlyMain", L"dxr_sm66_sun_shadow_only_cs_v2", L"dxr_sm69_sun_shadow_only_omm_cs_v2", true, sDxrSunShadowOnlyPso);
#endif

    // Wildfire Phase 2 (Neural Radiance Cache): Standalone 5-parameter Root Signature (12 root constants + 4 Root UAVs)
    // and SM 6.6 online training PSOs (CSDxrNrcTrainGradMain + CSDxrNrcTrainOptMain), ready for SM 6.10 dx::linalg upgrade.
    {
        const char* nrcHlsl = firedodoGetDxrNrcTrainHlsl();
        std::vector<uint8_t> nrcGradBin;
        std::vector<uint8_t> nrcOptBin;
        std::string nrcErr;
        if (nrcHlsl && nrcHlsl[0] != '\0' &&
            firedodoCompileD3D12Sm66BindlessBytecode(
                nativeDevice.get(), "dxr_nrc_train_grad_cs66_v1", nrcHlsl, std::strlen(nrcHlsl),
                "CSDxrNrcTrainGradMain", "cs_6_6", nullptr, nrcGradBin, &nrcErr) &&
            !nrcGradBin.empty() &&
            firedodoCompileD3D12Sm66BindlessBytecode(
                nativeDevice.get(), "dxr_nrc_train_opt_cs66_v1", nrcHlsl, std::strlen(nrcHlsl),
                "CSDxrNrcTrainOptMain", "cs_6_6", nullptr, nrcOptBin, &nrcErr) &&
            !nrcOptBin.empty())
        {
            D3D12_ROOT_PARAMETER nrcParams[5] = {};
            nrcParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            nrcParams[0].Constants.ShaderRegister = 0u;
            nrcParams[0].Constants.RegisterSpace = 0u;
            nrcParams[0].Constants.Num32BitValues = 12u;
            nrcParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            for (UINT ui = 0u; ui < 4u; ++ui)
            {
                nrcParams[1u + ui].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
                nrcParams[1u + ui].Descriptor = { ui, 0u };
                nrcParams[1u + ui].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            }
            D3D12_ROOT_SIGNATURE_DESC nrcRsDesc = {};
            nrcRsDesc.NumParameters = 5u;
            nrcRsDesc.pParameters = nrcParams;
            nrcRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
            if (sDxrNrcTrainRootSig || firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev5, nrcRsDesc, L"Firedodo_DxrNrcTrainRootSig", sDxrNrcTrainRootSig))
            {
                ID3D12RootSignature* const nrcRs = sDxrNrcTrainRootSig;
                D3D12_COMPUTE_PIPELINE_STATE_DESC gDesc = {};
                gDesc.pRootSignature = nrcRs;
                gDesc.CS.pShaderBytecode = nrcGradBin.data();
                gDesc.CS.BytecodeLength = nrcGradBin.size();
                D3D12_COMPUTE_PIPELINE_STATE_DESC oDesc = {};
                oDesc.pRootSignature = nrcRs;
                oDesc.CS.pShaderBytecode = nrcOptBin.data();
                oDesc.CS.BytecodeLength = nrcOptBin.size();
                ID3D12PipelineState* gradPso = nullptr;
                ID3D12PipelineState* optPso = nullptr;
                const HRESULT gradHr = firedodoLoadOrCreateComputePso(dev5, L"dxr_sm66_nrc_train_grad_cs_v1", gDesc, &gradPso);
                const HRESULT optHr = firedodoLoadOrCreateComputePso(dev5, L"dxr_sm66_nrc_train_opt_cs_v1", oDesc, &optPso);
                if (SUCCEEDED(gradHr) && gradPso && SUCCEEDED(optHr) && optPso)
                {
                    sDxrNrcTrainGradPso = gradPso;
                    sDxrNrcTrainOptPso = optPso;
                }
                else
                {
                    releaseDxrObject(gradPso);
                    releaseDxrObject(optPso);
                    if (gradHr != E_PENDING && optHr != E_PENDING) releaseDxrObject(sDxrNrcTrainRootSig);
                }
            }
        }
        else
        {
            LL_WARNS("Firedodo") << "[DxrNrc] SM 6.6 training shader compile failed (voxel fallback active): " << nrcErr << LL_ENDL;
        }
    }

    // Wildfire R157: Build GPU OMM baker compute pipeline (CSDxrOmmBakeMain) only when SM 6.9 OMM path is active.
    sDxrSm69OmmPsoActive = false;
    if (useSm69OmmPath)
    {
        const char* ommBakeHlsl = firedodoGetDxrOmmBakeHlsl();
        std::vector<uint8_t> ommBin;
        std::string ommErr;
        if (ommBakeHlsl && ommBakeHlsl[0] != '\0' &&
            firedodoCompileD3D12Sm66BindlessBytecode(
                nativeDevice.get(),
                "dxr_omm_bake_cs66_v3",
                ommBakeHlsl,
                std::strlen(ommBakeHlsl),
                "CSDxrOmmBakeMain",
                "cs_6_6",
                nullptr,
                ommBin,
                &ommErr) &&
            !ommBin.empty())
        {
            D3D12_ROOT_PARAMETER ommParams[5] = {};
            ommParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            ommParams[0].Constants.ShaderRegister = 0u;
            ommParams[0].Constants.RegisterSpace = 0u;
            ommParams[0].Constants.Num32BitValues = 12u;
            ommParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            ommParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            ommParams[1].Descriptor = { 0u, 0u };
            ommParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            ommParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            ommParams[2].Descriptor = { 1u, 0u };
            ommParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            ommParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            ommParams[3].Descriptor = { 0u, 0u };
            ommParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            ommParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            ommParams[4].Descriptor = { 1u, 0u };
            ommParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC ommRsDesc = {};
            ommRsDesc.NumParameters = 5u;
            ommRsDesc.pParameters = ommParams;
            ommRsDesc.Flags =
                D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
                D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;

            if (sDxrOmmBakeRootSig || firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev5, ommRsDesc, L"Firedodo_DxrOmmBakeRootSig", sDxrOmmBakeRootSig))
            {
                D3D12_COMPUTE_PIPELINE_STATE_DESC ommPsoDesc = {};
                ommPsoDesc.pRootSignature = sDxrOmmBakeRootSig;
                ommPsoDesc.CS = { ommBin.data(), ommBin.size() };
                ID3D12PipelineState* ommPso = nullptr;
                const HRESULT ommHr = firedodoLoadOrCreateComputePso(dev5, L"dxr_sm66_omm_bake_cs_v3", ommPsoDesc, &ommPso);
                if (SUCCEEDED(ommHr) && ommPso)
                {
                    sDxrOmmBakePso = ommPso;
                    sDxrSm69OmmPsoActive = true;
                }
                else if (ommHr != E_PENDING)
                {
                    releaseDxrObject(sDxrOmmBakeRootSig);
                }
            }
        }
        else
        {
            LL_WARNS("Firedodo") << "[DxrOmm] CSDxrOmmBakeMain compile failed: " << ommErr << LL_ENDL;
        }
    }

    // Wildfire Phase 3B (DXR 1.2 Hardware SER): When GPU driver reports serActuallyReorders && SM 6.9 OMM,
    // compile our shared bindless raytracer as lib_6_9 (dx::HitObject::TraceRay + dx::MaybeReorderThread)
    // into a minimal ID3D12StateObject + 256B SBT sharing sDxrBindlessRootSig. Falls back seamlessly to
    // sDxrBindlessCsPso inline RayQuery if creation fails or on GPUs without hardware SER.
    sDxrSerRtPsoActive = false;
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
    if (useSm69OmmPath && sDxrSerActuallyReorders)
    {
        static const D3D_SHADER_MACRO kDxrSerDefines[3] = {
            { "FIREDODO_DXR_ENABLE_OMM", "1" },
            { "FIREDODO_DXR_ENABLE_SER", "1" },
            { nullptr, nullptr },
        };
        std::vector<uint8_t> serLibBin;
        std::string serErr;
        if (firedodoCompileD3D12Sm69BindlessBytecode(
                nativeDevice.get(),
                "dxr_bindless_ser_lib69_v39",
                hlslSrc,
                std::strlen(hlslSrc),
                "",
                "lib_6_9",
                kDxrSerDefines,
                serLibBin,
                &serErr) &&
            !serLibBin.empty())
        {
            ID3D12StateObject* rtSo = nullptr;
            const HRESULT hrSo = loadOrCreateDxrSerStateObject(dev5, rs, serLibBin, &rtSo);
            if (SUCCEEDED(hrSo) && rtSo)
            {
                ID3D12StateObjectProperties* props = nullptr;
                if (SUCCEEDED(rtSo->QueryInterface(__uuidof(ID3D12StateObjectProperties), reinterpret_cast<void**>(&props))) && props)
                {
                    const void* rgId = props->GetShaderIdentifier(L"RGDxrBindlessSerMain");
                    const void* missId = props->GetShaderIdentifier(L"MissDxrSerNoOp");
                    const void* hgId = props->GetShaderIdentifier(L"HG_DxrSer");
                    if (rgId && missId && hgId)
                    {
                        D3D12_HEAP_PROPERTIES upHeap = {};
                        upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                        D3D12_RESOURCE_DESC sbtDesc = {};
                        sbtDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                        sbtDesc.Width = 256ULL; // [0]=RG(64B), [64]=Miss(64B), [128]=HG(64B)
                        sbtDesc.Height = 1u;
                        sbtDesc.DepthOrArraySize = 1u;
                        sbtDesc.MipLevels = 1u;
                        sbtDesc.SampleDesc.Count = 1u;
                        sbtDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                        ID3D12Resource* sbtBuf = nullptr;
                        if (SUCCEEDED(dev5->CreateCommittedResource(
                                &upHeap, D3D12_HEAP_FLAG_NONE, &sbtDesc,
                                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&sbtBuf))) && sbtBuf)
                        {
                            uint8_t* sbtMap = nullptr;
                            D3D12_RANGE zeroRead = { 0u, 0u };
                            if (SUCCEEDED(sbtBuf->Map(0u, &zeroRead, reinterpret_cast<void**>(&sbtMap))) && sbtMap)
                            {
                                std::memset(sbtMap, 0, 256u);
                                std::memcpy(sbtMap + 0u,   rgId,   D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
                                std::memcpy(sbtMap + 64u,  missId, D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
                                std::memcpy(sbtMap + 128u, hgId,   D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
                                sbtBuf->Unmap(0u, nullptr);
                                (void)sbtBuf->SetName(L"Firedodo_DxrSerSbtUpload");
                                sDxrSerRtPso = rtSo;
                                sDxrSerSbtUpload = sbtBuf;
                                sDxrSerRtPsoActive = true;
                            }
                            else
                            {
                                sbtBuf->Release();
                            }
                        }
                    }
                    props->Release();
                }
                if (!sDxrSerRtPsoActive)
                {
                    rtSo->Release();
                }
            }
            else if (hrSo != E_PENDING)
            {
                LL_WARNS("Firedodo") << "[DxrSer] lib_6_9 CreateStateObject failed (0x"
                                     << std::hex << hrSo << std::dec << "), falling back to Inline RayQuery CS." << LL_ENDL;
            }
        }
        else
        {
            LL_WARNS("Firedodo") << "[DxrSer] lib_6_9 compile failed, falling back to Inline RayQuery CS: "
                                 << serErr << LL_ENDL;
        }
    }
#endif

    if (const auto* collector = firedodo_d3d12_cutover::FiredodoPipelineCollector::active();
        collector && collector->heldBack())
    {
        releaseDxrPipelines(); // a later round has all of them, and nobody is to use half a set
        return;
    }

    LL_INFOS("Firedodo") << "DXR " << (sDxrSm69OmmPsoActive ? "SM 6.9 (DXR 1.2 OMM)" : "SM 6.6")
                         << " Bindless Pipeline ready (Mode="
                         << (sDxrSerRtPsoActive ? "SER lib_6_9 DispatchRays" : "Inline-RayQuery CS")
                         << ", ReSTIR DI="
                         << ((sDxrRestirTemporalPso && sDxrRestirSpatialShadePso) ? 1 : 0)
                         << ", ReSTIR GI="
                         << ((sDxrRestirGiTemporalPso && sDxrRestirGiSpatialPso) ? 1 : 0)
                         << ", RadCache=" << (sDxrRadCacheResolvePso ? 1 : 0)
                         << ", NRC=" << ((sDxrNrcTrainGradPso && sDxrNrcTrainOptPso) ? 1 : 0)
                         << ", WaterRT=" << (sDxrWaterReflPso ? 1 : 0)
                         << ", AirLight=" << (sDxrAirLightPso ? 1 : 0)
                         << ", SunOnly=" << (sDxrSunShadowOnlyPso ? 1 : 0)
                         << ", OMM=" << (sDxrSm69OmmPsoActive ? 1 : 0)
                         << ", SER_HW=" << (sDxrSerActuallyReorders ? 1 : 0)
                         << ", SER_RTPSO=" << (sDxrSerRtPsoActive ? 1 : 0) << ")." << LL_ENDL;
}

bool dxrPipelinesSettled(ID3D12Device5* dev5) noexcept
{
    if (sDxrBindlessCompileAttempted) return true;
    if (!dev5) return false;
    if (!firedodo_d3d12_cutover::firedodoParallelPsoCompileEnabled())
    {
        buildDxrPipelines(dev5);
    }
    else
    {
        const bool mayWait = !firedodo_d3d12_cutover::firedodoPipelinesBuiltBehindThePicture();
        bool unused = false;
        if (!dxrPipelineBuild().step([dev5]() noexcept { buildDxrPipelines(dev5); return true; }, mayWait, unused))
        {
            return false;
        }
    }
    setDxrPipelinesSettled(true);
    return true;
}

bool ensureDxrBindlessComputePipeline(ID3D12Device5* dev5) noexcept
{
    if (!dev5)
    {
        return false;
    }
    if (!sDxrBindlessCbUpload || !sDxrSkyExtUpload || !sDxrFallbackMetaUpload)
    {
        D3D12_HEAP_PROPERTIES uploadHeap = {};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC cbBufDesc = {};
        cbBufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        // 6 slices: [0..2] = Phase 2 / Full, [3..5] = Pre-Lit SunShadowOnly (zero CPU->GPU overwrite race).
        cbBufDesc.Width = static_cast<UINT64>(sizeof(DxrBindlessFrameCBData)) * 6ULL;
        cbBufDesc.Height = 1u;
        cbBufDesc.DepthOrArraySize = 1u;
        cbBufDesc.MipLevels = 1u;
        cbBufDesc.SampleDesc.Count = 1u;
        cbBufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_RESOURCE_DESC metaBufDesc = cbBufDesc;
        metaBufDesc.Width = 256ULL * 6ULL;
        if (!sDxrBindlessCbUpload)
        {
            (void)dev5->CreateCommittedResource(
                &uploadHeap, D3D12_HEAP_FLAG_NONE, &cbBufDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&sDxrBindlessCbUpload));
            if (sDxrBindlessCbUpload)
            {
                (void)sDxrBindlessCbUpload->SetName(L"Firedodo_DxrBindlessCbUpload");
            }
            if (sDxrBindlessCbUpload && !mapDxrUploadPersistent(sDxrBindlessCbUpload, sDxrBindlessCbMapped))
            {
                sDxrBindlessCbUpload->Release();
                sDxrBindlessCbUpload = nullptr;
            }
        }
        if (!sDxrSkyExtUpload)
        {
            (void)dev5->CreateCommittedResource(
                &uploadHeap, D3D12_HEAP_FLAG_NONE, &metaBufDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&sDxrSkyExtUpload));
            if (sDxrSkyExtUpload)
            {
                (void)sDxrSkyExtUpload->SetName(L"Firedodo_DxrSkyExtUpload");
            }
            if (sDxrSkyExtUpload && !mapDxrUploadPersistent(sDxrSkyExtUpload, sDxrSkyExtMapped))
            {
                sDxrSkyExtUpload->Release();
                sDxrSkyExtUpload = nullptr;
            }
        }
        if (!sDxrFallbackMetaUpload)
        {
            (void)dev5->CreateCommittedResource(
                &uploadHeap, D3D12_HEAP_FLAG_NONE, &metaBufDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&sDxrFallbackMetaUpload));
            if (sDxrFallbackMetaUpload)
            {
                (void)sDxrFallbackMetaUpload->SetName(L"Firedodo_DxrFallbackMetaUpload");
            }
            if (sDxrFallbackMetaUpload && !mapDxrUploadPersistent(sDxrFallbackMetaUpload, sDxrFallbackMetaMapped))
            {
                sDxrFallbackMetaUpload->Release();
                sDxrFallbackMetaUpload = nullptr;
            }
        }
    }
    if (sDxrBindlessCbUpload && !sDxrBindlessCbMapped)
    {
        (void)mapDxrUploadPersistent(sDxrBindlessCbUpload, sDxrBindlessCbMapped);
    }
    if (sDxrSkyExtUpload && !sDxrSkyExtMapped)
    {
        (void)mapDxrUploadPersistent(sDxrSkyExtUpload, sDxrSkyExtMapped);
    }
    if (sDxrFallbackMetaUpload && !sDxrFallbackMetaMapped)
    {
        (void)mapDxrUploadPersistent(sDxrFallbackMetaUpload, sDxrFallbackMetaMapped);
    }

    return dxrPipelinesSettled(dev5) && sDxrBindlessCsPso && sDxrBindlessRootSig &&
        sDxrBindlessCbUpload != nullptr && sDxrBindlessCbMapped != nullptr &&
        sDxrSkyExtUpload != nullptr && sDxrSkyExtMapped != nullptr &&
        sDxrFallbackMetaUpload != nullptr && sDxrFallbackMetaMapped != nullptr;
}

bool isDxrPartEligibleForStaticOmm(const FiredodoDxrStaticPartV1& part) noexcept
{
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
    if (!sDxrSm69OmmPsoActive || !sDxrOmmBakePso || !sDxrOmmBakeRootSig)
    {
        return false;
    }
    const auto& m = part.instanceMeta;
    // Only non-animated static alpha-cutout geometry (not translucent glass, not llSetTextureAnim).
    if (m.uvScaleAndCutoff[2] <= 0.0f) return false;
    if ((m.materialFlags & (1u << 19)) != 0u) return false; // kMatFlagDxrAlphaBlend
    if ((m.materialFlags & (1u << 24)) != 0u) return false; // kMatFlagDxrProxyPerVertexMat
    if ((m.normalHeapIdx & 0x80000000u) != 0u) return false; // animated UV matrix
    if (m.baseColorHeapIdx < 6u || m.baseColorHeapIdx >= 32768u) return false;
    const std::uint32_t triCount = part.range.indexCount / 3u;
    if (triCount == 0u || triCount > 16384u) return false;
    return true;
#else
    (void)part;
    return false;
#endif
}

std::uint64_t computeDxrPartOmmMaterialKey(const FiredodoDxrStaticPartV1& part) noexcept
{
    auto mix64 = [](std::uint64_t h, std::uint64_t v) noexcept -> std::uint64_t {
        h ^= v + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u);
        return h;
    };
    auto fbits = [](float f) noexcept -> std::uint32_t {
        std::uint32_t b = 0u;
        std::memcpy(&b, &f, sizeof(b));
        return (b == 0x80000000u) ? 0u : b;
    };
    const auto& m = part.instanceMeta;
    std::uint64_t h = 0xCBF29CE484222325ULL;
    h = mix64(h, (static_cast<std::uint64_t>(m.baseColorHeapIdx) << 32u) | (m.samplerHeapIdx & 7u));
    h = mix64(h, static_cast<std::uint64_t>(m.materialFlags & (2048u | 65536u)));
    h = mix64(h, (static_cast<std::uint64_t>(fbits(m.uvScaleAndCutoff[0])) << 32u) | fbits(m.uvScaleAndCutoff[1]));
    h = mix64(h, (static_cast<std::uint64_t>(fbits(m.uvScaleAndCutoff[2])) << 32u) | fbits(m.baseColor[3]));
    // Phase 2 (OMM): Mix world texture slot generation so streamed mip upgrades / slot replacements
    // invalidate cached OMM bakes automatically.
    h = mix64(h, firedodoQueryWorldTexHeapSlotOmmVersion(m.baseColorHeapIdx));
    return (h != 0u) ? h : 1u;
}

UINT computeDxrStaticInstanceFlags(
    const FiredodoDxrStaticPartV1& part,
    const MultiPartStaticBlasEntry* entry,
    bool forceDistantFoliageOpaque,
    bool ommEnabledThisFrame) noexcept
{
    const bool hasAlphaCut = (part.instanceMeta.uvScaleAndCutoff[2] > 0.0f);
    // Only the rays towards lamps look at which way a surface faces.
    const UINT facing = part.oneSided
        ? D3D12_RAYTRACING_INSTANCE_FLAG_NONE
        : D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
    if (entry && entry->hasOmm && entry->ommAlloc.valid())
    {
        const bool matMatches =
            ommEnabledThisFrame &&
            sDxrSm69OmmPsoActive &&
            (part.instanceMeta.materialFlags & (1u << 19)) == 0u &&
            (part.instanceMeta.materialFlags & (1u << 24)) == 0u &&
            (part.instanceMeta.normalHeapIdx & 0x80000000u) == 0u &&
            (entry->ommMaterialKey == computeDxrPartOmmMaterialKey(part));
        if (matMatches)
        {
            // Wildfire R157: Native DXR 1.2 OMM mode — omit FORCE_OPAQUE/FORCE_NON_OPAQUE so hardware
            // resolves OPAQUE/TRANSPARENT micro-triangles directly in RT cores; past 72m use 2-state hardware OMM.
            return facing |
                (forceDistantFoliageOpaque
                    ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OMM_2_STATE
                    : D3D12_RAYTRACING_INSTANCE_FLAG_NONE);
        }
        return facing |
            D3D12_RAYTRACING_INSTANCE_FLAG_DISABLE_OMMS |
            ((hasAlphaCut && !forceDistantFoliageOpaque)
                ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE
                : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE);
    }
#else
    (void)entry;
    (void)ommEnabledThisFrame;
#endif
    return facing |
        ((hasAlphaCut && !forceDistantFoliageOpaque)
            ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE
            : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE);
}

UINT computeDxrSkinnedInstanceFlags(
    const FiredodoDxrStaticPartV1& part,
    const DynamicSkinnedSliceBlasEntry* entry,
    bool ommEnabledThisFrame) noexcept
{
    const bool hasAlphaCut = (part.instanceMeta.uvScaleAndCutoff[2] > 0.0f);
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
    if (entry && entry->hasOmm && entry->ommAlloc.valid())
    {
        const bool matMatches =
            ommEnabledThisFrame &&
            sDxrSm69OmmPsoActive &&
            (part.instanceMeta.materialFlags & (1u << 19)) == 0u &&
            (part.instanceMeta.materialFlags & (1u << 24)) == 0u &&
            (part.instanceMeta.normalHeapIdx & 0x80000000u) == 0u &&
            (entry->ommMaterialKey == computeDxrPartOmmMaterialKey(part));
        if (matMatches)
        {
            return D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
        }
        return D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE |
            D3D12_RAYTRACING_INSTANCE_FLAG_DISABLE_OMMS |
            (hasAlphaCut
                ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE
                : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE);
    }
#else
    (void)entry;
    (void)ommEnabledThisFrame;
#endif
    return D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE |
        (hasAlphaCut
            ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE
            : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE);
}

bool ensureDxrOmmBakeStagingSlice(
    ID3D12Device5* dev5,
    UINT sliceIdx,
    UINT64 needRawBytes,
    UINT64 needDescBytes,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount) noexcept
{
    if (!dev5 || sliceIdx >= 3u)
    {
        return false;
    }
    auto ensureBuf = [&](ID3D12Resource*& slotRes, UINT64& slotCap, UINT64 reqBytes, UINT64 minFloorBytes, const wchar_t* name, const char* reason) noexcept -> bool
    {
        const UINT64 reqAligned = std::max<UINT64>(4096ULL, (reqBytes + 255ULL) & ~255ULL);
        if (slotRes && slotCap >= reqAligned)
        {
            return true;
        }
        // Paket K: Pre-size OMM bake staging with a warm floor + 2x geometric growth (64 KiB aligned)
        // so streaming foliage batches allocate once per slot instead of stalling 24 ms on repeated grows.
        const UINT64 grown = std::max<UINT64>({reqAligned, minFloorBytes, slotCap * 2ULL});
        const UINT64 aligned = (grown + 65535ULL) & ~65535ULL;
        D3D12_HEAP_PROPERTIES hp = {};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd = {};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = aligned;
        rd.Height = 1u;
        rd.DepthOrArraySize = 1u;
        rd.MipLevels = 1u;
        rd.SampleDesc.Count = 1u;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ID3D12Resource* fresh = nullptr;
        if (FAILED(dev5->CreateCommittedResource(
                &hp, D3D12_HEAP_FLAG_NONE, &rd,
                D3D12_RESOURCE_STATE_COMMON, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&fresh))) || !fresh)
        {
            return false;
        }
        (void)fresh->SetName(name);
        if (slotRes)
        {
            (void)retireD3D12ResourceFenceDeferredOrDrain(
                slotRes, slotCap,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, reason);
        }
        slotRes = fresh;
        slotCap = aligned;
        return true;
    };
    constexpr UINT64 kOmmRawStagingWarmFloorBytes = 2ULL * 1024ULL * 1024ULL;
    constexpr UINT64 kOmmDescStagingWarmFloorBytes = 512ULL * 1024ULL;
    return ensureBuf(sDxrOmmBakeStagingRaw[sliceIdx], sDxrOmmBakeStagingRawCap[sliceIdx], needRawBytes,
                     kOmmRawStagingWarmFloorBytes, L"Firedodo_DxrOmmBakeStagingRaw", "dxr-omm-raw-grow") &&
           ensureBuf(sDxrOmmBakeStagingDescs[sliceIdx], sDxrOmmBakeStagingDescsCap[sliceIdx], needDescBytes,
                     kOmmDescStagingWarmFloorBytes, L"Firedodo_DxrOmmBakeStagingDescs", "dxr-omm-desc-grow");
}

D3D12_RAYTRACING_GEOMETRY_DESC describeDxrTrianglesWithStride(
    ID3D12Resource& vertices, ID3D12Resource& indices,
    UINT64 vertexStrideBytes,
    const firedodo_dxr_static::GeometryRange& range) noexcept
{
    // StartAddress advances by baseVertex * stride so indices stay slice-local (0..range.vertexCount-1),
    // keeping VertexCount tightly bounded to draw.dxrSliceVertexCount without BLAS bloat.
    const std::uint64_t safeBaseVertex =
        static_cast<std::uint64_t>(std::max<std::int32_t>(0, range.baseVertex));
    D3D12_RAYTRACING_GEOMETRY_DESC geomDesc = {};
    geomDesc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geomDesc.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION;
    geomDesc.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
    geomDesc.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    geomDesc.Triangles.IndexCount = range.indexCount;
    geomDesc.Triangles.VertexCount = range.vertexCount;
    geomDesc.Triangles.IndexBuffer = indices.GetGPUVirtualAddress() +
        static_cast<UINT64>(range.firstIndex) * sizeof(std::uint32_t);
    geomDesc.Triangles.VertexBuffer.StartAddress = vertices.GetGPUVirtualAddress() +
        safeBaseVertex * vertexStrideBytes;
    geomDesc.Triangles.VertexBuffer.StrideInBytes = vertexStrideBytes;
    return geomDesc;
}

D3D12_RAYTRACING_GEOMETRY_DESC describeStaticArenaTriangles(
    ID3D12Resource& vertices, ID3D12Resource& indices,
    const firedodo_dxr_static::GeometryRange& range) noexcept
{
    return describeDxrTrianglesWithStride(vertices, indices, kNativeStaticSceneVertexStrideBytes, range);
}

std::pair<std::uint32_t, std::uint32_t> prepareStaticArenaBLASResources(
    bool dxrEnabled,
    ID3D12Device5* dev5,
    ID3D12Resource* staticVbRes,
    ID3D12Resource* staticIbRes,
    const firedodo_dxr_static::GeometryRange& range,
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount) noexcept
{
    if (!dxrEnabled || !dev5 || !staticVbRes || !staticIbRes)
    {
        return { 0u, 0u };
    }

    const D3D12_RESOURCE_DESC vbDesc = staticVbRes->GetDesc();
    const D3D12_RESOURCE_DESC ibDesc = staticIbRes->GetDesc();
    if (vbDesc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER ||
        ibDesc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER ||
        !firedodo_dxr_static::boundedRange(range, vbDesc.Width / kNativeStaticSceneVertexStrideBytes,
                                          ibDesc.Width / sizeof(std::uint32_t)))
    {
        return { 0u, 0u };
    }

    const firedodo_dxr_static::GeometryKey candidate{
        staticVbRes, staticIbRes, range.vertexCount, range.indexCount, range.contentRevision,
        range.firstIndex, range.baseVertex};
    if (sStaticArenaBLASBuffer && sStaticArenaScratchBuffer && sStaticArenaBlasHistory.reusable(candidate))
    {
        return { range.vertexCount, range.indexCount };
    }
    if (!sStaticArenaBlasHistory.canOverwrite(completedBridgeFence))
    {
        // The raster/fallback frame can proceed while the old BLAS is in use.
        return { 0u, 0u };
    }

    const auto geomDesc = describeStaticArenaTriangles(*staticVbRes, *staticIbRes, range);

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = {};
    blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    blasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    blasInputs.NumDescs = 1u;
    blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    blasInputs.pGeometryDescs = &geomDesc;

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
    dev5->GetRaytracingAccelerationStructurePrebuildInfo(&blasInputs, &prebuildInfo);

    UINT64 neededResultBytes = (prebuildInfo.ResultDataMaxSizeInBytes + 255ULL) & ~255ULL;
    UINT64 neededScratchBytes = (prebuildInfo.ScratchDataSizeInBytes + 255ULL) & ~255ULL;
    if (neededResultBytes < 65536ULL) neededResultBytes = 65536ULL;
    if (neededScratchBytes < 65536ULL) neededScratchBytes = 65536ULL;

    const bool needBlas = (!sStaticArenaBLASBuffer || sStaticArenaBLASCapacity < neededResultBytes);
    const bool needScratch = (!sStaticArenaScratchBuffer || sStaticArenaScratchCapacity < neededScratchBytes);
    if (needBlas || needScratch)
    {
        const UINT64 allocResultBytes = std::max<UINT64>(
            262144ULL, ((neededResultBytes * 5ULL / 4ULL) + 65535ULL) & ~65535ULL);
        const UINT64 allocScratchBytes = std::max<UINT64>(
            262144ULL, ((neededScratchBytes * 5ULL / 4ULL) + 65535ULL) & ~65535ULL);

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC bufDesc = {};
        bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufDesc.Height = 1u;
        bufDesc.DepthOrArraySize = 1u;
        bufDesc.MipLevels = 1u;
        bufDesc.SampleDesc.Count = 1u;
        bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        // R101: Allocate replacement scratch/BLAS buffers BEFORE retiring existing ones so
        // an allocation failure under VRAM pressure never leaves static-arena pointers null.
        ID3D12Resource* newScratchRes = nullptr;
        if (needScratch)
        {
            bufDesc.Width = allocScratchBytes;
            const HRESULT hr = dev5->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_COMMON, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newScratchRes));
            if (FAILED(hr) || !newScratchRes)
            {
                return { 0u, 0u };
            }
        }

        ID3D12Resource* newBlasRes = nullptr;
        if (needBlas)
        {
            bufDesc.Width = allocResultBytes;
            const HRESULT hr = dev5->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newBlasRes));
            if (FAILED(hr) || !newBlasRes)
            {
                if (newScratchRes) newScratchRes->Release();
                return { 0u, 0u };
            }
        }

        if ((needBlas && sStaticArenaBLASBuffer) || (needScratch && sStaticArenaScratchBuffer))
        {
            sStaticArenaBlasHistory.invalidate();
            if (needBlas && sStaticArenaBLASBuffer)
            {
                if (!retireD3D12ResourceFenceDeferredOrDrain(
                        sStaticArenaBLASBuffer, sStaticArenaBLASCapacity,
                        devicePtr, queuePtr,
                        mainFencePtr, mainFenceEvent, mainFenceValue,
                        presentFencePtr, presentFenceEvent, presentFenceValue,
                        presentCount, "dxr-static-arena-blas-resize"))
                {
                    if (newScratchRes) newScratchRes->Release();
                    if (newBlasRes) newBlasRes->Release();
                    return { 0u, 0u };
                }
                sStaticArenaBLASCapacity = 0u;
            }
            if (needScratch && sStaticArenaScratchBuffer)
            {
                if (!retireD3D12ResourceFenceDeferredOrDrain(
                        sStaticArenaScratchBuffer, sStaticArenaScratchCapacity,
                        devicePtr, queuePtr,
                        mainFencePtr, mainFenceEvent, mainFenceValue,
                        presentFencePtr, presentFenceEvent, presentFenceValue,
                        presentCount, "dxr-static-arena-scratch-resize"))
                {
                    if (newScratchRes) newScratchRes->Release();
                    if (newBlasRes)
                    {
                        (void)newBlasRes->SetName(L"Firedodo_DxrStaticArenaBlas");
                        sStaticArenaBLASBuffer = newBlasRes;
                        sStaticArenaBLASCapacity = allocResultBytes;
                    }
                    return { 0u, 0u };
                }
                sStaticArenaScratchCapacity = 0u;
            }
        }

        if (newScratchRes)
        {
            (void)newScratchRes->SetName(L"Firedodo_DxrStaticBlasScratch");
            sStaticArenaScratchBuffer = newScratchRes;
            sStaticArenaScratchCapacity = allocScratchBytes;
        }
        if (newBlasRes)
        {
            (void)newBlasRes->SetName(L"Firedodo_DxrStaticArenaBlas");
            sStaticArenaBLASBuffer = newBlasRes;
            sStaticArenaBLASCapacity = allocResultBytes;
        }
    }

    return { range.vertexCount, range.indexCount };
}

bool recordStaticArenaBLASBuildIfNeeded(
    ID3D12GraphicsCommandList4* cmdList4,
    ID3D12Resource* staticVbRes,
    ID3D12Resource* staticIbRes,
    const firedodo_dxr_static::GeometryRange& range,
    const firedodo_dxr_static::GeometryKey& candidate) noexcept
{
    if (!cmdList4 || !candidate.valid() ||
        !sStaticArenaBLASBuffer || !sStaticArenaScratchBuffer)
    {
        return false;
    }

    if (sStaticArenaBlasHistory.reusable(candidate))
    {
        return true;
    }

    const auto geomDesc = describeStaticArenaTriangles(*staticVbRes, *staticIbRes, range);

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = {};
    blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    blasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    blasInputs.NumDescs = 1u;
    blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    blasInputs.pGeometryDescs = &geomDesc;

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc = {};
    buildDesc.Inputs = blasInputs;
    buildDesc.SourceAccelerationStructureData = 0ULL;
    buildDesc.DestAccelerationStructureData = sStaticArenaBLASBuffer->GetGPUVirtualAddress();
    buildDesc.ScratchAccelerationStructureData = sStaticArenaScratchBuffer->GetGPUVirtualAddress();

    cmdList4->BuildRaytracingAccelerationStructure(&buildDesc, 0u, nullptr);

    D3D12_RESOURCE_BARRIER uavBarrier = {};
    uavBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uavBarrier.UAV.pResource = sStaticArenaBLASBuffer;
    cmdList4->ResourceBarrier(1u, &uavBarrier);

    return true;
}

bool ensureDxrUploadBufferSlice(
    ID3D12Device5* dev5,
    UINT sliceIdx,
    UINT64 neededBytes,
    ID3D12Resource* (&uploadSlots)[3],
    uint8_t* (&mappedSlots)[3],
    UINT64 (&capSlots)[3],
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount,
    const char* reason) noexcept
{
    if (!dev5 || sliceIdx >= 3u)
    {
        return false;
    }
    const UINT64 minBytes = std::max<UINT64>(4096ULL, (neededBytes + 255ULL) & ~255ULL);
    if (uploadSlots[sliceIdx] && capSlots[sliceIdx] >= minBytes)
    {
        return mapDxrUploadPersistent(uploadSlots[sliceIdx], mappedSlots[sliceIdx]) != nullptr;
    }
    // R101: Allocate & map replacement upload slice BEFORE unmapping/retiring the existing slice
    // so allocation or Map failure never nulls out an in-use upload ring slot.
    D3D12_HEAP_PROPERTIES upHeap = {};
    upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = minBytes;
    d.Height = 1u;
    d.DepthOrArraySize = 1u;
    d.MipLevels = 1u;
    d.SampleDesc.Count = 1u;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* newBuf = nullptr;
    if (FAILED(dev5->CreateCommittedResource(
            &upHeap, D3D12_HEAP_FLAG_NONE, &d,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
            __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newBuf))) ||
        !newBuf)
    {
        return false;
    }
    uint8_t* newMapped = nullptr;
    if (!mapDxrUploadPersistent(newBuf, newMapped))
    {
        newBuf->Release();
        return false;
    }

    if (uploadSlots[sliceIdx])
    {
        unmapDxrUploadPointer(uploadSlots[sliceIdx], mappedSlots[sliceIdx]);
        if (!retireD3D12ResourceFenceDeferredOrDrain(
                uploadSlots[sliceIdx], capSlots[sliceIdx],
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, reason))
        {
            unmapDxrUploadPointer(newBuf, newMapped);
            newBuf->Release();
            return false;
        }
        capSlots[sliceIdx] = 0u;
    }

    (void)newBuf->SetName(L"Firedodo_DxrUploadSlice");
    uploadSlots[sliceIdx] = newBuf;
    mappedSlots[sliceIdx] = newMapped;
    capSlots[sliceIdx] = minBytes;
    return true;
}

bool ensureSharedMultiPartBlasScratchBuffer(
    ID3D12Device5* dev5,
    UINT64 maxSingleScratchBytes,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount) noexcept
{
    if (!dev5 || maxSingleScratchBytes == 0u)
    {
        return (dev5 != nullptr);
    }
    constexpr UINT64 kSharedScratchPoolBytes = 16ULL * 1024ULL * 1024ULL;
    const UINT64 targetScratchBytes = std::max<UINT64>(
        kSharedScratchPoolBytes,
        ((maxSingleScratchBytes * 5ULL / 4ULL) + 65535ULL) & ~65535ULL);
    const bool scratchOversized =
        (sStaticArenaScratchBuffer != nullptr) &&
        (sStaticArenaScratchCapacity > kSharedScratchPoolBytes) &&
        (targetScratchBytes < sStaticArenaScratchCapacity);
    if (sStaticArenaScratchBuffer != nullptr &&
        sStaticArenaScratchCapacity >= targetScratchBytes &&
        !scratchOversized)
    {
        return true;
    }

    // R101: Allocate replacement shared scratch buffer BEFORE retiring existing scratch so
    // an allocation failure under VRAM pressure keeps the old scratch buffer intact.
    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC scratchDesc = {};
    scratchDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    scratchDesc.Width = targetScratchBytes;
    scratchDesc.Height = 1u;
    scratchDesc.DepthOrArraySize = 1u;
    scratchDesc.MipLevels = 1u;
    scratchDesc.SampleDesc.Count = 1u;
    scratchDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    scratchDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    ID3D12Resource* newScratch = nullptr;
    if (FAILED(dev5->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &scratchDesc,
            D3D12_RESOURCE_STATE_COMMON, nullptr,
            __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newScratch))) ||
        !newScratch)
    {
        return false;
    }

    if (sStaticArenaScratchBuffer)
    {
        sStaticArenaBlasHistory.invalidate();
        if (!retireD3D12ResourceFenceDeferredOrDrain(
                sStaticArenaScratchBuffer, sStaticArenaScratchCapacity,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, scratchOversized ? "dxr-multipart-scratch-shrink" : "dxr-multipart-scratch-grow"))
        {
            newScratch->Release();
            return false;
        }
        sStaticArenaScratchCapacity = 0u;
    }

    (void)newScratch->SetName(L"Firedodo_DxrSharedBlasScratch");
    sStaticArenaScratchBuffer = newScratch;
    sStaticArenaScratchCapacity = targetScratchBytes;
    return true;
}

bool evictUnusedStaticBlasEntriesWithHysteresis(
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount,
    std::vector<std::size_t>* optIoCacheIndices) noexcept
{
    if (sMultiPartStaticBlasCache.empty())
    {
        sMultiPartBlasCacheBytes = sStaticBlasSlabPool.totalUsedBytes();
        return true;
    }

    constexpr std::uint64_t kStaticBlasMinRetainFrames = 360ULL;
    constexpr UINT64 kStaticBlasSoftCapBytes = 512ULL * 1024ULL * 1024ULL;

    try
    {
        const std::size_t count = sMultiPartStaticBlasCache.size();
        static thread_local std::vector<std::uint8_t> sEvictMask;
        sEvictMask.assign(count, 0u);
        auto& evictMask = sEvictMask;
        bool anyToEvict = false;
        UINT64 projectedBytes = sStaticBlasSlabPool.totalUsedBytes();

        for (std::size_t ci = 0u; ci < count; ++ci)
        {
            const auto& entry = sMultiPartStaticBlasCache[ci];
            if (entry.usedThisFrame)
            {
                continue;
            }
            const std::uint64_t ageFrames =
                (sStaticBlasFrameSerial > entry.lastUsedFrame)
                    ? (sStaticBlasFrameSerial - entry.lastUsedFrame)
                    : 0u;
            if (!entry.alloc.valid() || ageFrames > kStaticBlasMinRetainFrames)
            {
                evictMask[ci] = 1u;
                anyToEvict = true;
                if (projectedBytes >= entry.alloc.byteSize) projectedBytes -= entry.alloc.byteSize;
                else projectedBytes = 0u;
            }
        }

        if (projectedBytes > kStaticBlasSoftCapBytes)
        {
            std::vector<std::size_t> lruCandidates;
            lruCandidates.reserve(count);
            for (std::size_t ci = 0u; ci < count; ++ci)
            {
                if (!sMultiPartStaticBlasCache[ci].usedThisFrame && !evictMask[ci])
                {
                    lruCandidates.push_back(ci);
                }
            }
            std::sort(
                lruCandidates.begin(),
                lruCandidates.end(),
                [](std::size_t a, std::size_t b) noexcept {
                    return sMultiPartStaticBlasCache[a].lastUsedFrame <
                           sMultiPartStaticBlasCache[b].lastUsedFrame;
                });
            for (std::size_t ci : lruCandidates)
            {
                if (projectedBytes <= kStaticBlasSoftCapBytes)
                {
                    break;
                }
                evictMask[ci] = 1u;
                anyToEvict = true;
                const UINT64 sz = sMultiPartStaticBlasCache[ci].alloc.byteSize;
                if (projectedBytes >= sz) projectedBytes -= sz;
                else projectedBytes = 0u;
            }
        }

        if (!anyToEvict)
        {
            sMultiPartBlasCacheBytes = sStaticBlasSlabPool.totalUsedBytes() + sStaticOmmSlabPool.totalUsedBytes();
            return true;
        }

        std::vector<std::size_t> oldToNew(count, SIZE_MAX);
        std::vector<MultiPartStaticBlasEntry> kept;
        kept.reserve(count);
        for (std::size_t ci = 0u; ci < count; ++ci)
        {
            auto& entry = sMultiPartStaticBlasCache[ci];
            if (evictMask[ci])
            {
                if (!entry.alloc.valid() ||
                    sStaticBlasSlabPool.freeAllocation(
                        entry.alloc, entry.lastSubmittedFence, entry.built, completedBridgeFence,
                        devicePtr, queuePtr,
                        mainFencePtr, mainFenceEvent, mainFenceValue,
                        presentFencePtr, presentFenceEvent, presentFenceValue,
                        presentCount, "dxr-multipart-blas-lru-evict", entry.lastAsyncDxrFence))
                {
                    if (entry.ommAlloc.valid())
                    {
                        (void)sStaticOmmSlabPool.freeAllocation(
                            entry.ommAlloc, entry.lastSubmittedFence, entry.ommBuilt, completedBridgeFence,
                            devicePtr, queuePtr,
                            mainFencePtr, mainFenceEvent, mainFenceValue,
                            presentFencePtr, presentFenceEvent, presentFenceValue,
                            presentCount, "dxr-multipart-omm-lru-evict", entry.lastAsyncDxrFence);
                    }
                    continue;
                }
            }
            oldToNew[ci] = kept.size();
            kept.push_back(entry);
        }
        sMultiPartStaticBlasCache.swap(kept);
        ++sMultiPartBlasCacheMutationEpoch;
        ++sMultiPartBlasCacheIndexEpoch;
        sMultiPartBlasCacheBytes = sStaticBlasSlabPool.totalUsedBytes() + sStaticOmmSlabPool.totalUsedBytes();

        if (optIoCacheIndices != &sCachedMultiPartStaticSnap.cacheIndices)
        {
            sCachedMultiPartStaticSnap.invalidate();
        }
        if (optIoCacheIndices)
        {
            for (std::size_t& idx : *optIoCacheIndices)
            {
                if (idx < oldToNew.size() && oldToNew[idx] != SIZE_MAX)
                {
                    idx = oldToNew[idx];
                }
                else
                {
                    if (optIoCacheIndices == &sCachedMultiPartStaticSnap.cacheIndices)
                    {
                        sCachedMultiPartStaticSnap.invalidate();
                    }
                    return false;
                }
            }
        }
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void tickStaticBlasCacheIdleFrame(
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount) noexcept
{
    ++sStaticBlasFrameSerial;
    sStaticBlasSlabPool.warmSlabsToKeep = 6u;
    sStaticBlasSlabPool.reclaimCompletedFrees(
        completedBridgeFence,
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount, "dxr-multipart-blas-idle-reclaim");
    if (!sStaticOmmSlabPool.deferredFrees.empty())
    {
        sStaticOmmSlabPool.reclaimCompletedFrees(
            completedBridgeFence,
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, "dxr-multipart-omm-idle-reclaim");
    }
    for (auto& entry : sMultiPartStaticBlasCache)
    {
        entry.usedThisFrame = false;
    }
    (void)evictUnusedStaticBlasEntriesWithHysteresis(
        completedBridgeFence,
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount, nullptr);
    sCachedMultiPartStaticSnap.invalidate();
}

bool tryReuseMultiPartStaticBLASResourcesFromSnapshot(
    ID3D12Device5* dev5,
    ID3D12Resource* staticVbRes,
    ID3D12Resource* staticIbRes,
    std::uint64_t queriedEpoch,
    std::size_t queriedPartCount,
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount) noexcept
{
    if (!dev5 || !staticVbRes || !staticIbRes || queriedEpoch == 0u || queriedPartCount == 0u)
    {
        return false;
    }
    const std::size_t admittedCount = sCachedMultiPartStaticSnap.admittedParts.size();
    if (sCachedMultiPartStaticSnap.snapshotEpoch != queriedEpoch ||
        sCachedMultiPartStaticSnap.rawPartCount != queriedPartCount ||
        sCachedMultiPartStaticSnap.staticVb != staticVbRes ||
        sCachedMultiPartStaticSnap.staticIb != staticIbRes ||
        admittedCount == 0u ||
        sCachedMultiPartStaticSnap.cacheIndices.size() != admittedCount ||
        sCachedMultiPartStaticSnap.packedMeta.size() != admittedCount ||
        sCachedMultiPartStaticSnap.packedExtras.size() != admittedCount * 4u)
    {
        return false;
    }
    const bool partialColdSnap =
        sCachedMultiPartStaticSnap.hasPendingColdParts ||
        (admittedCount < queriedPartCount);
    // R82 (D6): Never stall cold BLAS warmup for 64 frames when unbuilt parts remain; admit a
    // time-budgeted slice every frame in prepareMultiPartStaticBLASResources until fully warm.
    if (partialColdSnap)
    {
        return false;
    }
    const std::uint64_t curStaticArenaGen = firedodoQueryDirectNativeStaticArenaGeneration();
    const std::uint64_t curStaticRecycleEpoch = firedodoQueryDirectNativeStaticArenaRecycleEpoch();
    if (curStaticArenaGen != sCachedMultiPartStaticSnap.staticArenaGen ||
        curStaticRecycleEpoch != sCachedMultiPartStaticSnap.staticArenaRecycleEpoch)
    {
        return false;
    }
    const std::size_t cacheSize = sMultiPartStaticBlasCache.size();
    const bool fastCleanBlasCache =
        dxrInstanceCacheEnabled() &&
        sCachedMultiPartStaticSnap.allBuiltConfirmed &&
        sCachedMultiPartStaticSnap.blasCacheMutationEpoch == sMultiPartBlasCacheMutationEpoch &&
        sCachedMultiPartStaticSnap.packedBlasAddrs.size() == admittedCount &&
        sCachedMultiPartStaticSnap.packedStaticInstDescs.size() == admittedCount &&
        (partialColdSnap ? (cacheSize >= admittedCount) : (cacheSize >= queriedPartCount)) &&
        ((sStaticBlasFrameSerial & 127u) != 0u);

    if (fastCleanBlasCache)
    {
        ++sStaticBlasFrameSerial;
        if (!sStaticBlasSlabPool.deferredFrees.empty())
        {
            sStaticBlasSlabPool.reclaimCompletedFrees(
                completedBridgeFence,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, "dxr-multipart-blas-slab-reclaim");
        }
        if (!sStaticOmmSlabPool.deferredFrees.empty())
        {
            sStaticOmmSlabPool.reclaimCompletedFrees(
                completedBridgeFence,
                devicePtr, queuePtr,
                mainFencePtr, mainFenceEvent, mainFenceValue,
                presentFencePtr, presentFenceEvent, presentFenceValue,
                presentCount, "dxr-multipart-omm-slab-reclaim");
        }
        return true;
    }

    for (std::size_t idx : sCachedMultiPartStaticSnap.cacheIndices)
    {
        if (idx >= cacheSize)
        {
            return false;
        }
        const auto& entry = sMultiPartStaticBlasCache[idx];
        if (!entry.alloc.valid() || !entry.built ||
            entry.key.vertices != staticVbRes || entry.key.indices != staticIbRes ||
            (curStaticArenaGen != 0u && entry.arenaGen != 0u && entry.arenaGen != curStaticArenaGen))
        {
            return false;
        }
    }

    ++sStaticBlasFrameSerial;
    sStaticBlasSlabPool.warmSlabsToKeep = 6u;
    sStaticBlasSlabPool.reclaimCompletedFrees(
        completedBridgeFence,
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount, "dxr-multipart-blas-slab-reclaim");
    if (!sStaticOmmSlabPool.deferredFrees.empty())
    {
        sStaticOmmSlabPool.reclaimCompletedFrees(
            completedBridgeFence,
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, "dxr-multipart-omm-slab-reclaim");
    }

    for (auto& entry : sMultiPartStaticBlasCache)
    {
        entry.usedThisFrame = false;
    }
    for (std::size_t idx : sCachedMultiPartStaticSnap.cacheIndices)
    {
        auto& entry = sMultiPartStaticBlasCache[idx];
        entry.usedThisFrame = true;
        entry.lastUsedFrame = sStaticBlasFrameSerial;
        if (curStaticArenaGen != 0u)
        {
            entry.arenaGen = curStaticArenaGen;
        }
    }

    if (!evictUnusedStaticBlasEntriesWithHysteresis(
            completedBridgeFence,
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, &sCachedMultiPartStaticSnap.cacheIndices))
    {
        sCachedMultiPartStaticSnap.invalidate();
        return false;
    }
    sCachedMultiPartStaticSnap.blasCacheMutationEpoch = sMultiPartBlasCacheMutationEpoch;
    sCachedMultiPartStaticSnap.allBuiltConfirmed = true;
    return true;
}

// A repack of the static arena copies the live slices unchanged to new places. A BLAS and its opacity
// micromap hold their own triangles, so they are kept and only their keys move.
static void moveStaticBlasCacheToRepackedArena(
    std::uint64_t arenaGeneration,
    ID3D12Resource* staticVbRes,
    ID3D12Resource* staticIbRes) noexcept
{
    const auto moves = firedodo_dxr_static::arenaMoveJournal().into(arenaGeneration);
    if (!moves || sMultiPartStaticBlasCache.empty())
    {
        return;
    }
    auto moveKey = [&](firedodo_dxr_static::GeometryKey& key) noexcept -> bool {
        if (!moves->move(key))
        {
            return false;
        }
        key.vertices = staticVbRes;
        key.indices = staticIbRes;
        return true;
    };
    std::size_t moved = 0u;
    for (auto& entry : sMultiPartStaticBlasCache)
    {
        if ((entry.arenaGen == 0u || entry.arenaGen == moves->oldGeneration()) && moveKey(entry.key))
        {
            entry.arenaGen = arenaGeneration;
            ++moved;
        }
    }
    // Compacted sizes still on their way back from the GPU find their BLAS by the same key.
    for (auto& slot : sDxrCompactionRing.slots)
    {
        for (auto& item : slot.items)
        {
            (void)moveKey(item.key);
        }
    }
    if (moved > 0u)
    {
        ++sMultiPartBlasCacheMutationEpoch;
        ++sMultiPartBlasCacheIndexEpoch;
    }
    LL_INFOS("Firedodo") << "[DxrArenaRepack] generation=" << arenaGeneration
        << " liveSlices=" << moves->size()
        << " blasMoved=" << moved
        << " blasDropped=" << (sMultiPartStaticBlasCache.size() - moved) << LL_ENDL;
}

// Shadows and light jump when much of the traced world goes missing between two frames. wanted is
// what the frame asked for; traced lacks the parts that have no BLAS yet.
static void noteTracedStaticWorldSize(std::size_t wanted, std::size_t traced) noexcept
{
    static std::size_t sLastTraced = 0u;
    static std::chrono::steady_clock::time_point sLastReport{};
    if (sLastTraced >= 400u && traced < sLastTraced / 2u)
    {
        const auto now = std::chrono::steady_clock::now();
        if (sLastReport == std::chrono::steady_clock::time_point{} || now - sLastReport >= std::chrono::seconds(1))
        {
            sLastReport = now;
            LL_WARNS("Firedodo") << "[DxrWorldDrop] frame=" << LLFrameTimer::getFrameCount()
                << " traced=" << traced
                << " before=" << sLastTraced
                << " wanted=" << wanted << LL_ENDL;
        }
    }
    sLastTraced = traced;
}

bool prepareMultiPartStaticBLASResources(
    ID3D12Device5* dev5,
    ID3D12Resource* staticVbRes,
    ID3D12Resource* staticIbRes,
    const std::vector<FiredodoDxrStaticPartV1>& rawParts,
    const LLVector3& camPos,
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount,
    std::vector<FiredodoDxrStaticPartV1>& outAdmittedParts,
    std::vector<std::size_t>& outCacheIndices,
    bool& outAnyNeedsBuild,
    UINT64& outMaxScratchBytes) noexcept
{
    outAdmittedParts.clear();
    outCacheIndices.clear();
    outAnyNeedsBuild = false;
    outMaxScratchBytes = 0u;

    ++sStaticBlasFrameSerial;
    sStaticBlasSlabPool.warmSlabsToKeep = 6u;
    sStaticBlasSlabPool.reclaimCompletedFrees(
        completedBridgeFence,
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount, "dxr-multipart-blas-slab-reclaim");
    if (!sStaticOmmSlabPool.deferredFrees.empty())
    {
        sStaticOmmSlabPool.reclaimCompletedFrees(
            completedBridgeFence,
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, "dxr-multipart-omm-slab-reclaim");
    }

    for (auto& entry : sMultiPartStaticBlasCache)
    {
        entry.usedThisFrame = false;
    }

    bool ok = (dev5 != nullptr && staticVbRes != nullptr && staticIbRes != nullptr && !rawParts.empty());
    if (ok)
    {
        const D3D12_RESOURCE_DESC vbDesc = staticVbRes->GetDesc();
        const D3D12_RESOURCE_DESC ibDesc = staticIbRes->GetDesc();
        if (vbDesc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER ||
            ibDesc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER)
        {
            ok = false;
        }
        else
        {
            const std::uint64_t maxVerts = vbDesc.Width / kNativeStaticSceneVertexStrideBytes;
            const std::uint64_t maxIndices = ibDesc.Width / sizeof(std::uint32_t);
            auto sameGeometryKey = [](
                const firedodo_dxr_static::GeometryKey& a,
                const firedodo_dxr_static::GeometryKey& b) noexcept -> bool {
                return a.vertices == b.vertices &&
                       a.indices == b.indices &&
                       a.vertexCount == b.vertexCount &&
                       a.indexCount == b.indexCount &&
                       a.contentRevision == b.contentRevision &&
                       a.firstIndex == b.firstIndex &&
                       a.baseVertex == b.baseVertex;
            };

            try
            {
                const std::uint64_t curStaticArenaGen = firedodoQueryDirectNativeStaticArenaGeneration();
                const std::uint64_t curStaticRecycleEpoch = firedodoQueryDirectNativeStaticArenaRecycleEpoch();
                static thread_local std::uint64_t sLastSpanCheckArenaGen = 0u;
                static thread_local std::uint64_t sLastSpanCheckRecycleEpoch = 0u;
                static thread_local ID3D12Resource* sLastSpanCheckVb = nullptr;
                static thread_local ID3D12Resource* sLastSpanCheckIb = nullptr;
                if (curStaticArenaGen != sLastSpanCheckArenaGen)
                {
                    moveStaticBlasCacheToRepackedArena(curStaticArenaGen, staticVbRes, staticIbRes);
                }

                // Evict superseded static arena slices immediately (on staticArenaGeneration repack, VB/IB swap,
                // or [firstIndex, firstIndex + indexCount) overlap with a newer contentRevision) while preserving
                // 360-frame hysteresis across camera pans where curStaticArenaGen and recycleEpoch are unchanged.
                const bool needSpanOverlapCheck =
                    !sMultiPartStaticBlasCache.empty() &&
                    (curStaticArenaGen == 0u ||
                     curStaticArenaGen != sLastSpanCheckArenaGen ||
                     curStaticRecycleEpoch != sLastSpanCheckRecycleEpoch ||
                     staticVbRes != sLastSpanCheckVb ||
                     staticIbRes != sLastSpanCheckIb);
                if (needSpanOverlapCheck)
                {
                    struct IncomingRangeSpan
                    {
                        std::uint32_t beginOff = 0u;
                        std::uint32_t endOff = 0u;
                        std::uint64_t contentRev = 0u;
                    };
                    static thread_local std::vector<IncomingRangeSpan> sIncomingIdxSpans;
                    static thread_local std::vector<std::uint32_t> sIncomingMaxEnd;
                    static thread_local std::vector<IncomingRangeSpan> sIncomingVertSpans;
                    static thread_local std::vector<std::uint32_t> sIncomingVertMaxEnd;
                    static thread_local std::vector<std::uint8_t> sSupMask;
                    static thread_local std::vector<MultiPartStaticBlasEntry> sActiveGenEntries;

                    bool anyNeedsSpanOverlapCheck = false;
                    for (const auto& entry : sMultiPartStaticBlasCache)
                    {
                        if (entry.key.vertices == staticVbRes &&
                            entry.key.indices == staticIbRes &&
                            (curStaticArenaGen == 0u || entry.arenaGen == 0u || entry.arenaGen == curStaticArenaGen) &&
                            (entry.key.indexCount > 0u || entry.key.vertexCount > 0u))
                        {
                            anyNeedsSpanOverlapCheck = true;
                            break;
                        }
                    }

                    sIncomingIdxSpans.clear();
                    sIncomingMaxEnd.clear();
                    sIncomingVertSpans.clear();
                    sIncomingVertMaxEnd.clear();
                    if (anyNeedsSpanOverlapCheck)
                    {
                        auto finalizeSpanIndex = [](
                            std::vector<IncomingRangeSpan>& spans,
                            std::vector<std::uint32_t>& maxEnds) {
                            std::sort(
                                spans.begin(),
                                spans.end(),
                                [](const IncomingRangeSpan& a, const IncomingRangeSpan& b) noexcept {
                                    if (a.beginOff != b.beginOff)
                                    {
                                        return a.beginOff < b.beginOff;
                                    }
                                    return a.endOff < b.endOff;
                                });
                            maxEnds.resize(spans.size());
                            std::uint32_t runningMaxEnd = 0u;
                            for (std::size_t si = 0u; si < spans.size(); ++si)
                            {
                                runningMaxEnd = std::max(runningMaxEnd, spans[si].endOff);
                                maxEnds[si] = runningMaxEnd;
                            }
                        };
                        sIncomingIdxSpans.reserve(rawParts.size());
                        sIncomingVertSpans.reserve(rawParts.size());
                        for (const auto& rp : rawParts)
                        {
                            if (rp.range.indexCount > 0u)
                            {
                                const std::uint64_t end64 =
                                    static_cast<std::uint64_t>(rp.range.firstIndex) +
                                    static_cast<std::uint64_t>(rp.range.indexCount);
                                const std::uint32_t clampedEnd =
                                    (end64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : static_cast<std::uint32_t>(end64);
                                sIncomingIdxSpans.push_back(IncomingRangeSpan{
                                    rp.range.firstIndex, clampedEnd, rp.range.contentRevision });
                            }
                            if (rp.range.vertexCount > 0u && rp.range.baseVertex >= 0)
                            {
                                const std::uint32_t bv = static_cast<std::uint32_t>(rp.range.baseVertex);
                                const std::uint64_t vEnd64 =
                                    static_cast<std::uint64_t>(bv) +
                                    static_cast<std::uint64_t>(rp.range.vertexCount);
                                const std::uint32_t clampedVEnd =
                                    (vEnd64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : static_cast<std::uint32_t>(vEnd64);
                                sIncomingVertSpans.push_back(IncomingRangeSpan{
                                    bv, clampedVEnd, rp.range.contentRevision });
                            }
                        }
                        finalizeSpanIndex(sIncomingIdxSpans, sIncomingMaxEnd);
                        finalizeSpanIndex(sIncomingVertSpans, sIncomingVertMaxEnd);
                    }

                    auto spanConflictsIncoming = [](
                        std::uint32_t eBegin,
                        std::uint32_t eCount,
                        std::uint64_t eRev,
                        const std::vector<IncomingRangeSpan>& spans,
                        const std::vector<std::uint32_t>& maxEnds) noexcept -> bool {
                        if (eCount == 0u || spans.empty())
                        {
                            return false;
                        }
                        const std::uint64_t eEnd64 =
                            static_cast<std::uint64_t>(eBegin) +
                            static_cast<std::uint64_t>(eCount);
                        const std::uint32_t eEnd =
                            (eEnd64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : static_cast<std::uint32_t>(eEnd64);
                        const auto it = std::upper_bound(maxEnds.begin(), maxEnds.end(), eBegin);
                        for (std::size_t si = static_cast<std::size_t>(it - maxEnds.begin());
                             si < spans.size() && spans[si].beginOff < eEnd;
                             ++si)
                        {
                            if (spans[si].endOff > eBegin && spans[si].contentRev != eRev)
                            {
                                return true;
                            }
                        }
                        return false;
                    };

                    // Wildfire R159b: Check BOTH index-span AND vertex-span overlap with differing
                    // contentRevision because static-arena vertex and index free-lists allocate independently.
                    auto isEntrySuperseded = [&](const MultiPartStaticBlasEntry& entry) noexcept -> bool {
                        if (entry.key.vertices != staticVbRes || entry.key.indices != staticIbRes)
                        {
                            return true;
                        }
                        if (curStaticArenaGen != 0u &&
                            entry.arenaGen != 0u &&
                            entry.arenaGen != curStaticArenaGen)
                        {
                            return true;
                        }
                        if (spanConflictsIncoming(
                                entry.key.firstIndex, entry.key.indexCount, entry.key.contentRevision,
                                sIncomingIdxSpans, sIncomingMaxEnd))
                        {
                            return true;
                        }
                        const std::uint32_t eBv =
                            static_cast<std::uint32_t>(std::max<std::int32_t>(0, entry.key.baseVertex));
                        if (spanConflictsIncoming(
                                eBv, entry.key.vertexCount, entry.key.contentRevision,
                                sIncomingVertSpans, sIncomingVertMaxEnd))
                        {
                            return true;
                        }
                        return false;
                    };

                    sSupMask.assign(sMultiPartStaticBlasCache.size(), 0u);
                    bool hasSuperseded = false;
                    for (std::size_t ci = 0u; ci < sMultiPartStaticBlasCache.size(); ++ci)
                    {
                        if (isEntrySuperseded(sMultiPartStaticBlasCache[ci]))
                        {
                            sSupMask[ci] = 1u;
                            hasSuperseded = true;
                        }
                    }
                    if (hasSuperseded)
                    {
                        sActiveGenEntries.clear();
                        sActiveGenEntries.reserve(sMultiPartStaticBlasCache.size());
                        for (std::size_t ci = 0u; ci < sMultiPartStaticBlasCache.size(); ++ci)
                        {
                            auto& entry = sMultiPartStaticBlasCache[ci];
                            if (sSupMask[ci])
                            {
                                if (!entry.alloc.valid() ||
                                    sStaticBlasSlabPool.freeAllocation(
                                        entry.alloc, entry.lastSubmittedFence, entry.built, completedBridgeFence,
                                        devicePtr, queuePtr,
                                        mainFencePtr, mainFenceEvent, mainFenceValue,
                                        presentFencePtr, presentFenceEvent, presentFenceValue,
                                        presentCount, "dxr-multipart-blas-repack-evict", entry.lastAsyncDxrFence))
                                {
                                    if (entry.ommAlloc.valid())
                                    {
                                        (void)sStaticOmmSlabPool.freeAllocation(
                                            entry.ommAlloc, entry.lastSubmittedFence, entry.ommBuilt, completedBridgeFence,
                                            devicePtr, queuePtr,
                                            mainFencePtr, mainFenceEvent, mainFenceValue,
                                            presentFencePtr, presentFenceEvent, presentFenceValue,
                                            presentCount, "dxr-multipart-omm-repack-evict", entry.lastAsyncDxrFence);
                                    }
                                    continue;
                                }
                            }
                            sActiveGenEntries.push_back(entry);
                        }
                        sMultiPartStaticBlasCache.swap(sActiveGenEntries);
                        ++sMultiPartBlasCacheMutationEpoch;
                        ++sMultiPartBlasCacheIndexEpoch;
                        sStaticBlasSlabPool.reclaimCompletedFrees(
                            completedBridgeFence,
                            devicePtr, queuePtr,
                            mainFencePtr, mainFenceEvent, mainFenceValue,
                            presentFencePtr, presentFenceEvent, presentFenceValue,
                            presentCount, "dxr-multipart-blas-repack-reclaim");
                        if (!sStaticOmmSlabPool.deferredFrees.empty())
                        {
                            sStaticOmmSlabPool.reclaimCompletedFrees(
                                completedBridgeFence,
                                devicePtr, queuePtr,
                                mainFencePtr, mainFenceEvent, mainFenceValue,
                                presentFencePtr, presentFenceEvent, presentFenceValue,
                                presentCount, "dxr-multipart-omm-repack-reclaim");
                        }
                        sMultiPartBlasCacheBytes = sStaticBlasSlabPool.totalUsedBytes() + sStaticOmmSlabPool.totalUsedBytes();
                    }
                    sLastSpanCheckArenaGen = curStaticArenaGen;
                    sLastSpanCheckRecycleEpoch = curStaticRecycleEpoch;
                    sLastSpanCheckVb = staticVbRes;
                    sLastSpanCheckIb = staticIbRes;
                }

                auto hashGeometryKey = [](const firedodo_dxr_static::GeometryKey& k) noexcept -> std::size_t {
                    auto mix = [](std::uint64_t h, std::uint64_t v) noexcept -> std::uint64_t {
                        h ^= v + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u);
                        return h;
                    };
                    std::uint64_t h = 0xCBF29CE484222325ULL;
                    h = mix(h, reinterpret_cast<std::uintptr_t>(k.vertices));
                    h = mix(h, reinterpret_cast<std::uintptr_t>(k.indices));
                    h = mix(h, (static_cast<std::uint64_t>(k.vertexCount) << 32u) | k.indexCount);
                    h = mix(h, k.contentRevision);
                    h = mix(h, (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.baseVertex)) << 32u) | k.firstIndex);
                    return static_cast<std::size_t>(h ^ (h >> 33u));
                };

                static thread_local LLVector3 sLastBlasPrepCamPos{};
                static thread_local bool sHasLastBlasPrepCamPos = false;
                const bool isBlasCamMoving =
                    sHasLastBlasPrepCamPos &&
                    ((camPos - sLastBlasPrepCamPos).lengthSquared() > (0.04f * 0.04f));
                sLastBlasPrepCamPos = camPos;
                sHasLastBlasPrepCamPos = true;
                // R82 (D6) + Wildfire R159f + Paket K + PT Phase 3.3: Govern cold static BLAS intake
                // with tighter steady-state walking/flying caps while allowing a bounded 30-frame
                // teleport-arrival burst when VRAM is healthy (never overriding VRAM-pause recovery).
                const std::uint32_t resumeWarmupStage = firedodoQueryDxrResumeWarmupStage();
                const bool teleportBlasBurstActive = firedodoQueryDxrTeleportBlasBurstActive();
                const bool vramSoftPressureNow = firedodoIsNativePtVramSoftPressure();
                const auto coldBlasBudget = firedodo_dxr_blas_budget::computeColdStaticBlasBudget(
                    resumeWarmupStage, isBlasCamMoving, teleportBlasBurstActive, vramSoftPressureNow);
                const std::uint32_t kMaxColdStaticBlasBuildsPerFrame = coldBlasBudget.maxBuilds;
                const std::uint32_t kMaxNearColdStaticBlasBuildsPerFrame = coldBlasBudget.maxNearBuilds;
                const std::uint32_t kMaxColdStaticBlasTrisPerFrame = coldBlasBudget.maxTris;
                const std::uint32_t kMaxNearColdStaticBlasTrisPerFrame = coldBlasBudget.maxNearTris;
                const std::int64_t kColdStaticBlasBudgetUs = coldBlasBudget.budgetUs;
                const std::int64_t kNearColdStaticBlasBudgetUs = coldBlasBudget.nearBudgetUs;
                // BUG-08: Widen close-range priority radius to 40m so nearby trees/foliage never drop out of TLAS.
                constexpr float kNearColdBlasPriorityDistSq = 40.0f * 40.0f;
                const auto coldIntakeStartTime = std::chrono::steady_clock::now();
                const std::size_t neededEntries = sMultiPartStaticBlasCache.size() + kMaxNearColdStaticBlasBuildsPerFrame + 16u;
                std::size_t hashTableCap = 64u;
                while (hashTableCap < neededEntries * 2u + 16u)
                {
                    hashTableCap <<= 1u;
                }
                static thread_local std::vector<std::size_t> sStaticBlasHashTable;
                static thread_local std::uint64_t sHashBuiltIndexEpoch = UINT64_MAX;
                static thread_local std::size_t sHashBuiltCacheSize = SIZE_MAX;
                const bool needHashRebuild =
                    sStaticBlasHashTable.empty() ||
                    sStaticBlasHashTable.size() != hashTableCap ||
                    sHashBuiltIndexEpoch != sMultiPartBlasCacheIndexEpoch ||
                    sHashBuiltCacheSize != sMultiPartStaticBlasCache.size();
                if (needHashRebuild)
                {
                    sStaticBlasHashTable.assign(hashTableCap, SIZE_MAX);
                }
                const std::size_t hashMask = hashTableCap - 1u;
                auto insertStaticHash = [&](std::size_t cacheIdx, const firedodo_dxr_static::GeometryKey& k) noexcept {
                    std::size_t slot = hashGeometryKey(k) & hashMask;
                    while (sStaticBlasHashTable[slot] != SIZE_MAX)
                    {
                        if (sameGeometryKey(sMultiPartStaticBlasCache[sStaticBlasHashTable[slot]].key, k))
                        {
                            return;
                        }
                        slot = (slot + 1u) & hashMask;
                    }
                    sStaticBlasHashTable[slot] = cacheIdx;
                };
                auto findStaticHash = [&](const firedodo_dxr_static::GeometryKey& k) noexcept -> std::size_t {
                    std::size_t slot = hashGeometryKey(k) & hashMask;
                    while (sStaticBlasHashTable[slot] != SIZE_MAX)
                    {
                        const std::size_t ci = sStaticBlasHashTable[slot];
                        if (sameGeometryKey(sMultiPartStaticBlasCache[ci].key, k))
                        {
                            return ci;
                        }
                        slot = (slot + 1u) & hashMask;
                    }
                    return SIZE_MAX;
                };
                if (needHashRebuild)
                {
                    for (std::size_t ci = 0u; ci < sMultiPartStaticBlasCache.size(); ++ci)
                    {
                        insertStaticHash(ci, sMultiPartStaticBlasCache[ci].key);
                    }
                    sHashBuiltIndexEpoch = sMultiPartBlasCacheIndexEpoch;
                    sHashBuiltCacheSize = sMultiPartStaticBlasCache.size();
                }

                struct ColdCandidate
                {
                    std::size_t partIdx = 0u;
                    float distSq = 0.0f;
                    firedodo_dxr_static::GeometryKey key{};
                    bool isOmmUpgrade = false;
                };

                static thread_local std::vector<std::size_t> sChosenCacheIdx;
                static thread_local std::vector<ColdCandidate> sColdCandidates;
                sChosenCacheIdx.assign(rawParts.size(), SIZE_MAX);
                sColdCandidates.clear();
                const bool ommEnabledThisFrame = firedodoQueryDirectNativeDxrOpacityMicromapsEnabled();

                for (std::size_t pi = 0u; pi < rawParts.size(); ++pi)
                {
                    const auto& part = rawParts[pi];
                    if (!firedodo_dxr_static::boundedRange(part.range, maxVerts, maxIndices))
                    {
                        ok = false;
                        break;
                    }
                    const firedodo_dxr_static::GeometryKey key{
                        staticVbRes, staticIbRes,
                        part.range.vertexCount, part.range.indexCount, part.range.contentRevision,
                        part.range.firstIndex, part.range.baseVertex};
                    if (!key.valid())
                    {
                        ok = false;
                        break;
                    }

                    const std::size_t foundIdx = findStaticHash(key);
                    if (foundIdx != SIZE_MAX)
                    {
                        auto& cachedEntry = sMultiPartStaticBlasCache[foundIdx];
                        if (cachedEntry.alloc.valid() && cachedEntry.built)
                        {
                            cachedEntry.usedThisFrame = true;
                            cachedEntry.lastUsedFrame = sStaticBlasFrameSerial;
                            if (curStaticArenaGen != 0u)
                            {
                                cachedEntry.arenaGen = curStaticArenaGen;
                            }
                            sChosenCacheIdx[pi] = foundIdx;
                            // Phase 1.1 / Phase 2 (Item 13, F6): Lazily upgrade cached non-OMM alpha-cut
                            // BLASes (and re-bake when material/texture-generation key changes), keeping
                            // sChosenCacheIdx[pi] pointing at the existing BLAS if frame budget defers it.
                            if (ommEnabledThisFrame && isDxrPartEligibleForStaticOmm(part))
                            {
                                const std::uint64_t wantMatKey = computeDxrPartOmmMaterialKey(part);
                                if (!cachedEntry.hasOmm ||
                                    (cachedEntry.ommBuilt && cachedEntry.ommMaterialKey != wantMatKey))
                                {
                                    ColdCandidate up{};
                                    up.partIdx = pi;
                                    up.distSq = extractStaticPartCamDistSq(part, camPos.mV[0], camPos.mV[1], camPos.mV[2]);
                                    up.key = key;
                                    up.isOmmUpgrade = true;
                                    sColdCandidates.push_back(up);
                                }
                            }
                            continue;
                        }
                    }

                    ColdCandidate cc{};
                    cc.partIdx = pi;
                    cc.distSq = extractStaticPartCamDistSq(part, camPos.mV[0], camPos.mV[1], camPos.mV[2]);
                    cc.key = key;
                    sColdCandidates.push_back(cc);
                }

                if (ok && !sColdCandidates.empty())
                {
                    const auto coldCmp = [](const ColdCandidate& a, const ColdCandidate& b) noexcept {
                        if (a.distSq != b.distSq)
                        {
                            return a.distSq < b.distSq;
                        }
                        return a.partIdx < b.partIdx;
                    };
                    if (sColdCandidates.size() > kMaxNearColdStaticBlasBuildsPerFrame)
                    {
                        auto mid = sColdCandidates.begin() + static_cast<std::ptrdiff_t>(kMaxNearColdStaticBlasBuildsPerFrame);
                        std::nth_element(sColdCandidates.begin(), mid, sColdCandidates.end(), coldCmp);
                        std::sort(sColdCandidates.begin(), mid, coldCmp);
                    }
                    else
                    {
                        // BUG-08: Always sort smaller cold batches by distance too so far objects never burn
                        // the CPU build budget before close-range foliage/tree shadow casters are admitted!
                        std::sort(sColdCandidates.begin(), sColdCandidates.end(), coldCmp);
                    }

                    std::uint32_t coldBuildsScheduled = 0u;
                    std::uint32_t coldTrisScheduled = 0u;
                    std::uint32_t coldOmmBuildsScheduled = 0u;
                    const std::uint64_t startStaticCreates =
                        sStaticBlasSlabPool.createdResourceCount + sStaticOmmSlabPool.createdResourceCount;
                    const bool asyncBlasPreallocAvailable = dxrBlasSlabPrealloc().isAvailable();
                    sStaticBlasSlabPool.prefetchSpareSlabIfNeeded(dev5, DxrBlasSlabPool::kSlabBytes);
                    constexpr std::uint32_t kMaxColdOmmBuildsPerFrame = 20u;
                    constexpr UINT64 kStaticOmmSoftCapBytes = 64ULL * 1024ULL * 1024ULL;
                    for (const ColdCandidate& cc : sColdCandidates)
                    {
                        std::size_t foundIdx = findStaticHash(cc.key);
                        if (foundIdx != SIZE_MAX)
                        {
                            auto& existing = sMultiPartStaticBlasCache[foundIdx];
                            if (existing.alloc.valid() && existing.usedThisFrame && !cc.isOmmUpgrade)
                            {
                                existing.lastUsedFrame = sStaticBlasFrameSerial;
                                existing.arenaGen = curStaticArenaGen;
                                sChosenCacheIdx[cc.partIdx] = foundIdx;
                                if (!existing.built)
                                {
                                    outAnyNeedsBuild = true;
                                    outMaxScratchBytes = std::max(outMaxScratchBytes, std::max(existing.scratchCap, existing.ommScratchCap));
                                }
                                continue;
                            }
                        }

                        const bool isNearPriorityCold = (cc.distSq <= kNearColdBlasPriorityDistSq);
                        const std::uint32_t effMaxBuilds = isNearPriorityCold
                            ? kMaxNearColdStaticBlasBuildsPerFrame
                            : kMaxColdStaticBlasBuildsPerFrame;
                        const std::uint32_t effMaxTris = isNearPriorityCold
                            ? kMaxNearColdStaticBlasTrisPerFrame
                            : kMaxColdStaticBlasTrisPerFrame;
                        const std::int64_t effBudgetUs = isNearPriorityCold
                            ? kNearColdStaticBlasBudgetUs
                            : kColdStaticBlasBudgetUs;
                        if (coldBuildsScheduled >= effMaxBuilds)
                        {
                            if (!isNearPriorityCold) { break; }
                            continue;
                        }
                        if (coldBuildsScheduled >= 1u)
                        {
                            // Paket K: Never stack multiple WDDM CreateCommittedResource BLAS/OMM slab
                            // allocations into the same render frame (eliminates 60-289 ms bursts).
                            const std::uint64_t curStaticCreates =
                                sStaticBlasSlabPool.createdResourceCount + sStaticOmmSlabPool.createdResourceCount;
                            if (curStaticCreates > startStaticCreates)
                            {
                                break;
                            }
                            const auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - coldIntakeStartTime).count();
                            if (elapsedUs >= effBudgetUs ||
                                coldTrisScheduled >= effMaxTris)
                            {
                                if (!isNearPriorityCold) { break; }
                                continue;
                            }
                        }

                        const auto& part = rawParts[cc.partIdx];
                        auto geomDesc = describeStaticArenaTriangles(*staticVbRes, *staticIbRes, part.range);
                        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = {};
                        blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
                        blasInputs.Flags =
                            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE |
                            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
                        blasInputs.NumDescs = 1u;
                        blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
                        blasInputs.pGeometryDescs = &geomDesc;

                        // Wildfire R157 (Path Tracing Steg 3A): Allocate a cached 4-state Hardware Opacity Micromap
                        // array (level 3 = 64 micro-triangles/tri) for eligible static alpha-cutout geometry.
                        DxrBlasAllocation newOmmAlloc{};
                        UINT64 ommScratchBytes = 0u;
                        std::uint64_t newOmmMatKey = 0u;
                        std::uint32_t newOmmTriCount = 0u;
                        std::uint8_t newOmmSubdivLevel = 3u;
                        bool buildWithOmm = false;
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
                        D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC ommBaseTriDesc = geomDesc.Triangles;
                        D3D12_RAYTRACING_GEOMETRY_OMM_LINKAGE_DESC ommLinkDesc = {};
                        if (ommEnabledThisFrame &&
                            coldOmmBuildsScheduled < kMaxColdOmmBuildsPerFrame &&
                            sStaticOmmSlabPool.totalUsedBytes() < kStaticOmmSoftCapBytes &&
                            isDxrPartEligibleForStaticOmm(part))
                        {
                            const std::uint32_t triCount = part.range.indexCount / 3u;
                            const std::uint8_t subdivLevel = (triCount <= 4096u) ? 3u : 2u;
                            D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY hist = {};
                            hist.Count = triCount;
                            hist.SubdivisionLevel = subdivLevel;
                            hist.Format = D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_4_STATE;
                            D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC ommArrDesc = {};
                            ommArrDesc.NumOmmHistogramEntries = 1u;
                            ommArrDesc.pOmmHistogram = &hist;
                            // Non-null aligned dummy addresses satisfy D3D12 prebuild validation (error 1298);
                            // GetRaytracingAccelerationStructurePrebuildInfo never dereferences them.
                            ommArrDesc.InputBuffer = 256ULL;
                            ommArrDesc.PerOmmDescs.StartAddress = 256ULL;
                            ommArrDesc.PerOmmDescs.StrideInBytes = 8ULL;
                            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS ommPreIn = {};
                            ommPreIn.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_OPACITY_MICROMAP_ARRAY;
                            ommPreIn.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
                            ommPreIn.NumDescs = 1u;
                            ommPreIn.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
                            ommPreIn.pOpacityMicromapArrayDesc = &ommArrDesc;
                            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO ommPre = {};
                            dev5->GetRaytracingAccelerationStructurePrebuildInfo(&ommPreIn, &ommPre);
                            const UINT64 needOmmResult = std::max<UINT64>(
                                256ULL, (ommPre.ResultDataMaxSizeInBytes + 255ULL) & ~255ULL);
                            const UINT64 needOmmScratch = std::max<UINT64>(
                                256ULL, (ommPre.ScratchDataSizeInBytes + 255ULL) & ~255ULL);
                            const bool allowSyncOmmSlab =
                                !asyncBlasPreallocAvailable ||
                                (sStaticOmmSlabPool.slabs.empty() && coldBuildsScheduled == 0u);
                            if (ommPre.ResultDataMaxSizeInBytes > 0u &&
                                (sStaticOmmSlabPool.totalUsedBytes() + needOmmResult <= kStaticOmmSoftCapBytes) &&
                                sStaticOmmSlabPool.allocate(dev5, needOmmResult, newOmmAlloc, allowSyncOmmSlab))
                            {
                                ommLinkDesc.OpacityMicromapIndexBuffer = { 0ULL, 0ULL };
                                ommLinkDesc.OpacityMicromapIndexFormat = DXGI_FORMAT_UNKNOWN;
                                ommLinkDesc.OpacityMicromapBaseLocation = 0u;
                                ommLinkDesc.OpacityMicromapArray = newOmmAlloc.gpuVa;
                                geomDesc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES;
                                geomDesc.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION;
                                geomDesc.OmmTriangles.pTriangles = &ommBaseTriDesc;
                                geomDesc.OmmTriangles.pOmmLinkage = &ommLinkDesc;
                                blasInputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_DISABLE_OMMS;
                                ommScratchBytes = needOmmScratch;
                                newOmmMatKey = computeDxrPartOmmMaterialKey(part);
                                newOmmTriCount = triCount;
                                newOmmSubdivLevel = subdivLevel;
                                buildWithOmm = true;
                            }
                        }
                        if (cc.isOmmUpgrade && !buildWithOmm)
                        {
                            // Keep the existing built non-OMM BLAS intact if OMM allocation or budget deferred upgrade.
                            continue;
                        }
#endif

                        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
                        dev5->GetRaytracingAccelerationStructurePrebuildInfo(&blasInputs, &prebuildInfo);
                        const UINT64 neededResultBytes = std::max<UINT64>(
                            256ULL, (prebuildInfo.ResultDataMaxSizeInBytes + 255ULL) & ~255ULL);
                        const UINT64 neededScratchBytes = std::max<UINT64>(
                            256ULL, (prebuildInfo.ScratchDataSizeInBytes + 255ULL) & ~255ULL);

                        // Paket L: Never stall the render thread 36-43 ms on a synchronous 16 MiB
                        // WDDM slab creation during live streaming when the async worker can hand
                        // over a ready slab in 1-2 frames. Allow sync bootstrap only when the pool
                        // has zero slabs yet (or if worker thread creation failed).
                        const bool needFreshAlloc =
                            (foundIdx == SIZE_MAX) ||
                            !(sMultiPartStaticBlasCache[foundIdx].alloc.valid() &&
                              sMultiPartStaticBlasCache[foundIdx].alloc.byteSize >= neededResultBytes &&
                              !buildWithOmm &&
                              !sMultiPartStaticBlasCache[foundIdx].hasOmm);
                        const bool allowSyncColdBlasSlab =
                            !asyncBlasPreallocAvailable ||
                            (sStaticBlasSlabPool.slabs.empty() && coldBuildsScheduled == 0u);
                        if (needFreshAlloc &&
                            !allowSyncColdBlasSlab &&
                            neededResultBytes <= DxrBlasSlabPool::kDedicatedThresholdBytes &&
                            !sStaticBlasSlabPool.hasRoomOrReadySpare(dev5, neededResultBytes))
                        {
                            if (newOmmAlloc.valid())
                            {
                                (void)sStaticOmmSlabPool.freeAllocation(
                                    newOmmAlloc, 0u, false, completedBridgeFence,
                                    devicePtr, queuePtr,
                                    mainFencePtr, mainFenceEvent, mainFenceValue,
                                    presentFencePtr, presentFenceEvent, presentFenceValue,
                                    presentCount, "dxr-multipart-omm-defer-slab", 0u);
                            }
                            dxrBlasSlabPrealloc().requestSpare(dev5, 1u);
                            break;
                        }

                        if (foundIdx != SIZE_MAX)
                        {
                            auto& entry = sMultiPartStaticBlasCache[foundIdx];
                            if (entry.alloc.valid() && entry.alloc.byteSize >= neededResultBytes && !buildWithOmm && !entry.hasOmm)
                            {
                                entry.scratchCap = std::max(entry.scratchCap, neededScratchBytes);
                                entry.usedThisFrame = true;
                                entry.lastUsedFrame = sStaticBlasFrameSerial;
                                entry.arenaGen = curStaticArenaGen;
                                if (!entry.built)
                                {
                                    entry.builtDxrFrame = 0u;
                                    entry.compactionState = StaticBlasCompactionState::None;
                                    entry.compactedSizeBytes = 0u;
                                    ++coldBuildsScheduled;
                                    coldTrisScheduled += part.range.indexCount / 3u;
                                    outAnyNeedsBuild = true;
                                    outMaxScratchBytes = std::max(outMaxScratchBytes, entry.scratchCap);
                                }
                                sChosenCacheIdx[cc.partIdx] = foundIdx;
                                continue;
                            }
                            if (entry.ommAlloc.valid())
                            {
                                (void)sStaticOmmSlabPool.freeAllocation(
                                    entry.ommAlloc, entry.lastSubmittedFence, entry.ommBuilt, completedBridgeFence,
                                    devicePtr, queuePtr,
                                    mainFencePtr, mainFenceEvent, mainFenceValue,
                                    presentFencePtr, presentFenceEvent, presentFenceValue,
                                    presentCount, "dxr-multipart-omm-grow", entry.lastAsyncDxrFence);
                                entry.hasOmm = false;
                                entry.ommBuilt = false;
                                entry.ommScratchCap = 0u;
                                entry.ommMaterialKey = 0u;
                                entry.ommTriCount = 0u;
                            }
                            if (entry.alloc.valid())
                            {
                                if (!sStaticBlasSlabPool.freeAllocation(
                                        entry.alloc, entry.lastSubmittedFence, entry.built, completedBridgeFence,
                                        devicePtr, queuePtr,
                                        mainFencePtr, mainFenceEvent, mainFenceValue,
                                        presentFencePtr, presentFenceEvent, presentFenceValue,
                                        presentCount, "dxr-multipart-blas-grow", entry.lastAsyncDxrFence))
                                {
                                    if (newOmmAlloc.valid())
                                    {
                                        (void)sStaticOmmSlabPool.freeAllocation(
                                            newOmmAlloc, 0u, false, completedBridgeFence,
                                            devicePtr, queuePtr,
                                            mainFencePtr, mainFenceEvent, mainFenceValue,
                                            presentFencePtr, presentFenceEvent, presentFenceValue,
                                            presentCount, "dxr-multipart-omm-abort", 0u);
                                    }
                                    ok = false;
                                    break;
                                }
                                entry.lastSubmittedFence = 0u;
                                entry.lastAsyncDxrFence = 0u;
                                entry.builtDxrFrame = 0u;
                                entry.compactionState = StaticBlasCompactionState::None;
                                entry.compactedSizeBytes = 0u;
                                entry.built = false;
                            }
                        }

                        const bool allowSyncBlasSlab =
                            !asyncBlasPreallocAvailable ||
                            (sStaticBlasSlabPool.slabs.empty() && coldBuildsScheduled == 0u);
                        DxrBlasAllocation newAlloc{};
                        if (!sStaticBlasSlabPool.allocate(dev5, neededResultBytes, newAlloc, allowSyncBlasSlab))
                        {
                            if (newOmmAlloc.valid())
                            {
                                (void)sStaticOmmSlabPool.freeAllocation(
                                    newOmmAlloc, 0u, false, completedBridgeFence,
                                    devicePtr, queuePtr,
                                    mainFencePtr, mainFenceEvent, mainFenceValue,
                                    presentFencePtr, presentFenceEvent, presentFenceValue,
                                    presentCount, "dxr-multipart-omm-blas-oom", 0u);
                            }
                            if (!allowSyncBlasSlab)
                            {
                                // Background worker is allocating the next 16 MiB slab off-thread;
                                // defer remaining cold builds to next frame instead of stalling 40-60 ms.
                                break;
                            }
                            ok = false;
                            break;
                        }
                        sMultiPartBlasCacheBytes = sStaticBlasSlabPool.totalUsedBytes() + sStaticOmmSlabPool.totalUsedBytes();

                        if (foundIdx != SIZE_MAX)
                        {
                            auto& entry = sMultiPartStaticBlasCache[foundIdx];
                            entry.key = cc.key;
                            entry.alloc = newAlloc;
                            entry.scratchCap = neededScratchBytes;
                            entry.ommAlloc = newOmmAlloc;
                            entry.ommScratchCap = ommScratchBytes;
                            entry.ommMaterialKey = newOmmMatKey;
                            entry.ommTriCount = newOmmTriCount;
                            entry.ommSubdivLevel = newOmmSubdivLevel;
                            entry.hasOmm = buildWithOmm;
                            entry.ommBuilt = false;
                            entry.lastSubmittedFence = 0u;
                            entry.lastUsedFrame = sStaticBlasFrameSerial;
                            entry.arenaGen = curStaticArenaGen;
                            entry.builtDxrFrame = 0u;
                            entry.compactionState = StaticBlasCompactionState::None;
                            entry.compactedSizeBytes = 0u;
                            entry.built = false;
                            entry.usedThisFrame = true;
                            ++sMultiPartBlasCacheMutationEpoch;
                        }
                        else
                        {
                            MultiPartStaticBlasEntry entry{};
                            entry.key = cc.key;
                            entry.alloc = newAlloc;
                            entry.scratchCap = neededScratchBytes;
                            entry.ommAlloc = newOmmAlloc;
                            entry.ommScratchCap = ommScratchBytes;
                            entry.ommMaterialKey = newOmmMatKey;
                            entry.ommTriCount = newOmmTriCount;
                            entry.ommSubdivLevel = newOmmSubdivLevel;
                            entry.hasOmm = buildWithOmm;
                            entry.ommBuilt = false;
                            entry.lastSubmittedFence = 0u;
                            entry.lastUsedFrame = sStaticBlasFrameSerial;
                            entry.arenaGen = curStaticArenaGen;
                            entry.built = false;
                            entry.usedThisFrame = true;
                            sMultiPartStaticBlasCache.push_back(entry);
                            ++sMultiPartBlasCacheMutationEpoch;
                            ++sMultiPartBlasCacheIndexEpoch;
                            foundIdx = sMultiPartStaticBlasCache.size() - 1u;
                            insertStaticHash(foundIdx, cc.key);
                            sHashBuiltIndexEpoch = sMultiPartBlasCacheIndexEpoch;
                            sHashBuiltCacheSize = sMultiPartStaticBlasCache.size();
                        }

                        ++coldBuildsScheduled;
                        if (buildWithOmm)
                        {
                            ++coldOmmBuildsScheduled;
                        }
                        coldTrisScheduled += part.range.indexCount / 3u;
                        outAnyNeedsBuild = true;
                        outMaxScratchBytes = std::max(outMaxScratchBytes, std::max(neededScratchBytes, ommScratchBytes));
                        sChosenCacheIdx[cc.partIdx] = foundIdx;
                    }
                }

                if (ok)
                {
                    outAdmittedParts.reserve(rawParts.size());
                    outCacheIndices.reserve(rawParts.size());
                    for (std::size_t pi = 0u; pi < rawParts.size(); ++pi)
                    {
                        if (sChosenCacheIdx[pi] != SIZE_MAX)
                        {
                            outAdmittedParts.push_back(rawParts[pi]);
                            outCacheIndices.push_back(sChosenCacheIdx[pi]);
                        }
                    }
                    if (outAdmittedParts.empty())
                    {
                        ok = false;
                    }
                    else if ((sStaticBlasFrameSerial % 300u) == 0u)
                    {
                        std::size_t alphaCutParts = 0u;
                        std::size_t ommEligibleParts = 0u;
                        std::size_t ommEligibleBackedParts = 0u;
                        std::size_t ommBackedParts = 0u;
                        std::size_t ommBuiltParts = 0u;
                        for (std::size_t pi = 0u; pi < outAdmittedParts.size(); ++pi)
                        {
                            const auto& part = outAdmittedParts[pi];
                            if (part.instanceMeta.uvScaleAndCutoff[2] > 0.0f &&
                                (part.instanceMeta.materialFlags & (1u << 19)) == 0u)
                            {
                                ++alphaCutParts;
                                const bool partEligible = isDxrPartEligibleForStaticOmm(part);
                                if (partEligible)
                                {
                                    ++ommEligibleParts;
                                }
                                const std::size_t ci = outCacheIndices[pi];
                                if (ci < sMultiPartStaticBlasCache.size())
                                {
                                    const auto& e = sMultiPartStaticBlasCache[ci];
                                    if (e.hasOmm && e.ommAlloc.valid())
                                    {
                                        ++ommBackedParts;
                                        if (partEligible)
                                        {
                                            ++ommEligibleBackedParts;
                                        }
                                        if (e.ommBuilt)
                                        {
                                            ++ommBuiltParts;
                                        }
                                    }
                                }
                            }
                        }
                        if (alphaCutParts > 0u || ommBackedParts > 0u)
                        {
                            firedodoPublishDxrOmmCoverageCounts(
                                static_cast<std::uint32_t>(ommEligibleBackedParts),
                                static_cast<std::uint32_t>(ommEligibleParts));
                            const double ommPoolMB =
                                static_cast<double>(sStaticOmmSlabPool.totalUsedBytes()) / (1024.0 * 1024.0);
                            LL_INFOS("Firedodo") << "[DxrOmmStats] staticParts=" << outAdmittedParts.size()
                                << " alphaCut=" << alphaCutParts
                                << " eligible=" << ommEligibleParts
                                << " hasOmm=" << ommBackedParts
                                << " builtOmm=" << ommBuiltParts
                                << " ommPoolMB=" << ommPoolMB << LL_ENDL;
                        }
                        else
                        {
                            firedodoPublishDxrOmmCoverageCounts(0u, 0u);
                        }
                    }
                }
            }
            catch (...)
            {
                ok = false;
            }
        }
    }

    if (!ok)
    {
        outAdmittedParts.clear();
        outCacheIndices.clear();
        outAnyNeedsBuild = false;
        outMaxScratchBytes = 0u;
    }
    noteTracedStaticWorldSize(rawParts.size(), outAdmittedParts.size());

    const bool shouldRunHysteresisEvict =
        ((sStaticBlasFrameSerial & 127u) == 0u) ||
        (sStaticBlasSlabPool.totalUsedBytes() >= (480ULL * 1024ULL * 1024ULL));
    if (shouldRunHysteresisEvict &&
        !evictUnusedStaticBlasEntriesWithHysteresis(
            completedBridgeFence,
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, ok ? &outCacheIndices : nullptr))
    {
        ok = false;
        outAdmittedParts.clear();
        outCacheIndices.clear();
        outAnyNeedsBuild = false;
        outMaxScratchBytes = 0u;
    }

    return ok && !outAdmittedParts.empty() && (outCacheIndices.size() == outAdmittedParts.size());
}

std::uint32_t prepareDynamicSkinnedBLASResources(
    bool dxrEnabled,
    ID3D12Device5* dev5,
    ID3D12Resource* skinnedVbRes,
    std::uint32_t skinnedVertexCount,
    ID3D12Resource* riggedIbRes,
    std::uint32_t riggedIndexCount,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount,
    std::uint32_t* outEffectiveIdxCount) noexcept
{
    (void)dxrEnabled;
    (void)dev5;
    (void)skinnedVbRes;
    (void)skinnedVertexCount;
    (void)riggedIbRes;
    (void)riggedIndexCount;
    (void)devicePtr;
    (void)queuePtr;
    (void)mainFencePtr;
    (void)mainFenceEvent;
    (void)mainFenceValue;
    (void)presentFencePtr;
    (void)presentFenceEvent;
    (void)presentFenceValue;
    (void)presentCount;
    (void)kNativeSkinnedVertexStrideBytes;
    if (outEffectiveIdxCount)
    {
        *outEffectiveIdxCount = 0u;
    }
    // Phase 15: Skip monolithic baseVertex=0 BLAS builds over skinnedCurrVertexDefault / riggedIndexDefault.
    // riggedIndexDefault holds per-submesh 0..N-1 indices without baseVertex offsets, which created corrupt
    // cross-avatar triangles, uncounted 1.5x BLAS+Scratch VRAM growth, and waitBridgeD3D12QueueForRelease() stalls.
    return 0u;
}

bool recordDynamicSkinnedBLASBuildOrUpdate(
    ID3D12GraphicsCommandList4* cmdList4,
    ID3D12Resource* skinnedVbRes,
    std::uint32_t triVertCount,
    ID3D12Resource* riggedIbRes,
    std::uint32_t effIdxCount) noexcept
{
    (void)cmdList4;
    (void)skinnedVbRes;
    (void)triVertCount;
    (void)riggedIbRes;
    (void)effIdxCount;
    return false;
}

bool prepareMultiPartDynamicSkinnedBLASResources(
    ID3D12Device5* dev5,
    ID3D12Resource* skinnedVbRes,
    ID3D12Resource* riggedIbRes,
    const std::vector<FiredodoDxrStaticPartV1>& rawParts,
    const std::vector<std::uint64_t>& sliceKeys,
    const std::vector<std::uint64_t>& poseHashes,
    const LLVector3& camPos,
    std::uint64_t completedBridgeFence,
    void* devicePtr,
    void* queuePtr,
    void* mainFencePtr,
    void* mainFenceEvent,
    U64& mainFenceValue,
    void* presentFencePtr,
    void* presentFenceEvent,
    U64& presentFenceValue,
    U64 presentCount,
    std::vector<FiredodoDxrStaticPartV1>& outAdmittedParts,
    std::vector<std::size_t>& outCacheIndices,
    std::vector<SkinnedBlasOp>& outOps,
    std::uint32_t& outRebuilt,
    std::uint32_t& outRefitted,
    std::uint32_t& outReused,
    std::uint32_t& outRetired,
    UINT64& outMaxScratchBytes,
    ID3D12Resource* dynamicVbRes,
    ID3D12Resource* dynamicIbRes) noexcept
{
    outAdmittedParts.clear();
    outCacheIndices.clear();
    outOps.clear();
    outRebuilt = 0u;
    outRefitted = 0u;
    outReused = 0u;
    outRetired = 0u;
    outMaxScratchBytes = 0u;

    ++sSkinnedBlasFrameSerial;
    sSkinnedBlasSlabPool.warmSlabsToKeep = 2u;
    sSkinnedBlasSlabPool.prefetchSpareSlabIfNeeded(dev5, DxrBlasSlabPool::kSlabBytes);
    sSkinnedBlasSlabPool.reclaimCompletedFrees(
        completedBridgeFence,
        devicePtr, queuePtr,
        mainFencePtr, mainFenceEvent, mainFenceValue,
        presentFencePtr, presentFenceEvent, presentFenceValue,
        presentCount, "dxr-skinned-blas-slab-reclaim");

    for (auto& entry : sDynamicSkinnedSliceBlasCache)
    {
        entry.usedThisFrame = false;
    }

    if (((skinnedVbRes && riggedIbRes) || (dynamicVbRes && dynamicIbRes)) && !sDynamicSkinnedSliceBlasCache.empty())
    {
        bool anyStaleBufferEntry = false;
        for (const auto& entry : sDynamicSkinnedSliceBlasCache)
        {
            if (!entry.alloc.valid() ||
                (!entry.isDynamicFlexi && skinnedVbRes && riggedIbRes &&
                 (entry.vb != skinnedVbRes || entry.ib != riggedIbRes)))
            {
                anyStaleBufferEntry = true;
                break;
            }
        }
        if (anyStaleBufferEntry)
        {
            try
            {
                std::vector<DynamicSkinnedSliceBlasEntry> activeBufEntries;
                activeBufEntries.reserve(sDynamicSkinnedSliceBlasCache.size());
                for (auto& entry : sDynamicSkinnedSliceBlasCache)
                {
                    if (!entry.alloc.valid() ||
                        (!entry.isDynamicFlexi && skinnedVbRes && riggedIbRes &&
                         (entry.vb != skinnedVbRes || entry.ib != riggedIbRes)))
                    {
                        const bool ommFreed = !entry.ommAlloc.valid() ||
                            sStaticOmmSlabPool.freeAllocation(
                                entry.ommAlloc, entry.lastSubmittedFence, entry.ommBuilt, completedBridgeFence,
                                devicePtr, queuePtr,
                                mainFencePtr, mainFenceEvent, mainFenceValue,
                                presentFencePtr, presentFenceEvent, presentFenceValue,
                                presentCount, "dxr-skinned-omm-buffer-swap-evict", entry.lastAsyncDxrFence);
                        if (ommFreed)
                        {
                            entry.ommAlloc = {};
                            entry.ommScratchCap = 0u;
                            entry.ommMaterialKey = 0u;
                            entry.ommTriCount = 0u;
                            entry.hasOmm = false;
                            entry.ommBuilt = false;
                        }
                        const bool blasFreed = !entry.alloc.valid() ||
                            sSkinnedBlasSlabPool.freeAllocation(
                                entry.alloc, entry.lastSubmittedFence, entry.built, completedBridgeFence,
                                devicePtr, queuePtr,
                                mainFencePtr, mainFenceEvent, mainFenceValue,
                                presentFencePtr, presentFenceEvent, presentFenceValue,
                                presentCount, "dxr-skinned-blas-buffer-swap-evict", entry.lastAsyncDxrFence);
                        if (ommFreed && blasFreed)
                        {
                            ++outRetired;
                            continue;
                        }
                    }
                    activeBufEntries.push_back(entry);
                }
                sDynamicSkinnedSliceBlasCache.swap(activeBufEntries);
                sSkinnedBlasSlabPool.reclaimCompletedFrees(
                    completedBridgeFence,
                    devicePtr, queuePtr,
                    mainFencePtr, mainFenceEvent, mainFenceValue,
                    presentFencePtr, presentFenceEvent, presentFenceValue,
                    presentCount, "dxr-skinned-blas-buffer-swap-reclaim");
                sDynamicSkinnedSliceBlasBytes = sSkinnedBlasSlabPool.totalUsedBytes();
            }
            catch (...)
            {
            }
        }
    }

    const bool hasSkinnedPair = (skinnedVbRes != nullptr && riggedIbRes != nullptr);
    const bool hasDynamicPair = (dynamicVbRes != nullptr && dynamicIbRes != nullptr);
    bool ok = true;
    if (dev5 && (hasSkinnedPair || hasDynamicPair) && !rawParts.empty() &&
        sliceKeys.size() == rawParts.size() && poseHashes.size() == rawParts.size())
    {
        std::uint64_t maxSkinnedVerts = 0u;
        std::uint64_t maxSkinnedIndices = 0u;
        if (hasSkinnedPair)
        {
            const D3D12_RESOURCE_DESC vbDesc = skinnedVbRes->GetDesc();
            const D3D12_RESOURCE_DESC ibDesc = riggedIbRes->GetDesc();
            if (vbDesc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER &&
                ibDesc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
            {
                maxSkinnedVerts = vbDesc.Width / kNativeSkinnedVertexStrideBytes;
                maxSkinnedIndices = ibDesc.Width / sizeof(std::uint32_t);
            }
        }
        std::uint64_t maxDynVerts = 0u;
        std::uint64_t maxDynIndices = 0u;
        if (hasDynamicPair)
        {
            const D3D12_RESOURCE_DESC dVbDesc = dynamicVbRes->GetDesc();
            const D3D12_RESOURCE_DESC dIbDesc = dynamicIbRes->GetDesc();
            if (dVbDesc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER &&
                dIbDesc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
            {
                maxDynVerts = dVbDesc.Width / kNativeSkinnedVertexStrideBytes;
                maxDynIndices = dIbDesc.Width / sizeof(std::uint32_t);
            }
        }
        if ((maxSkinnedVerts == 0u || maxSkinnedIndices == 0u) &&
            (maxDynVerts == 0u || maxDynIndices == 0u))
        {
            ok = false;
        }
        else
        {
            try
            {
                // R79b + R107 + Wildfire R156 (PT Steg 5): Scale skinned BLAS refits smoothly to
                // match tier-budgeted skinned caps (up to 256 parts) within the 128 MB VRAM soft cap.
                constexpr std::size_t kAlwaysRefitNearestSkinnedParts = 64u;
                constexpr std::uint32_t kMaxExtraCrowdRefitsPerFrame = 96u;
                constexpr std::size_t kFullRateExtraSkinnedPartsEnd = 192u;
                constexpr std::uint32_t kMaxColdSkinnedBlasBuildsPerFrame = 32u;
                std::uint32_t extraCrowdRefitsUsed = 0u;

                auto hashSkinnedKey = [](
                    ID3D12Resource* vb,
                    ID3D12Resource* ib,
                    std::uint64_t sliceKey,
                    std::uint32_t firstIndex,
                    std::uint32_t indexCount,
                    std::uint32_t baseVertex,
                    std::uint32_t vertexCount) noexcept -> std::size_t {
                    auto mix = [](std::uint64_t h, std::uint64_t v) noexcept -> std::uint64_t {
                        h ^= v + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u);
                        return h;
                    };
                    std::uint64_t h = 0xCBF29CE484222325ULL;
                    h = mix(h, reinterpret_cast<std::uintptr_t>(vb));
                    h = mix(h, reinterpret_cast<std::uintptr_t>(ib));
                    h = mix(h, sliceKey);
                    h = mix(h, (static_cast<std::uint64_t>(firstIndex) << 32u) | indexCount);
                    h = mix(h, (static_cast<std::uint64_t>(baseVertex) << 32u) | vertexCount);
                    return static_cast<std::size_t>(h ^ (h >> 33u));
                };

                const std::size_t neededSkinnedEntries =
                    sDynamicSkinnedSliceBlasCache.size() +
                    std::min<std::size_t>(rawParts.size(), kMaxColdSkinnedBlasBuildsPerFrame) + 16u;
                std::size_t skinnedHashCap = 64u;
                while (skinnedHashCap < neededSkinnedEntries * 2u + 16u)
                {
                    skinnedHashCap <<= 1u;
                }
                static thread_local std::vector<std::size_t> sSkinnedBlasHashTable;
                sSkinnedBlasHashTable.assign(skinnedHashCap, SIZE_MAX);
                const std::size_t skinnedHashMask = skinnedHashCap - 1u;
                auto insertSkinnedHash = [&](std::size_t cacheIdx, const DynamicSkinnedSliceBlasEntry& e) noexcept {
                    std::size_t slot = hashSkinnedKey(
                        e.isDynamicFlexi ? nullptr : e.vb,
                        e.isDynamicFlexi ? nullptr : e.ib,
                        e.sliceKey,
                        e.isDynamicFlexi ? 0u : e.firstIndex,
                        e.indexCount,
                        e.isDynamicFlexi ? 0u : e.baseVertex,
                        e.vertexCount) & skinnedHashMask;
                    while (sSkinnedBlasHashTable[slot] != SIZE_MAX)
                    {
                        slot = (slot + 1u) & skinnedHashMask;
                    }
                    sSkinnedBlasHashTable[slot] = cacheIdx;
                };
                auto findUnusedSkinnedHash = [&](
                    bool isDynFlexi,
                    std::uint64_t sKey,
                    std::uint32_t firstIndex,
                    std::uint32_t indexCount,
                    std::uint32_t baseV,
                    std::uint32_t vertexCount) noexcept -> std::size_t {
                    std::size_t slot = hashSkinnedKey(
                        isDynFlexi ? nullptr : skinnedVbRes,
                        isDynFlexi ? nullptr : riggedIbRes,
                        sKey,
                        isDynFlexi ? 0u : firstIndex,
                        indexCount,
                        isDynFlexi ? 0u : baseV,
                        vertexCount) & skinnedHashMask;
                    while (sSkinnedBlasHashTable[slot] != SIZE_MAX)
                    {
                        const std::size_t ci = sSkinnedBlasHashTable[slot];
                        const auto& e = sDynamicSkinnedSliceBlasCache[ci];
                        if (!e.usedThisFrame &&
                            e.isDynamicFlexi == isDynFlexi &&
                            e.sliceKey == sKey &&
                            e.indexCount == indexCount &&
                            e.vertexCount == vertexCount &&
                            (isDynFlexi ||
                             (e.vb == skinnedVbRes &&
                              e.ib == riggedIbRes &&
                              e.firstIndex == firstIndex &&
                              e.baseVertex == baseV)))
                        {
                            return ci;
                        }
                        slot = (slot + 1u) & skinnedHashMask;
                    }
                    return SIZE_MAX;
                };
                for (std::size_t ci = 0u; ci < sDynamicSkinnedSliceBlasCache.size(); ++ci)
                {
                    insertSkinnedHash(ci, sDynamicSkinnedSliceBlasCache[ci]);
                }

                constexpr U32 kMaxSkinnedRefitsBeforeRebuild = 64u;
                constexpr std::uint32_t kMaxRollingSkinnedRebuildsPerFrame = 2u;
                constexpr float kSkinnedAabbGrowthRebuildRatio = 2.0f;

                struct RollingSkinnedRebuildCandidate
                {
                    std::size_t cacheIdx = 0u;
                    std::size_t partIdx = 0u;
                    std::uint64_t pHash = 1ull;
                    U32 refitCount = 0u;
                    float curExtent = 0.0f;
                    bool extentGrew2x = false;
                };
                std::vector<RollingSkinnedRebuildCandidate> rollingRebuildCandidates;

                std::vector<std::size_t> chosenCacheIdx(rawParts.size(), SIZE_MAX);
                std::vector<SkinnedBlasOp> chosenOps(rawParts.size(), SkinnedBlasOp::None);

                auto recordBuiltEntryReuseOrRefit = [&](
                    std::size_t cacheIdx,
                    std::size_t partIdx,
                    std::uint64_t pHash,
                    float curExtent) noexcept {
                    auto& cachedEntry = sDynamicSkinnedSliceBlasCache[cacheIdx];
                    cachedEntry.usedThisFrame = true;
                    cachedEntry.lastUsedFrame = sSkinnedBlasFrameSerial;
                    chosenCacheIdx[partIdx] = cacheIdx;
                    if (cachedEntry.initialAabbExtent <= 1e-4f && curExtent > 1e-4f)
                    {
                        cachedEntry.initialAabbExtent = curExtent;
                    }
                    const bool extentGrew2x =
                        (cachedEntry.initialAabbExtent > 1e-3f) &&
                        (curExtent > cachedEntry.initialAabbExtent * kSkinnedAabbGrowthRebuildRatio);
                    const bool hitRefitCap = (cachedEntry.refitCount >= kMaxSkinnedRefitsBeforeRebuild);
                    if (cachedEntry.poseHash == pHash && !hitRefitCap && !extentGrew2x)
                    {
                        chosenOps[partIdx] = SkinnedBlasOp::None;
                        ++outReused;
                        return;
                    }
                    // Update every changed skinned part on the same frame via PERFORM_UPDATE refit
                    // (no crowd staggering, preventing body/clothes desync in mirrors), while rolling
                    // full rebuilds handle refitCap (64) and >2x AABB growth.
                    if (hitRefitCap || extentGrew2x)
                    {
                        rollingRebuildCandidates.push_back(RollingSkinnedRebuildCandidate{
                            cacheIdx, partIdx, pHash, cachedEntry.refitCount, curExtent, extentGrew2x });
                        outMaxScratchBytes = std::max(outMaxScratchBytes, cachedEntry.scratchCap);
                        return;
                    }
                    cachedEntry.pendingPoseHash = pHash;
                    cachedEntry.lastRefitFrame = sSkinnedBlasFrameSerial;
                    ++cachedEntry.refitCount;
                    cachedEntry.prevAabbExtent = curExtent;
                    outMaxScratchBytes = std::max(outMaxScratchBytes, cachedEntry.scratchCap);
                    chosenOps[partIdx] = SkinnedBlasOp::Refit;
                    ++outRefitted;
                };

                struct ColdSkinnedCandidate
                {
                    std::size_t partIdx = 0u;
                    std::size_t upgradeCacheIdx = SIZE_MAX;
                    float distSq = 0.0f;
                    float curExtent = 0.0f;
                    std::uint32_t baseV = 0u;
                    std::uint64_t sKey = 0u;
                    std::uint64_t pHash = 1ull;
                    bool isOmmUpgrade = false;
                };
                std::vector<ColdSkinnedCandidate> coldCandidates;
                const bool ommEnabledThisFrame = firedodoQueryDirectNativeDxrOpacityMicromapsEnabled();

                for (std::size_t pi = 0u; pi < rawParts.size(); ++pi)
                {
                    const auto& part = rawParts[pi];
                    const bool isDynFlexi = (part.instanceMeta.vbArenaKind == 3u);
                    const std::uint64_t partMaxV = isDynFlexi ? maxDynVerts : maxSkinnedVerts;
                    const std::uint64_t partMaxI = isDynFlexi ? maxDynIndices : maxSkinnedIndices;
                    if (!firedodo_dxr_static::boundedRange(part.range, partMaxV, partMaxI))
                    {
                        if (isDynFlexi)
                        {
                            continue;
                        }
                        ok = false;
                        break;
                    }
                    const std::uint32_t baseV = static_cast<std::uint32_t>(std::max<std::int32_t>(0, part.range.baseVertex));
                    const std::uint64_t sKey = sliceKeys[pi];
                    const std::uint64_t pHash = (poseHashes[pi] != 0u) ? poseHashes[pi] : 1ull;
                    const float curExtent = extractSkinnedPartAabbExtent(part);

                    const std::size_t foundIdx = findUnusedSkinnedHash(
                        isDynFlexi, sKey, part.range.firstIndex, part.range.indexCount, baseV, part.range.vertexCount);
                    if (foundIdx != SIZE_MAX)
                    {
                        auto& cachedEntry = sDynamicSkinnedSliceBlasCache[foundIdx];
                        if (cachedEntry.alloc.valid() && cachedEntry.built)
                        {
                            if (isDynFlexi)
                            {
                                cachedEntry.vb = dynamicVbRes;
                                cachedEntry.ib = dynamicIbRes;
                                cachedEntry.firstIndex = part.range.firstIndex;
                                cachedEntry.baseVertex = baseV;
                            }
                            recordBuiltEntryReuseOrRefit(foundIdx, pi, pHash, curExtent);
                            // Fas 3 S3: Lazily upgrade alpha-cutout skinned hair/clothing slices to DXR 1.2 OMM
                            // (or re-bake when texture mip/material generation changes), keeping the existing
                            // BLAS active until the upgrade completes.
                            if (!isDynFlexi && ommEnabledThisFrame && isDxrPartEligibleForStaticOmm(part))
                            {
                                const std::uint64_t wantMatKey = computeDxrPartOmmMaterialKey(part);
                                if (!cachedEntry.hasOmm ||
                                    (cachedEntry.ommBuilt && cachedEntry.ommMaterialKey != wantMatKey))
                                {
                                    ColdSkinnedCandidate up{};
                                    up.partIdx = pi;
                                    up.upgradeCacheIdx = foundIdx;
                                    up.distSq = extractStaticPartCamDistSq(part, camPos.mV[0], camPos.mV[1], camPos.mV[2]);
                                    up.curExtent = curExtent;
                                    up.baseV = baseV;
                                    up.sKey = sKey;
                                    up.pHash = pHash;
                                    up.isOmmUpgrade = true;
                                    coldCandidates.push_back(up);
                                }
                            }
                            continue;
                        }
                    }

                    ColdSkinnedCandidate cc{};
                    cc.partIdx = pi;
                    cc.distSq = extractStaticPartCamDistSq(part, camPos.mV[0], camPos.mV[1], camPos.mV[2]);
                    cc.curExtent = curExtent;
                    cc.baseV = baseV;
                    cc.sKey = sKey;
                    cc.pHash = pHash;
                    coldCandidates.push_back(cc);
                }

                if (ok && !coldCandidates.empty())
                {
                    std::sort(
                        coldCandidates.begin(),
                        coldCandidates.end(),
                        [](const ColdSkinnedCandidate& a, const ColdSkinnedCandidate& b) noexcept {
                            if (a.distSq != b.distSq)
                            {
                                return a.distSq < b.distSq;
                            }
                            return a.partIdx < b.partIdx;
                        });

                    std::uint32_t coldBuildsScheduled = 0u;
                    std::uint32_t coldOmmBuildsScheduled = 0u;
                    const std::uint64_t startSkinnedCreates =
                        sSkinnedBlasSlabPool.createdResourceCount + sStaticOmmSlabPool.createdResourceCount;
                    const auto coldSkinnedStart = std::chrono::steady_clock::now();
                    constexpr std::int64_t kColdSkinnedBlasBudgetUs = 2000;
                    constexpr std::uint32_t kMaxColdSkinnedOmmBuildsPerFrame = 8u;
                    constexpr UINT64 kSkinnedOmmSoftCapBytes = 96ULL * 1024ULL * 1024ULL;
                    for (const ColdSkinnedCandidate& cc : coldCandidates)
                    {
                        if (coldBuildsScheduled >= kMaxColdSkinnedBlasBuildsPerFrame)
                        {
                            break;
                        }
                        if (coldBuildsScheduled >= 1u)
                        {
                            if ((sSkinnedBlasSlabPool.createdResourceCount + sStaticOmmSlabPool.createdResourceCount) > startSkinnedCreates)
                            {
                                break;
                            }
                            const auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - coldSkinnedStart).count();
                            if (elapsedUs >= kColdSkinnedBlasBudgetUs)
                            {
                                break;
                            }
                        }

                        const auto& part = rawParts[cc.partIdx];
                        const bool isDynFlexi = (part.instanceMeta.vbArenaKind == 3u);
                        ID3D12Resource* const partVbRes = isDynFlexi ? dynamicVbRes : skinnedVbRes;
                        ID3D12Resource* const partIbRes = isDynFlexi ? dynamicIbRes : riggedIbRes;
                        if (!partVbRes || !partIbRes)
                        {
                            continue;
                        }
                        std::size_t foundIdx = cc.isOmmUpgrade
                            ? cc.upgradeCacheIdx
                            : findUnusedSkinnedHash(
                                isDynFlexi, cc.sKey, part.range.firstIndex, part.range.indexCount, cc.baseV, part.range.vertexCount);

                        auto geomDesc = describeDxrTrianglesWithStride(
                            *partVbRes, *partIbRes, kNativeSkinnedVertexStrideBytes, part.range);
                        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = {};
                        blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
                        blasInputs.Flags =
                            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;

                        DxrBlasAllocation newOmmAlloc{};
                        UINT64 ommScratchBytes = 0u;
                        std::uint64_t newOmmMatKey = 0u;
                        std::uint32_t newOmmTriCount = 0u;
                        std::uint8_t newOmmSubdivLevel = 3u;
                        bool buildWithOmm = false;
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
                        D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC ommBaseTriDesc = geomDesc.Triangles;
                        D3D12_RAYTRACING_GEOMETRY_OMM_LINKAGE_DESC ommLinkDesc = {};
                        if (!isDynFlexi &&
                            ommEnabledThisFrame &&
                            coldOmmBuildsScheduled < kMaxColdSkinnedOmmBuildsPerFrame &&
                            sStaticOmmSlabPool.totalUsedBytes() < kSkinnedOmmSoftCapBytes &&
                            isDxrPartEligibleForStaticOmm(part))
                        {
                            const std::uint32_t triCount = part.range.indexCount / 3u;
                            const std::uint8_t subdivLevel = (triCount <= 4096u) ? 3u : 2u;
                            D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY hist = {};
                            hist.Count = triCount;
                            hist.SubdivisionLevel = subdivLevel;
                            hist.Format = D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_4_STATE;
                            D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC ommArrDesc = {};
                            ommArrDesc.NumOmmHistogramEntries = 1u;
                            ommArrDesc.pOmmHistogram = &hist;
                            // Non-null aligned dummy addresses satisfy D3D12 prebuild validation (error 1298);
                            // GetRaytracingAccelerationStructurePrebuildInfo never dereferences them.
                            ommArrDesc.InputBuffer = 256ULL;
                            ommArrDesc.PerOmmDescs.StartAddress = 256ULL;
                            ommArrDesc.PerOmmDescs.StrideInBytes = 8ULL;
                            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS ommPreIn = {};
                            ommPreIn.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_OPACITY_MICROMAP_ARRAY;
                            ommPreIn.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
                            ommPreIn.NumDescs = 1u;
                            ommPreIn.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
                            ommPreIn.pOpacityMicromapArrayDesc = &ommArrDesc;
                            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO ommPre = {};
                            dev5->GetRaytracingAccelerationStructurePrebuildInfo(&ommPreIn, &ommPre);
                            const UINT64 needOmmResult = std::max<UINT64>(
                                256ULL, (ommPre.ResultDataMaxSizeInBytes + 255ULL) & ~255ULL);
                            const UINT64 needOmmScratch = std::max<UINT64>(
                                256ULL, (ommPre.ScratchDataSizeInBytes + 255ULL) & ~255ULL);
                            if (ommPre.ResultDataMaxSizeInBytes > 0u &&
                                (sStaticOmmSlabPool.totalUsedBytes() + needOmmResult <= kSkinnedOmmSoftCapBytes) &&
                                sStaticOmmSlabPool.allocate(dev5, needOmmResult, newOmmAlloc, true))
                            {
                                ommLinkDesc.OpacityMicromapIndexBuffer = { 0ULL, 0ULL };
                                ommLinkDesc.OpacityMicromapIndexFormat = DXGI_FORMAT_UNKNOWN;
                                ommLinkDesc.OpacityMicromapBaseLocation = 0u;
                                ommLinkDesc.OpacityMicromapArray = newOmmAlloc.gpuVa;
                                geomDesc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES;
                                geomDesc.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION;
                                geomDesc.OmmTriangles.pTriangles = &ommBaseTriDesc;
                                geomDesc.OmmTriangles.pOmmLinkage = &ommLinkDesc;
                                blasInputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_DISABLE_OMMS;
                                ommScratchBytes = needOmmScratch;
                                newOmmMatKey = computeDxrPartOmmMaterialKey(part);
                                newOmmTriCount = triCount;
                                newOmmSubdivLevel = subdivLevel;
                                buildWithOmm = true;
                            }
                        }
                        if (cc.isOmmUpgrade && !buildWithOmm)
                        {
                            continue;
                        }
#endif
                        blasInputs.NumDescs = 1u;
                        blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
                        blasInputs.pGeometryDescs = &geomDesc;

                        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
                        dev5->GetRaytracingAccelerationStructurePrebuildInfo(&blasInputs, &prebuildInfo);
                        const UINT64 neededResultBytes = std::max<UINT64>(
                            256ULL, (prebuildInfo.ResultDataMaxSizeInBytes + 255ULL) & ~255ULL);
                        const UINT64 neededScratchBytes = std::max<UINT64>(
                            256ULL,
                            ((std::max(prebuildInfo.ScratchDataSizeInBytes, prebuildInfo.UpdateScratchDataSizeInBytes)) + 255ULL) & ~255ULL);

                        if (foundIdx != SIZE_MAX && !cc.isOmmUpgrade)
                        {
                            auto& entry = sDynamicSkinnedSliceBlasCache[foundIdx];
                            if (entry.alloc.valid() && entry.alloc.byteSize >= neededResultBytes && entry.built && !buildWithOmm && !entry.hasOmm)
                            {
                                entry.scratchCap = std::max(entry.scratchCap, neededScratchBytes);
                                recordBuiltEntryReuseOrRefit(foundIdx, cc.partIdx, cc.pHash, cc.curExtent);
                                continue;
                            }
                            if (entry.alloc.valid() && entry.alloc.byteSize >= neededResultBytes && !buildWithOmm && !entry.hasOmm)
                            {
                                entry.pendingPoseHash = cc.pHash;
                                entry.scratchCap = std::max(entry.scratchCap, neededScratchBytes);
                                entry.lastRefitFrame = sSkinnedBlasFrameSerial;
                                entry.lastUsedFrame = sSkinnedBlasFrameSerial;
                                entry.refitCount = 0u;
                                entry.initialAabbExtent = cc.curExtent;
                                entry.prevAabbExtent = cc.curExtent;
                                entry.usedThisFrame = true;
                                outMaxScratchBytes = std::max(outMaxScratchBytes, entry.scratchCap);
                                chosenCacheIdx[cc.partIdx] = foundIdx;
                                chosenOps[cc.partIdx] = SkinnedBlasOp::Build;
                                ++coldBuildsScheduled;
                                ++outRebuilt;
                                continue;
                            }
                        }

                        DxrBlasAllocation newAlloc{};
                        if (!sSkinnedBlasSlabPool.allocate(dev5, neededResultBytes, newAlloc))
                        {
                            if (newOmmAlloc.valid())
                            {
                                (void)sStaticOmmSlabPool.freeAllocation(
                                    newOmmAlloc, 0u, false, completedBridgeFence,
                                    devicePtr, queuePtr,
                                    mainFencePtr, mainFenceEvent, mainFenceValue,
                                    presentFencePtr, presentFenceEvent, presentFenceValue,
                                    presentCount, "dxr-skinned-omm-blas-oom", 0u);
                            }
                            if (cc.isOmmUpgrade)
                            {
                                continue;
                            }
                            ok = false;
                            break;
                        }
                        if (foundIdx != SIZE_MAX)
                        {
                            auto& oldEntry = sDynamicSkinnedSliceBlasCache[foundIdx];
                            if (oldEntry.alloc.valid())
                            {
                                (void)sSkinnedBlasSlabPool.freeAllocation(
                                    oldEntry.alloc, oldEntry.lastSubmittedFence, oldEntry.built, completedBridgeFence,
                                    devicePtr, queuePtr,
                                    mainFencePtr, mainFenceEvent, mainFenceValue,
                                    presentFencePtr, presentFenceEvent, presentFenceValue,
                                    presentCount, cc.isOmmUpgrade ? "dxr-skinned-omm-upgrade" : "dxr-skinned-blas-grow",
                                    oldEntry.lastAsyncDxrFence);
                            }
                            if (oldEntry.ommAlloc.valid())
                            {
                                (void)sStaticOmmSlabPool.freeAllocation(
                                    oldEntry.ommAlloc, oldEntry.lastSubmittedFence, oldEntry.ommBuilt, completedBridgeFence,
                                    devicePtr, queuePtr,
                                    mainFencePtr, mainFenceEvent, mainFenceValue,
                                    presentFencePtr, presentFenceEvent, presentFenceValue,
                                    presentCount, "dxr-skinned-omm-replace", oldEntry.lastAsyncDxrFence);
                            }
                        }
                        sDynamicSkinnedSliceBlasBytes = sSkinnedBlasSlabPool.totalUsedBytes();
                        outMaxScratchBytes = std::max(outMaxScratchBytes, std::max(neededScratchBytes, ommScratchBytes));

                        if (foundIdx != SIZE_MAX)
                        {
                            auto& entry = sDynamicSkinnedSliceBlasCache[foundIdx];
                            entry.poseHash = 0u;
                            entry.pendingPoseHash = cc.pHash;
                            entry.alloc = newAlloc;
                            entry.scratchCap = neededScratchBytes;
                            entry.ommAlloc = newOmmAlloc;
                            entry.ommScratchCap = ommScratchBytes;
                            entry.ommMaterialKey = newOmmMatKey;
                            entry.ommTriCount = newOmmTriCount;
                            entry.ommSubdivLevel = newOmmSubdivLevel;
                            entry.hasOmm = buildWithOmm;
                            entry.ommBuilt = false;
                            entry.lastSubmittedFence = 0u;
                            entry.lastAsyncDxrFence = 0u;
                            entry.lastRefitFrame = sSkinnedBlasFrameSerial;
                            entry.lastUsedFrame = sSkinnedBlasFrameSerial;
                            entry.refitCount = 0u;
                            entry.initialAabbExtent = cc.curExtent;
                            entry.prevAabbExtent = cc.curExtent;
                            entry.built = false;
                            entry.usedThisFrame = true;
                        }
                        else
                        {
                            DynamicSkinnedSliceBlasEntry entry{};
                            entry.vb = partVbRes;
                            entry.ib = partIbRes;
                            entry.isDynamicFlexi = isDynFlexi;
                            entry.sliceKey = cc.sKey;
                            entry.firstIndex = part.range.firstIndex;
                            entry.indexCount = part.range.indexCount;
                            entry.baseVertex = cc.baseV;
                            entry.vertexCount = part.range.vertexCount;
                            entry.poseHash = 0u;
                            entry.pendingPoseHash = cc.pHash;
                            entry.alloc = newAlloc;
                            entry.scratchCap = neededScratchBytes;
                            entry.ommAlloc = newOmmAlloc;
                            entry.ommScratchCap = ommScratchBytes;
                            entry.ommMaterialKey = newOmmMatKey;
                            entry.ommTriCount = newOmmTriCount;
                            entry.ommSubdivLevel = newOmmSubdivLevel;
                            entry.hasOmm = buildWithOmm;
                            entry.ommBuilt = false;
                            entry.lastSubmittedFence = 0u;
                            entry.lastRefitFrame = sSkinnedBlasFrameSerial;
                            entry.lastUsedFrame = sSkinnedBlasFrameSerial;
                            entry.refitCount = 0u;
                            entry.initialAabbExtent = cc.curExtent;
                            entry.prevAabbExtent = cc.curExtent;
                            entry.built = false;
                            entry.usedThisFrame = true;
                            sDynamicSkinnedSliceBlasCache.push_back(entry);
                            foundIdx = sDynamicSkinnedSliceBlasCache.size() - 1u;
                            insertSkinnedHash(foundIdx, entry);
                        }
                        chosenCacheIdx[cc.partIdx] = foundIdx;
                        chosenOps[cc.partIdx] = SkinnedBlasOp::Build;
                        ++coldBuildsScheduled;
                        if (buildWithOmm)
                        {
                            ++coldOmmBuildsScheduled;
                        }
                        ++outRebuilt;
                    }
                }

                if (ok && !rollingRebuildCandidates.empty())
                {
                    std::sort(
                        rollingRebuildCandidates.begin(),
                        rollingRebuildCandidates.end(),
                        [](const RollingSkinnedRebuildCandidate& a, const RollingSkinnedRebuildCandidate& b) noexcept {
                            if (a.refitCount != b.refitCount)
                            {
                                return a.refitCount > b.refitCount;
                            }
                            if (a.extentGrew2x != b.extentGrew2x)
                            {
                                return a.extentGrew2x && !b.extentGrew2x;
                            }
                            return a.partIdx < b.partIdx;
                        });

                    std::uint32_t rollingRebuildsUsed = 0u;
                    for (const auto& rc : rollingRebuildCandidates)
                    {
                        auto& entry = sDynamicSkinnedSliceBlasCache[rc.cacheIdx];
                        // A cold/OMM-upgrade entry in coldCandidates may have already replaced entry.alloc,
                        // cleared entry.built, and scheduled SkinnedBlasOp::Build; never overwrite it with
                        // PERFORM_UPDATE refit against uninitialized BLAS memory (causes SM MMU fault / TDR).
                        if (!entry.built || !entry.alloc.valid() || chosenOps[rc.partIdx] == SkinnedBlasOp::Build)
                        {
                            continue;
                        }
                        entry.pendingPoseHash = rc.pHash;
                        entry.lastRefitFrame = sSkinnedBlasFrameSerial;
                        entry.prevAabbExtent = rc.curExtent;
                        if (rollingRebuildsUsed < kMaxRollingSkinnedRebuildsPerFrame)
                        {
                            entry.refitCount = 0u;
                            entry.initialAabbExtent = rc.curExtent;
                            chosenOps[rc.partIdx] = SkinnedBlasOp::Build;
                            ++rollingRebuildsUsed;
                            ++outRebuilt;
                        }
                        else
                        {
                            ++entry.refitCount;
                            chosenOps[rc.partIdx] = SkinnedBlasOp::Refit;
                            ++outRefitted;
                        }
                    }
                }

                if (ok)
                {
                    outAdmittedParts.reserve(rawParts.size());
                    outCacheIndices.reserve(rawParts.size());
                    outOps.reserve(rawParts.size());
                    for (std::size_t pi = 0u; pi < rawParts.size(); ++pi)
                    {
                        if (chosenCacheIdx[pi] != SIZE_MAX)
                        {
                            outAdmittedParts.push_back(rawParts[pi]);
                            outCacheIndices.push_back(chosenCacheIdx[pi]);
                            outOps.push_back(chosenOps[pi]);
                        }
                    }
                    if (outAdmittedParts.empty())
                    {
                        ok = false;
                    }
                    else if ((sSkinnedBlasFrameSerial % 300u) == 0u)
                    {
                        std::size_t skAlphaCut = 0u;
                        std::size_t skEligible = 0u;
                        std::size_t skHasOmm = 0u;
                        std::size_t skBuiltOmm = 0u;
                        for (std::size_t pi = 0u; pi < outAdmittedParts.size(); ++pi)
                        {
                            const auto& part = outAdmittedParts[pi];
                            if (part.instanceMeta.uvScaleAndCutoff[2] > 0.0f &&
                                (part.instanceMeta.materialFlags & (1u << 19)) == 0u)
                            {
                                ++skAlphaCut;
                                if (isDxrPartEligibleForStaticOmm(part)) { ++skEligible; }
                                const std::size_t ci = outCacheIndices[pi];
                                if (ci < sDynamicSkinnedSliceBlasCache.size())
                                {
                                    const auto& e = sDynamicSkinnedSliceBlasCache[ci];
                                    if (e.hasOmm && e.ommAlloc.valid())
                                    {
                                        ++skHasOmm;
                                        if (e.ommBuilt) { ++skBuiltOmm; }
                                    }
                                }
                            }
                        }
                        if (skAlphaCut > 0u || skHasOmm > 0u)
                        {
                            const double ommPoolMB =
                                static_cast<double>(sStaticOmmSlabPool.totalUsedBytes()) / (1024.0 * 1024.0);
                            LL_INFOS("Firedodo") << "[DxrSkinnedOmmStats] skinnedParts=" << outAdmittedParts.size()
                                << " alphaCut=" << skAlphaCut
                                << " eligible=" << skEligible
                                << " hasOmm=" << skHasOmm
                                << " builtOmm=" << skBuiltOmm
                                << " ommPoolMB=" << ommPoolMB << LL_ENDL;
                        }
                    }
                }
            }
            catch (...)
            {
                ok = false;
            }
        }
    }
    else if (!rawParts.empty())
    {
        ok = false;
    }

    if (!ok)
    {
        outAdmittedParts.clear();
        outCacheIndices.clear();
        outOps.clear();
        outMaxScratchBytes = 0u;
    }

    if (!sDynamicSkinnedSliceBlasCache.empty())
    {
        constexpr std::uint64_t kSkinnedBlasIdleEvictFrames = 600ULL;
        constexpr UINT64 kSkinnedBlasSoftCapBytes = 128ULL * 1024ULL * 1024ULL;
        try
        {
            const std::size_t count = sDynamicSkinnedSliceBlasCache.size();
            std::vector<std::uint8_t> evictMask(count, 0u);
            bool anyToEvict = false;
            UINT64 projectedBytes = sSkinnedBlasSlabPool.totalUsedBytes();

            for (std::size_t ci = 0u; ci < count; ++ci)
            {
                const auto& entry = sDynamicSkinnedSliceBlasCache[ci];
                if (entry.usedThisFrame)
                {
                    continue;
                }
                const std::uint64_t ageFrames =
                    (sSkinnedBlasFrameSerial > entry.lastUsedFrame)
                        ? (sSkinnedBlasFrameSerial - entry.lastUsedFrame)
                        : 0u;
                if (!entry.alloc.valid() || ageFrames > kSkinnedBlasIdleEvictFrames)
                {
                    evictMask[ci] = 1u;
                    anyToEvict = true;
                    if (projectedBytes >= entry.alloc.byteSize) projectedBytes -= entry.alloc.byteSize;
                    else projectedBytes = 0u;
                }
            }

            if (projectedBytes > kSkinnedBlasSoftCapBytes)
            {
                std::vector<std::size_t> lruCandidates;
                lruCandidates.reserve(count);
                for (std::size_t ci = 0u; ci < count; ++ci)
                {
                    if (!sDynamicSkinnedSliceBlasCache[ci].usedThisFrame && !evictMask[ci])
                    {
                        lruCandidates.push_back(ci);
                    }
                }
                std::sort(
                    lruCandidates.begin(),
                    lruCandidates.end(),
                    [](std::size_t a, std::size_t b) noexcept {
                        return sDynamicSkinnedSliceBlasCache[a].lastUsedFrame <
                               sDynamicSkinnedSliceBlasCache[b].lastUsedFrame;
                    });
                for (std::size_t ci : lruCandidates)
                {
                    if (projectedBytes <= kSkinnedBlasSoftCapBytes)
                    {
                        break;
                    }
                    evictMask[ci] = 1u;
                    anyToEvict = true;
                    const UINT64 sz = sDynamicSkinnedSliceBlasCache[ci].alloc.byteSize;
                    if (projectedBytes >= sz) projectedBytes -= sz;
                    else projectedBytes = 0u;
                }
            }

            if (anyToEvict)
            {
                std::vector<std::size_t> oldToNew(count, SIZE_MAX);
                std::vector<DynamicSkinnedSliceBlasEntry> kept;
                kept.reserve(count);
                for (std::size_t ci = 0u; ci < count; ++ci)
                {
                    auto& entry = sDynamicSkinnedSliceBlasCache[ci];
                    if (evictMask[ci])
                    {
                        const bool ommFreed = !entry.ommAlloc.valid() ||
                            sStaticOmmSlabPool.freeAllocation(
                                entry.ommAlloc, entry.lastSubmittedFence, entry.ommBuilt, completedBridgeFence,
                                devicePtr, queuePtr,
                                mainFencePtr, mainFenceEvent, mainFenceValue,
                                presentFencePtr, presentFenceEvent, presentFenceValue,
                                presentCount, "dxr-skinned-omm-lru-evict", entry.lastAsyncDxrFence);
                        if (ommFreed)
                        {
                            entry.ommAlloc = {};
                            entry.ommScratchCap = 0u;
                            entry.ommMaterialKey = 0u;
                            entry.ommTriCount = 0u;
                            entry.hasOmm = false;
                            entry.ommBuilt = false;
                        }
                        const bool blasFreed = !entry.alloc.valid() ||
                            sSkinnedBlasSlabPool.freeAllocation(
                                entry.alloc, entry.lastSubmittedFence, entry.built, completedBridgeFence,
                                devicePtr, queuePtr,
                                mainFencePtr, mainFenceEvent, mainFenceValue,
                                presentFencePtr, presentFenceEvent, presentFenceValue,
                                presentCount, "dxr-skinned-slice-lru-evict", entry.lastAsyncDxrFence);
                        if (ommFreed && blasFreed)
                        {
                            ++outRetired;
                            continue;
                        }
                    }
                    oldToNew[ci] = kept.size();
                    kept.push_back(entry);
                }
                sDynamicSkinnedSliceBlasCache.swap(kept);
                sDynamicSkinnedSliceBlasBytes = sSkinnedBlasSlabPool.totalUsedBytes();
                for (std::size_t& idx : outCacheIndices)
                {
                    if (idx < oldToNew.size() && oldToNew[idx] != SIZE_MAX)
                    {
                        idx = oldToNew[idx];
                    }
                    else
                    {
                        ok = false;
                    }
                }
                if (!ok)
                {
                    outAdmittedParts.clear();
                    outCacheIndices.clear();
                    outOps.clear();
                    outMaxScratchBytes = 0u;
                }
            }
            else
            {
                sDynamicSkinnedSliceBlasBytes = sSkinnedBlasSlabPool.totalUsedBytes();
            }
        }
        catch (...)
        {
            ok = false;
            outAdmittedParts.clear();
            outCacheIndices.clear();
            outOps.clear();
            outMaxScratchBytes = 0u;
        }
    }

    return ok && !outAdmittedParts.empty() &&
           (outCacheIndices.size() == outAdmittedParts.size()) &&
           (outOps.size() == outAdmittedParts.size());
}
} // namespace firedodo_d3d12_rtx

std::uint64_t firedodoQueryDxrGpuVramBytes() noexcept
{
    using namespace firedodo_d3d12_rtx;
    std::uint64_t total =
        sStaticBlasSlabPool.totalCapacityBytes() +
        sStaticOmmSlabPool.totalCapacityBytes() +
        sSkinnedBlasSlabPool.totalCapacityBytes() +
        sDxrTlasScratchCapBytes +
        sDxrBridgeTlasAndRtVramBytes.load(std::memory_order_relaxed);
    for (UINT slice = 0u; slice < 3u; ++slice)
    {
        total += sDxrOmmBakeStagingRawCap[slice] + sDxrOmmBakeStagingDescsCap[slice];
    }
    if (sStaticArenaBLASBuffer)
    {
        total += sStaticArenaBLASBuffer->GetDesc().Width;
    }
    if (sStaticArenaScratchBuffer)
    {
        total += sStaticArenaScratchBuffer->GetDesc().Width;
    }
    if (sDynamicSkinnedBLASBuffer)
    {
        total += sDynamicSkinnedBLASBuffer->GetDesc().Width;
    }
    if (sDynamicSkinnedScratchBuffer)
    {
        total += sDynamicSkinnedScratchBuffer->GetDesc().Width;
    }
    return total;
}
