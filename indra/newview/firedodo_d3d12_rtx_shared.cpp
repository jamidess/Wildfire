// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_rtx_shared.cpp
 * @brief Shared bridge/DXR/DLSS definitions, deferred release ring, allocator ring, and barrier helpers (M5).
 */

#include "llviewerprecompiledheaders.h"
#include "llappviewer.h"
#include "llframetimer.h"
#include "firedodo_render_bridge_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"
#include "firedodo_d3d12_render_thread_internal.h"
#include "firedodo_d3d12_debug_text_atlas.h"
#include "firedodo_dxr_static_arena_policy.h"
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
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002u
#endif

#include "firedodo_d3d12_rtx_shared_internal.h"

namespace firedodo_d3d12_rtx
{
thread_local const FiredodoRenderFramePacket* tActiveBridgeRenderPacket = nullptr;
thread_local const FiredodoRenderFramePacket* tActiveWorkerPresentPkt = nullptr;

std::atomic<bool> sNativeRtxBudgetSuppressedFlag{false};
std::atomic<bool> sNativePtVramSoftPressureFlag{false};

    HANDLE sSwapChainFrameLatencyWaitableObject = nullptr;
bool   sSwapChainLatencyTicketAcquired = false;
U64    sWaitedSwapChainTicketFrame = ~U64{0u};


void closeSwapChainFrameLatencyWaitableObject() noexcept
{
    if (sSwapChainFrameLatencyWaitableObject)
    {
        CloseHandle(sSwapChainFrameLatencyWaitableObject);
        sSwapChainFrameLatencyWaitableObject = nullptr;
    }
    sSwapChainLatencyTicketAcquired = false;
    sWaitedSwapChainTicketFrame = ~U64{0u};
}

void waitForSwapChainFrameLatencyTicket(
    bool swapChainActive,
    void* swapChainPtr,
    U32 swapChainWidth,
    U32 swapChainHeight,
    U64 frameId,
    bool skipIfAlreadyWaitedThisFrame,
    const FiredodoRenderFramePacket* activePacket) noexcept
{
    const bool headless = activePacket ? activePacket->camera.headlessClient : gHeadlessClient;
    if (sSwapChainLatencyTicketAcquired ||
        (skipIfAlreadyWaitedThisFrame && frameId != ~U64{0u} && sWaitedSwapChainTicketFrame == frameId) ||
        !sSwapChainFrameLatencyWaitableObject ||
        !swapChainActive || !swapChainPtr || swapChainWidth == 0u || swapChainHeight == 0u ||
        headless || gNonInteractive)
    {
        return;
    }
    if (activePacket)
    {
        if (!activePacket->camera.windowVisible || activePacket->camera.minimized)
        {
            return;
        }
    }
    else
    {
        if (!gViewerWindow)
        {
            return;
        }
        LLWindow* win = gViewerWindow->getWindow();
        if (!win || !win->getVisible() || win->getMinimized())
        {
            return;
        }
    }

    sWaitedSwapChainTicketFrame = frameId;

    const auto tWaitStart = std::chrono::steady_clock::now();
    const U64 startTick = GetTickCount64();
    DWORD remainingMs = 100u;
    for (;;)
    {
        const DWORD waitRes = WaitForSingleObjectEx(sSwapChainFrameLatencyWaitableObject, remainingMs, TRUE);
        if (waitRes == WAIT_OBJECT_0)
        {
            sSwapChainLatencyTicketAcquired = true;
            break;
        }
        if (waitRes != WAIT_IO_COMPLETION)
        {
            break;
        }
        const U64 elapsed = GetTickCount64() - startTick;
        if (elapsed >= 100u)
        {
            break;
        }
        remainingMs = static_cast<DWORD>(100u - elapsed);
    }
    const auto tWaitEnd = std::chrono::steady_clock::now();
    firedodo_frame_pacing::sLastWaitableMs.store(
        std::chrono::duration<double, std::milli>(tWaitEnd - tWaitStart).count(),
        std::memory_order_relaxed);
}

AsyncDxrComputeState sAsyncDxrCompute;

bool waitBridgeD3D12QueueForRelease(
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
    auto* device = reinterpret_cast<ID3D12Device*>(devicePtr);
    auto* queue = reinterpret_cast<ID3D12CommandQueue*>(queuePtr);
    if (!device || !queue)
    {
        return true;
    }
    if (mainFenceValue == 0u && presentFenceValue == 0u && presentCount == 0u &&
        sAsyncDxrCompute.fenceValue == 0u)
    {
        return true;
    }

    firedodo_d3d12_cutover::NativeSceneCpuPhaseScope waitCpu(
        firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest(),
        firedodo_d3d12_cutover::NativeSceneCpuPhase::DxrWaitQueue);
    auto* mainFence = reinterpret_cast<ID3D12Fence*>(mainFencePtr);
    auto* presentFence = reinterpret_cast<ID3D12Fence*>(presentFencePtr);
    const bool hasPendingGpuWork =
        (mainFence && mainFenceValue > 0u && mainFence->GetCompletedValue() < mainFenceValue) ||
        (presentFence && presentFenceValue > 0u && presentFence->GetCompletedValue() < presentFenceValue) ||
        (sAsyncDxrCompute.fence && sAsyncDxrCompute.fenceValue > 0u &&
         sAsyncDxrCompute.fence->GetCompletedValue() < sAsyncDxrCompute.fenceValue);
    if (hasPendingGpuWork)
    {
        sFas19Telemetry.rtxSynchronousQueueWaitsTotal.fetch_add(1u, std::memory_order_relaxed);
    }

    if (mainFencePtr && mainFenceEvent)
    {
        if (!firedodo_d3d12_cutover::drainNativeD3D12Queue(
                device,
                queue,
                mainFence,
                reinterpret_cast<HANDLE>(mainFenceEvent),
                mainFenceValue,
                reason,
                true))
        {
            return false;
        }
    }
    if (presentFencePtr && presentFenceEvent && (presentFenceValue > 0u || presentCount > 0u))
    {
        if (!firedodo_d3d12_cutover::drainNativeD3D12Queue(
                device,
                queue,
                presentFence,
                reinterpret_cast<HANDLE>(presentFenceEvent),
                presentFenceValue,
                reason,
                true))
        {
            return false;
        }
    }
    if (sAsyncDxrCompute.queue && sAsyncDxrCompute.fence && sAsyncDxrCompute.fenceEvent &&
        sAsyncDxrCompute.fenceValue > 0u)
    {
        U64 asyncTmp = static_cast<U64>(sAsyncDxrCompute.fenceValue);
        const bool asyncDrained = firedodo_d3d12_cutover::drainNativeD3D12Queue(
            device,
            sAsyncDxrCompute.queue,
            sAsyncDxrCompute.fence,
            sAsyncDxrCompute.fenceEvent,
            asyncTmp,
            reason,
            true);
        sAsyncDxrCompute.fenceValue = static_cast<UINT64>(asyncTmp);
        if (!asyncDrained)
        {
            return false;
        }
    }
    return true;
}

std::uint64_t estimateD3D12FormatBytesPerPixel(DXGI_FORMAT fmt) noexcept
{
    switch (fmt)
    {
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R32G32B32A32_UINT:
        case DXGI_FORMAT_R32G32B32A32_SINT:
            return 16u;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_UNORM:
        case DXGI_FORMAT_R16G16B16A16_UINT:
        case DXGI_FORMAT_R32G32_FLOAT:
        case DXGI_FORMAT_R32G32_UINT:
            return 8u;
        case DXGI_FORMAT_R16_FLOAT:
        case DXGI_FORMAT_R16_UNORM:
        case DXGI_FORMAT_R8G8_UNORM:
            return 2u;
        case DXGI_FORMAT_R8_UNORM:
        case DXGI_FORMAT_R8_UINT:
            return 1u;
        default:
            return 4u;
    }
}

std::uint64_t estimateD3D12ResourceBytes(ID3D12Resource* res, std::uint64_t fallbackBytes) noexcept
{
    if (fallbackBytes > 0u)
    {
        return fallbackBytes;
    }
    if (!res)
    {
        return 0u;
    }
    const D3D12_RESOURCE_DESC desc = res->GetDesc();
    if (desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
    {
        return static_cast<std::uint64_t>(desc.Width);
    }
    const std::uint64_t bpp = estimateD3D12FormatBytesPerPixel(desc.Format);
    const std::uint64_t w = std::max<std::uint64_t>(1u, static_cast<std::uint64_t>(desc.Width));
    const std::uint64_t h = std::max<std::uint64_t>(1u, static_cast<std::uint64_t>(desc.Height));
    const std::uint64_t d = std::max<std::uint64_t>(1u, static_cast<std::uint64_t>(desc.DepthOrArraySize));
    return w * h * d * bpp;
}


std::mutex sBridgeDeferredReleaseMutex;
std::vector<BridgeDeferredReleaseEntry> sBridgeDeferredReleaseRing;
std::atomic<std::uint64_t> sBridgeDeferredReleaseBytesAtomic{0u};
bool sForceBridgeSyncDrain = false;

void pumpBridgeDeferredReleases(void* mainFencePtr, void* presentFencePtr) noexcept
{
    auto* const mainFence = reinterpret_cast<ID3D12Fence*>(mainFencePtr);
    auto* const presentFence = reinterpret_cast<ID3D12Fence*>(presentFencePtr);
    const U64 mainCompleted = mainFence ? mainFence->GetCompletedValue() : UINT64_MAX;
    const U64 presentCompleted = presentFence ? presentFence->GetCompletedValue() : UINT64_MAX;
    if (mainCompleted == UINT64_MAX && mainFence != nullptr)
    {
        return;
    }
    const bool hasAsyncDxrFence = (sAsyncDxrCompute.fence != nullptr);
    const UINT64 asyncDxrCompleted = hasAsyncDxrFence ? sAsyncDxrCompute.fence->GetCompletedValue() : 0u;
    if (hasAsyncDxrFence && asyncDxrCompleted == UINT64_MAX)
    {
        return;
    }
    std::vector<IUnknown*> toRelease;
    {
        std::lock_guard<std::mutex> lock(sBridgeDeferredReleaseMutex);
        if (sBridgeDeferredReleaseRing.empty())
        {
            sBridgeDeferredReleaseBytesAtomic.store(0u, std::memory_order_relaxed);
            return;
        }
        std::size_t writeIdx = 0u;
        std::uint64_t remainingBytes = 0u;
        for (std::size_t i = 0u; i < sBridgeDeferredReleaseRing.size(); ++i)
        {
            const auto& entry = sBridgeDeferredReleaseRing[i];
            if (!entry.obj)
            {
                continue;
            }
            const bool mainDone = (entry.mainFence == 0u) || (mainCompleted >= entry.mainFence);
            const bool presentDone = (entry.presentFence == 0u) || (presentCompleted != UINT64_MAX && presentCompleted >= entry.presentFence);
            const bool asyncDxrDone =
                (entry.asyncDxrFence == 0u) ||
                !hasAsyncDxrFence ||
                (asyncDxrCompleted >= entry.asyncDxrFence);
            if (mainDone && presentDone && asyncDxrDone)
            {
                toRelease.push_back(entry.obj);
            }
            else
            {
                remainingBytes += entry.estimatedBytes;
                sBridgeDeferredReleaseRing[writeIdx++] = entry;
            }
        }
        sBridgeDeferredReleaseRing.resize(writeIdx);
        sBridgeDeferredReleaseBytesAtomic.store(remainingBytes, std::memory_order_relaxed);
    }
    for (IUnknown* obj : toRelease)
    {
        if (obj)
        {
            obj->Release();
        }
    }
}

void flushBridgeDeferredReleasesAssumedDrained() noexcept
{
    std::vector<IUnknown*> toRelease;
    {
        std::lock_guard<std::mutex> lock(sBridgeDeferredReleaseMutex);
        toRelease.reserve(sBridgeDeferredReleaseRing.size());
        for (const auto& entry : sBridgeDeferredReleaseRing)
        {
            if (entry.obj)
            {
                toRelease.push_back(entry.obj);
            }
        }
        sBridgeDeferredReleaseRing.clear();
        sBridgeDeferredReleaseBytesAtomic.store(0u, std::memory_order_relaxed);
    }
    for (IUnknown* obj : toRelease)
    {
        if (obj)
        {
            obj->Release();
        }
    }
}

bool enqueueBridgeDeferredRelease(
    IUnknown* obj,
    std::uint64_t estimatedBytes,
    void* devicePtr,
    void* mainFencePtr,
    U64 mainFenceValue,
    U64 presentFenceValue) noexcept
{
    if (!obj)
    {
        return true;
    }
    auto* const device = reinterpret_cast<ID3D12Device*>(devicePtr);
    auto* const mainFence = reinterpret_cast<ID3D12Fence*>(mainFencePtr);
    if (!mainFence || firedodo_d3d12_cutover::isNativeD3D12DeviceRemoved(device, mainFence))
    {
        return false;
    }
    const U64 retireDxrFence = sAsyncDxrCompute.fence ? static_cast<U64>(sAsyncDxrCompute.fenceValue) : 0u;
    if (sAsyncDxrCompute.fence && sAsyncDxrCompute.fence->GetCompletedValue() == UINT64_MAX)
    {
        return false;
    }
    try
    {
        std::lock_guard<std::mutex> lock(sBridgeDeferredReleaseMutex);
        // Wait for exact mainFenceValue (all already-submitted DXR/bridge GPU work) and
        // presentFenceValue + 3u (3 full present frames, which ALWAYS advance even while DXR is paused)
        // so all 3 per-frame descriptor-ring slices cycle through NULL overwrites without deadlocking
        // retired DXR resources when mD3D12Fence stops signaling during VRAM suppression.
        const U64 safeMainFence = mainFenceValue;
        const U64 safePresentFence = (presentFenceValue > 0u) ? (presentFenceValue + 3u) : 0u;
        sBridgeDeferredReleaseRing.push_back(BridgeDeferredReleaseEntry{
            obj, safeMainFence, safePresentFence, retireDxrFence, estimatedBytes});
        sBridgeDeferredReleaseBytesAtomic.fetch_add(estimatedBytes, std::memory_order_relaxed);
        sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(1u, std::memory_order_relaxed);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool deferReleaseD3D12ObjectWithTelemetry(IUnknown* obj, std::uint64_t estimatedBytes) noexcept
{
    if (!obj)
    {
        return true;
    }
    const std::uint64_t queuedBefore =
        sFas19Telemetry.deferredFenceRetirementsQueuedTotal.load(std::memory_order_relaxed);
    if (!firedodoDeferReleaseD3D12ObjectOnNativeFence(obj, estimatedBytes))
    {
        return false;
    }
    if (sFas19Telemetry.deferredFenceRetirementsQueuedTotal.load(std::memory_order_relaxed) == queuedBefore)
    {
        sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(1u, std::memory_order_relaxed);
    }
    return true;
}

bool retireD3D12ResourceFenceDeferredOrDrain(
    ID3D12Resource*& ioRes,
    std::uint64_t estimatedBytes,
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
    if (!ioRes)
    {
        return true;
    }
    const std::uint64_t bytes = estimateD3D12ResourceBytes(ioRes, estimatedBytes);
    const UINT64 retireDxrFence = sAsyncDxrCompute.fence ? sAsyncDxrCompute.fenceValue : 0u;
    const bool asyncDxrEverUsed = (sAsyncDxrCompute.fence != nullptr) && (retireDxrFence > 0u);
    if (!sForceBridgeSyncDrain)
    {
        // Whenever Async Compute DXR is active, always route through enqueueBridgeDeferredRelease so
        // retirement waits on mainFence (+3 ring slots), presentFence, AND sAsyncDxrCompute.fence together.
        if (!asyncDxrEverUsed && deferReleaseD3D12ObjectWithTelemetry(ioRes, bytes))
        {
            ioRes = nullptr;
            return true;
        }
        if (enqueueBridgeDeferredRelease(ioRes, bytes, devicePtr, mainFencePtr, mainFenceValue, presentFenceValue))
        {
            ioRes = nullptr;
            return true;
        }
    }
    if (!waitBridgeD3D12QueueForRelease(
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, reason))
    {
        return false;
    }
    ioRes->Release();
    ioRes = nullptr;
    return true;
}

bool retireVoidD3D12ResourceFenceDeferredOrDrain(
    void*& ioResPtr,
    std::uint64_t estimatedBytes,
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
    if (!ioResPtr)
    {
        return true;
    }
    ID3D12Resource* res = reinterpret_cast<ID3D12Resource*>(ioResPtr);
    if (!retireD3D12ResourceFenceDeferredOrDrain(
            res, estimatedBytes,
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, reason))
    {
        return false;
    }
    ioResPtr = nullptr;
    return true;
}

class DeferredNgxFeatureReleaseThunk;
std::mutex sDeferredNgxReleaseMutex;
std::vector<DeferredNgxFeatureReleaseThunk*> sDeferredNgxReleaseThunks;

class DeferredNgxFeatureReleaseThunk final : public IUnknown
{
public:
    DeferredNgxFeatureReleaseThunk(
        void* featureHandle,
        PFN_NVSDK_NGX_D3D12_ReleaseFeature releaseFn) noexcept
        : mFeatureHandle(featureHandle)
        , mReleaseFn(releaseFn)
    {
    }

    void disarmWithoutReleasingFeature() noexcept
    {
        (void)mFeatureHandle.exchange(nullptr, std::memory_order_acq_rel);
    }

    void releaseNgxFeatureNowIfPending() noexcept
    {
        void* handle = mFeatureHandle.exchange(nullptr, std::memory_order_acq_rel);
        if (handle && mReleaseFn && nvsdk_ngx_d3d12_releasefeature)
        {
            (void)safe_ngx_d3d12_release_feature(mReleaseFn, handle);
        }
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (!ppvObject)
        {
            return E_POINTER;
        }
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
        return mRefCount.fetch_add(1u, std::memory_order_relaxed) + 1u;
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG rem = mRefCount.fetch_sub(1u, std::memory_order_acq_rel) - 1u;
        if (rem == 0u)
        {
            {
                std::lock_guard<std::mutex> lock(sDeferredNgxReleaseMutex);
                auto it = std::find(
                    sDeferredNgxReleaseThunks.begin(),
                    sDeferredNgxReleaseThunks.end(),
                    this);
                if (it != sDeferredNgxReleaseThunks.end())
                {
                    sDeferredNgxReleaseThunks.erase(it);
                }
            }
            releaseNgxFeatureNowIfPending();
            delete this;
        }
        return rem;
    }

private:
    ~DeferredNgxFeatureReleaseThunk() = default;
    std::atomic<ULONG> mRefCount{1u};
    std::atomic<void*> mFeatureHandle{nullptr};
    PFN_NVSDK_NGX_D3D12_ReleaseFeature mReleaseFn = nullptr;
};

void flushDeferredNgxFeatureReleasesAssumedDrained() noexcept
{
    std::lock_guard<std::mutex> lock(sDeferredNgxReleaseMutex);
    for (DeferredNgxFeatureReleaseThunk* thunk : sDeferredNgxReleaseThunks)
    {
        if (thunk)
        {
            thunk->releaseNgxFeatureNowIfPending();
        }
    }
}

bool retireNgxFeatureVoidFenceDeferredOrDrain(
    void*& ioFeatureHandle,
    PFN_NVSDK_NGX_D3D12_ReleaseFeature releaseFn,
    std::uint64_t estimatedBytes,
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
    bool* outCleanupFailed) noexcept
{
    if (!ioFeatureHandle || !releaseFn)
    {
        ioFeatureHandle = nullptr;
        return true;
    }

    void* rawHandle = reinterpret_cast<void*>(ioFeatureHandle);
    DeferredNgxFeatureReleaseThunk* thunk = nullptr;
    try
    {
        std::lock_guard<std::mutex> lock(sDeferredNgxReleaseMutex);
        sDeferredNgxReleaseThunks.reserve(sDeferredNgxReleaseThunks.size() + 1u);
        thunk = new (std::nothrow) DeferredNgxFeatureReleaseThunk(rawHandle, releaseFn);
        if (thunk)
        {
            sDeferredNgxReleaseThunks.push_back(thunk);
        }
    }
    catch (...)
    {
        if (thunk)
        {
            thunk->disarmWithoutReleasingFeature();
            thunk->Release();
            thunk = nullptr;
        }
    }

    if (thunk)
    {
        if (!sForceBridgeSyncDrain &&
            (deferReleaseD3D12ObjectWithTelemetry(thunk, estimatedBytes) ||
             enqueueBridgeDeferredRelease(thunk, estimatedBytes, devicePtr, mainFencePtr, mainFenceValue, presentFenceValue)))
        {
            ioFeatureHandle = nullptr;
            return true;
        }
        // Native cutover fence queue unavailable — disarm handle on thunk before synchronous fallback.
        thunk->disarmWithoutReleasingFeature();
        thunk->Release();
        thunk = nullptr;
    }

    if (!waitBridgeD3D12QueueForRelease(
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, reason))
    {
        return false;
    }
    const int relRes = safe_ngx_d3d12_release_feature(releaseFn, rawHandle);
    if (relRes != 1 && relRes != 0)
    {
        if (outCleanupFailed)
        {
            *outCleanupFailed = true;
        }
        return false;
    }
    ioFeatureHandle = nullptr;
    return true;
}

RtxPresentFrameAllocatorState sRtxPresentFrameAlloc{};

bool sDxrAuxAllocatorBloated[kD3D12AuxAllocatorRingSize] = {};

bool hasAnyBloatedDxrAuxAllocator() noexcept
{
    for (S32 i = 0; i < kD3D12AuxAllocatorRingSize; ++i)
    {
        if (sDxrAuxAllocatorBloated[i])
        {
            return true;
        }
    }
    return false;
}

void shrinkRetiredBloatedDxrAuxAllocators(void* devicePtr, void* fencePtr) noexcept
{
    auto* const dev = reinterpret_cast<ID3D12Device*>(devicePtr);
    if (!dev)
    {
        return;
    }
    auto* const fence = reinterpret_cast<ID3D12Fence*>(fencePtr);
    const U64 completedFence = fence ? fence->GetCompletedValue() : 0u;
    for (S32 i = 0; i < kD3D12AuxAllocatorRingSize; ++i)
    {
        if (!sDxrAuxAllocatorBloated[i])
        {
            continue;
        }
        ID3D12CommandAllocator* oldAlloc = sD3D12AuxCommandAllocators[i];
        if (!oldAlloc)
        {
            sDxrAuxAllocatorBloated[i] = false;
            continue;
        }
        if (oldAlloc == sRtxPresentFrameAlloc.reusableClosedAlloc)
        {
            continue;
        }
        const U64 reqFence = sD3D12AuxAllocatorFenceValues[i];
        if (reqFence == 0u ||
            (fence && completedFence != UINT64_MAX && completedFence >= reqFence))
        {
            ID3D12CommandAllocator* fresh = nullptr;
            if (SUCCEEDED(dev->CreateCommandAllocator(
                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                    __uuidof(ID3D12CommandAllocator),
                    reinterpret_cast<void**>(&fresh))) &&
                fresh)
            {
                oldAlloc->Release();
                sD3D12AuxCommandAllocators[i] = fresh;
                sD3D12AuxAllocatorFenceValues[i] = 0u;
                sDxrAuxAllocatorBloated[i] = false;
            }
        }
    }
}

ID3D12CommandAllocator* acquireRtxPresentFrameCommandAllocator(
    void* allocators[3],
    S32& frameSlot,
    void* fencePtr,
    void* fenceEvent,
    bool& outUsedAux,
    S32& outSlotIdx,
    bool& outReusedExisting,
    const firedodo_d3d12_cutover::NativeSceneCpuProbe* cpuProbe) noexcept
{
    if (sRtxPresentFrameAlloc.scopeActive && sRtxPresentFrameAlloc.reusableClosedAlloc)
    {
        outUsedAux = sRtxPresentFrameAlloc.usedAux;
        outSlotIdx = sRtxPresentFrameAlloc.slotIdx;
        outReusedExisting = true;
        return sRtxPresentFrameAlloc.reusableClosedAlloc;
    }

    outReusedExisting = false;
    ID3D12Fence* fence = reinterpret_cast<ID3D12Fence*>(fencePtr);
    const U64 completedFence = fence ? fence->GetCompletedValue() : 0u;
    for (S32 i = 0; i < kD3D12AuxAllocatorRingSize; ++i)
    {
        ID3D12CommandAllocator* auxAlloc = sD3D12AuxCommandAllocators[i];
        if (!auxAlloc)
        {
            continue;
        }
        const U64 reqFence = sD3D12AuxAllocatorFenceValues[i];
        if (reqFence == 0u ||
            (fence && completedFence != UINT64_MAX && completedFence >= reqFence))
        {
            if (SUCCEEDED(auxAlloc->Reset()))
            {
                sD3D12AuxAllocatorSlot = i;
                sD3D12AuxAllocatorUsedLastAcquire = true;
                outUsedAux = true;
                outSlotIdx = i;
                return auxAlloc;
            }
        }
    }

    // The fallback helper can wait for its selected slot, unlike the retired
    // auxiliary slots scanned above.
    firedodo_d3d12_cutover::NativeSceneCpuPhaseScope fallbackCpu(
        cpuProbe, firedodo_d3d12_cutover::NativeSceneCpuPhase::DxrAllocatorFallback);
    ID3D12CommandAllocator* alloc = acquireAndResetD3D12MainCommandAllocator(
        allocators, frameSlot, fencePtr, fenceEvent);
    outUsedAux = sD3D12AuxAllocatorUsedLastAcquire;
    outSlotIdx = sD3D12AuxAllocatorUsedLastAcquire ? sD3D12AuxAllocatorSlot : frameSlot;
    return alloc;
}

void publishClosedRtxPresentFrameCommandAllocator(
    ID3D12CommandAllocator* alloc,
    bool usedAux,
    S32 slotIdx) noexcept
{
    if (sRtxPresentFrameAlloc.scopeActive && alloc && !sRtxPresentFrameAlloc.reusableClosedAlloc)
    {
        sRtxPresentFrameAlloc.reusableClosedAlloc = alloc;
        sRtxPresentFrameAlloc.usedAux = usedAux;
        sRtxPresentFrameAlloc.slotIdx = slotIdx;
    }
}

bool recordRtxPresentFrameCommandAllocatorFence(
    bool usedAux,
    S32 slotIdx,
    void* queuePtr,
    void* fencePtr,
    U64& fenceValue) noexcept
{
    ID3D12CommandQueue* queue = reinterpret_cast<ID3D12CommandQueue*>(queuePtr);
    ID3D12Fence* fence = reinterpret_cast<ID3D12Fence*>(fencePtr);
    if (queue && fence && fenceValue < UINT64_MAX - 1u)
    {
        ++fenceValue;
        const bool signalled = SUCCEEDED(queue->Signal(fence, fenceValue));
        if (usedAux)
        {
            const S32 auxIdx = (slotIdx >= 0) ? (slotIdx % kD3D12AuxAllocatorRingSize) : 0;
            sD3D12AuxAllocatorFenceValues[auxIdx] = fenceValue;
        }
        else
        {
            const S32 mainIdx = (slotIdx >= 0) ? (slotIdx % 3) : 0;
            sD3D12MainAllocatorFenceValues[mainIdx] = fenceValue;
        }
        return signalled;
    }
    return false;
}

NativeCutoverGBufferAndVelocitySnapshot queryActiveNativeCutoverGBufferAndVelocity() noexcept
{
    NativeCutoverGBufferAndVelocitySnapshot snap{};
    if (!firedodoIsNativeD3D12FullCutoverActive() ||
        LLStartUp::getStartupState() < STATE_STARTED)
    {
        return snap;
    }
    snap.valid = firedodoQueryDirectNativeGBufferAndVelocityResources(
        &snap.depthRes,
        &snap.motionVectorsRes,
        &snap.normalRoughnessRes,
        &snap.skinnedVbRes,
        &snap.skinnedVertexCount,
        &snap.width,
        &snap.height,
        &snap.mvScaleX,
        &snap.mvScaleY,
        &snap.worldSubmission,
        &snap.guideSubmission);
    if (!snap.valid || snap.width == 0u || snap.height == 0u)
    {
        snap = NativeCutoverGBufferAndVelocitySnapshot{};
    }
    return snap;
}

void appendUniqueTransitionBarrier(
    D3D12_RESOURCE_BARRIER* barriers,
    UINT& count,
    UINT capacity,
    ID3D12Resource* resource,
    D3D12_RESOURCE_STATES stateBefore,
    D3D12_RESOURCE_STATES stateAfter) noexcept
{
    if (!barriers || !resource || count >= capacity || stateBefore == stateAfter)
    {
        return;
    }
    constexpr D3D12_RESOURCE_STATES kReadOnlyStates =
        D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER |
        D3D12_RESOURCE_STATE_INDEX_BUFFER |
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
        D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT |
        D3D12_RESOURCE_STATE_COPY_SOURCE |
        D3D12_RESOURCE_STATE_DEPTH_READ;
    if (stateBefore != D3D12_RESOURCE_STATE_COMMON &&
        stateAfter != D3D12_RESOURCE_STATE_COMMON &&
        (stateBefore & ~kReadOnlyStates) == 0 &&
        (stateAfter & ~kReadOnlyStates) == 0 &&
        (stateBefore & stateAfter) == stateAfter)
    {
        return;
    }
    for (UINT i = 0u; i < count; ++i)
    {
        if (barriers[i].Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION &&
            barriers[i].Transition.pResource == resource)
        {
            return;
        }
    }
    D3D12_RESOURCE_BARRIER& b = barriers[count++];
    b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = resource;
    b.Transition.StateBefore = stateBefore;
    b.Transition.StateAfter = stateAfter;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
}

void emitReverseTransitionBarriers(
    ID3D12GraphicsCommandList* cmdList,
    const D3D12_RESOURCE_BARRIER* preBarriers,
    UINT count) noexcept
{
    if (!cmdList || !preBarriers || count == 0u || count > 16u)
    {
        return;
    }
    D3D12_RESOURCE_BARRIER postBarriers[16] = {};
    for (UINT i = 0u; i < count; ++i)
    {
        postBarriers[i] = preBarriers[i];
        postBarriers[i].Transition.StateBefore = preBarriers[i].Transition.StateAfter;
        postBarriers[i].Transition.StateAfter = preBarriers[i].Transition.StateBefore;
    }
    cmdList->ResourceBarrier(count, postBarriers);
}

NativeRtxBudgetHysteresisState sNativeRtxBudgetHysteresis;
std::atomic<bool> sAllowDxrCacheRetireWhileSuppressed{true};
static std::atomic<bool> sDlssObservedDisabledForRecovery{false};

bool shouldRecoverDlssFaultOnEnable(bool dlssEnabledNow, bool hasActiveFault, bool deviceHealthy) noexcept
{
    if (!dlssEnabledNow)
    {
        if (hasActiveFault ||
            !firedodo_streamline::isDlssSrSupported() ||
            firedodo_streamline::isDlssRrPermanentlyFailed())
        {
            sDlssObservedDisabledForRecovery.store(true, std::memory_order_release);
        }
        return false;
    }
    if (!sDlssObservedDisabledForRecovery.load(std::memory_order_acquire) || !deviceHealthy)
    {
        return false;
    }
    return sDlssObservedDisabledForRecovery.exchange(false, std::memory_order_acq_rel);
}

void resetNativeRtxBudgetHysteresis() noexcept
{
    sNativeRtxBudgetHysteresis.reset();
    sAllowDxrCacheRetireWhileSuppressed.store(true, std::memory_order_relaxed);
}
} // namespace firedodo_d3d12_rtx

std::uint64_t firedodoQueryBridgeDeferredReleaseBytes() noexcept
{
    return firedodo_d3d12_rtx::sBridgeDeferredReleaseBytesAtomic.load(std::memory_order_relaxed);
}

std::uint64_t firedodoQueryDxrReservedVramForResumeBytes() noexcept
{
    return firedodo_d3d12_rtx::sNativeRtxBudgetHysteresis.reservedVramForResumeBytes.load(
        std::memory_order_relaxed);
}

bool firedodoIsUrgentSlabReclaimRequested() noexcept
{
    return firedodo_d3d12_rtx::sNativeRtxBudgetHysteresis.urgentSlabReclaimRequested.load(
        std::memory_order_relaxed);
}

std::uint32_t firedodoQueryDxrResumeWarmupStage() noexcept
{
    return firedodo_d3d12_rtx::sNativeRtxBudgetHysteresis.resumeWarmupFramesRemaining.load(
        std::memory_order_relaxed);
}

namespace
{
    std::atomic<bool> sDxrTeleportBlasBurstActiveFlag{false};
}

void firedodoSetDxrTeleportBlasBurstActive(bool active) noexcept
{
    sDxrTeleportBlasBurstActiveFlag.store(active, std::memory_order_relaxed);
}

bool firedodoQueryDxrTeleportBlasBurstActive() noexcept
{
    return sDxrTeleportBlasBurstActiveFlag.load(std::memory_order_relaxed);
}

std::uint64_t firedodoEstimateDxrDenoiseTargetBytes(
    std::uint32_t renderWidth,
    std::uint32_t renderHeight,
    bool restirEnabled) noexcept
{
    const std::uint64_t px =
        static_cast<std::uint64_t>(renderWidth) * static_cast<std::uint64_t>(renderHeight);
    if (px == 0u)
    {
        return 0u;
    }
    // Core kNgGroupDxrDenoise: 11x RGBA16F (8 B/px) + 8x 4 B/px = 120 B/px.
    // ReSTIR temporal denoise: 5x RGBA16F (8 B/px) + 2x 4 B/px = 48 B/px.
    const std::uint64_t bytesPerPx = restirEnabled ? 168ULL : 120ULL;
    const std::uint64_t tileGridW = (static_cast<std::uint64_t>(renderWidth) + 7u) / 8u;
    const std::uint64_t tileGridH = (static_cast<std::uint64_t>(renderHeight) + 7u) / 8u;
    const std::uint64_t tileBytes = tileGridW * tileGridH * (2u + 48u);
    return px * bytesPerPx + tileBytes;
}

bool firedodoIsNativeRtxBudgetSuppressed() noexcept
{
    return firedodo_d3d12_rtx::sNativeRtxBudgetSuppressedFlag.load(std::memory_order_acquire);
}

bool firedodoIsNativePtVramSoftPressure() noexcept
{
    return firedodo_d3d12_rtx::sNativePtVramSoftPressureFlag.load(std::memory_order_relaxed);
}
